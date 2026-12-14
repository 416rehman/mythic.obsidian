#include "SavedWorldActor.h"
#include "Engine/World.h"
#include "Settings/MythicPersistenceSettings.h"
#include "MythicSaveableActor.h"
#include "GameFramework/GameStateBase.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Subsystem/SaveSystem/MythicWorldSaveSubsystem.h"
#include "WorldPartition/ActorInstanceGuids.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Engine/Level.h"
#include "Mythic/Mythic.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

FSerializedWorldActorHelper::FSerializedWorldActorHelper() = default;
FSerializedWorldActorHelper::~FSerializedWorldActorHelper() = default;

FMythicEntityId IMythicSaveableActor::GetSaveableActorId() const {
    check(IsInGameThread());
    const auto *Actor = Cast<AActor>(this);
    if (!IsValid(Actor) || Actor->IsTemplate() || !Actor->HasAuthority() || Actor->GetNetMode() == NM_Client) return {};

    if (Actor->HasAnyFlags(RF_WasLoaded)) {
        return FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::AuthoredWorld,
                                                  FActorInstanceGuid::GetActorInstanceGuid(*Actor));
    }
    if (!RuntimeSaveGuid.IsValid()) RuntimeSaveGuid = FGuid::NewGuid();
    return FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::Runtime, RuntimeSaveGuid);
}

namespace SavedWorldActorPrivate {
bool CanRestore(const UWorld *World) {
    check(IsInGameThread());
    return IsValid(World) && !World->bIsTearingDown && World->GetNetMode() != NM_Client;
}
bool ValidateRecordBounds(const UMythicPersistenceSettings &Limits, const FSerializedWorldActorData &Record,
                          const FString &ClassPath,
                          int64 &InOutTotalPayloadBytes, FName &OutDiagnosticCode) {
    if (!Record.ActorId.IsValid() || (!Record.IsRuntime()
        && Record.ActorId.GetDomain() != EMythicEntityDomain::AuthoredWorld)) {
        OutDiagnosticCode = TEXT("InvalidSavedWorldActorId");
        return false;
    }
    if (Record.Transform.ContainsNaN()) {
        OutDiagnosticCode = TEXT("InvalidSavedWorldActorTransform");
        return false;
    }
    if (ClassPath.IsEmpty()
        || ClassPath.Len() > Limits.MaxActorClassCharacters) {
        OutDiagnosticCode = TEXT("InvalidSavedWorldActorClassPath");
        return false;
    }
    if (Record.ByteData.Num() > Limits.MaxActorArchiveBytes) {
        OutDiagnosticCode = TEXT("SavedWorldActorArchiveCapacityExceeded");
        return false;
    }
    if (Record.CustomData.Num() > Limits.MaxActorCustomBytes) {
        OutDiagnosticCode = TEXT("SavedWorldActorCustomDataCapacityExceeded");
        return false;
    }

    const int64 RecordPayloadBytes = static_cast<int64>(Record.ByteData.Num())
        + static_cast<int64>(Record.CustomData.Num());
    if (RecordPayloadBytes
        > Limits.MaxWorldActorBytes - InOutTotalPayloadBytes) {
        OutDiagnosticCode = TEXT("SavedWorldActorPayloadCapacityExceeded");
        return false;
    }
    InOutTotalPayloadBytes += RecordPayloadBytes;

    OutDiagnosticCode = NAME_None;
    return true;
}

bool ValidateRuntimeSpawnClass(UClass *ActorClass, FName &OutDiagnosticCode) {
    if (!ActorClass) {
        OutDiagnosticCode = TEXT("UnresolvedSavedWorldActorClass");
        return false;
    }
    if (ActorClass->HasAnyClassFlags(CLASS_Abstract)) {
        OutDiagnosticCode = TEXT("AbstractSavedWorldActorClass");
        return false;
    }
    if (ActorClass->HasAnyClassFlags(CLASS_Transient)) {
        OutDiagnosticCode = TEXT("TransientSavedWorldActorClass");
        return false;
    }
    // Restore casts the spawned actor to the native interface; a Blueprint-only implementation satisfies
    // ImplementsInterface but yields a null cast, so accept exactly what restore will accept.
    if (!Cast<IMythicSaveableActor>(ActorClass->GetDefaultObject())) {
        OutDiagnosticCode = TEXT("UnsaveableSavedWorldActorClass");
        return false;
    }

    OutDiagnosticCode = NAME_None;
    return true;
}

} // namespace SavedWorldActorPrivate

bool FSerializedWorldActorHelper::SerializeAll(UWorld *World,
                                               const TArray<FSerializedWorldActorData> &CarryForwardPlaced,
                                               TArray<FSerializedWorldActorData> &OutActors) {
    OutActors.Empty();

    if (!SavedWorldActorPrivate::CanRestore(World)) {
        UE_LOG(MythSaveLoad, Error, TEXT("SerializeAll: rejected because the world is unavailable"));
        return false;
    }

    UMythicWorldSaveSubsystem *Registry = World->GetSubsystem<UMythicWorldSaveSubsystem>();
    if (!Registry) {
        UE_LOG(MythSaveLoad, Error, TEXT("SerializeAll: rejected because the saveable actor registry is unavailable"));
        return false;
    }

    const auto &Limits = UMythicPersistenceSettings::Get();
    TArray<AActor *> LiveActors;
    Registry->CollectLiveSaveableActors(LiveActors);
    TArray<FSerializedWorldActorData> CapturedActors;
    CapturedActors.Reserve(LiveActors.Num());
    TSet<FMythicEntityId> CapturedIds;
    int64 TotalPayloadBytes = 0;

    for (AActor *Actor : LiveActors) {
        if (!Actor) {
            continue;
        }

        IMythicSaveableActor *Saveable = Cast<IMythicSaveableActor>(Actor);
        if (!Saveable || !Saveable->ShouldCaptureWorldActor()) {
            continue;
        }

        if (CapturedActors.Num() >= Limits.MaxWorldActors) {
            UE_LOG(MythSaveLoad, Error, TEXT("SerializeAll: rejected at %s because the world exceeds the %d saveable actor bound"),
                   *Actor->GetName(), Limits.MaxWorldActors);
            return false;
        }

        FSerializedWorldActorData ActorData;
        ActorData.ActorId = Saveable->GetSaveableActorId();
        ActorData.ActorClass = FSoftClassPath(Actor->GetClass());
        ActorData.Transform = Actor->GetTransform();

        FMemoryWriter MemWriter(ActorData.ByteData);
        FObjectAndNameAsStringProxyArchive Ar(MemWriter, true);
        Ar.ArIsSaveGame = true;
        Actor->Serialize(Ar);

        Saveable->SerializeCustomData(ActorData.CustomData);
        if (Ar.IsError() || (Actor->IsA<AMythicWorldItem>() && ActorData.CustomData.IsEmpty())) {
            UE_LOG(MythSaveLoad, Error, TEXT("SerializeAll rejected an incomplete actor capture for %s"), *Actor->GetName());
            return false;
        }
        const FString ClassPath = ActorData.ActorClass.ToString();
        FName DiagnosticCode = NAME_None;
        if (!SavedWorldActorPrivate::ValidateRecordBounds(Limits, ActorData, ClassPath, TotalPayloadBytes, DiagnosticCode)) {
            UE_LOG(MythSaveLoad, Error, TEXT("SerializeAll: rejected %s [%s] (%s)"),
                   *Actor->GetName(), *ClassPath, *DiagnosticCode.ToString());
            return false;
        }
        if (CapturedIds.Contains(ActorData.ActorId)) {
            UE_LOG(MythSaveLoad, Error, TEXT("SerializeAll: rejected %s because another live saveable actor already claims id %s"),
                   *Actor->GetName(), *ActorData.ActorId.ToDebugString());
            return false;
        }
        CapturedIds.Add(ActorData.ActorId);

        UE_LOG(MythSaveLoad, Verbose, TEXT("SerializeAll: captured %s (class %s, runtime %s, archive %d, custom %d)"),
               *ActorData.ActorId.ToDebugString(), *ClassPath,
               ActorData.IsRuntime() ? TEXT("true") : TEXT("false"),
               ActorData.ByteData.Num(), ActorData.CustomData.Num());

        CapturedActors.Add(MoveTemp(ActorData));
    }

    int32 CarriedForward = 0;
    for (const FSerializedWorldActorData &Deferred : CarryForwardPlaced) {
        if (Deferred.IsRuntime() || CapturedIds.Contains(Deferred.ActorId)) {
            continue;
        }
        if (CapturedActors.Num() >= Limits.MaxWorldActors) {
            UE_LOG(MythSaveLoad, Error, TEXT("SerializeAll: rejected because carrying %s forward exceeds the %d saveable actor bound"),
                   *Deferred.ActorId.ToDebugString(), Limits.MaxWorldActors);
            return false;
        }

        const FString ClassPath = Deferred.ActorClass.ToString();
        FName DiagnosticCode = NAME_None;
        if (!SavedWorldActorPrivate::ValidateRecordBounds(Limits, Deferred, ClassPath, TotalPayloadBytes, DiagnosticCode)) {
            UE_LOG(MythSaveLoad, Error, TEXT("SerializeAll: rejected carried-forward %s [%s] (%s)"),
                   *Deferred.ActorId.ToDebugString(), *ClassPath, *DiagnosticCode.ToString());
            return false;
        }
        CapturedIds.Add(Deferred.ActorId);
        CapturedActors.Add(Deferred);
        ++CarriedForward;
    }

    OutActors = MoveTemp(CapturedActors);

    UE_LOG(MythSaveLoad, Log, TEXT("SerializeAll: captured %d saveable actors (%d carried forward, %lld payload bytes)"),
           OutActors.Num(), CarriedForward, TotalPayloadBytes);
    return true;
}

bool FSerializedWorldActorHelper::StageItem(FPreparedActor &Row, UObject &Outer, FName &Diagnostic) {
    return AMythicWorldItem::StageSavedItem(Outer, Row.Record->ActorId, Row.Record->CustomData, Row.Item,
                                            Row.Recipient, Row.PublicAt, Row.bAutoPickup, Diagnostic);
}

bool FSerializedWorldActorHelper::PreflightDeserialize(UWorld *World, const TArray<FSerializedWorldActorData> &InActors,
                                                       FName &OutDiagnosticCode) {
    PreparedWorld.Reset();
    PreparedActors.Reset();
    Orphans.Reset();
    SpawnClasses.Reset();
    if (!SavedWorldActorPrivate::CanRestore(World)) {
        OutDiagnosticCode = TEXT("SavedWorldActorWorldUnavailable");
        return false;
    }
    UMythicWorldSaveSubsystem *Registry = World->GetSubsystem<UMythicWorldSaveSubsystem>();
    if (!Registry) {
        OutDiagnosticCode = TEXT("SavedWorldActorRegistryUnavailable");
        return false;
    }
    const auto &Limits = UMythicPersistenceSettings::Get();
    if (InActors.Num() > Limits.MaxWorldActors) {
        OutDiagnosticCode = TEXT("SavedWorldActorCapacityExceeded");
        return false;
    }

    TArray<AActor *> LiveActors;
    Registry->CollectLiveSaveableActors(LiveActors);
    TMap<FMythicEntityId, AActor *> Live;
    Live.Reserve(LiveActors.Num());
    for (AActor *Actor : LiveActors) {
        auto *Saveable = Cast<IMythicSaveableActor>(Actor);
        if (!Saveable) continue;
        const FMythicEntityId Key = Saveable->GetSaveableActorId();
        if (!Key.IsValid() || Live.Contains(Key)) {
            OutDiagnosticCode = TEXT("AmbiguousLiveSavedWorldActorId");
            return false;
        }
        // Reserve even a leased body's key so saved rows cannot adopt or replace its inventory.
        Live.Add(Key, Actor);
    }

    int32 Drops = 0;
    int64 Bytes = 0;
    TSet<FMythicEntityId> Keys;
    Keys.Reserve(InActors.Num());
    PreparedActors.Reserve(InActors.Num());
    for (const auto &Data : InActors) {
        if (!SavedWorldActorPrivate::ValidateRecordBounds(Limits, Data, Data.ActorClass.ToString(), Bytes, OutDiagnosticCode)) {
            return false;
        }
        bool bDuplicate = false;
        Keys.Add(Data.ActorId, &bDuplicate);
        if (bDuplicate) {
            OutDiagnosticCode = TEXT("DuplicateSavedWorldActorId");
            return false;
        }

        auto &Row = PreparedActors.AddDefaulted_GetRef();
        Row.Record = &Data;
        AActor *Actor = Live.FindRef(Data.ActorId);
        UClass *ActorClass = nullptr;
        if (Actor) {
            if (!CastChecked<IMythicSaveableActor>(Actor)->ShouldCaptureWorldActor()
                || Data.ActorClass != FSoftClassPath(Actor->GetClass())) {
                OutDiagnosticCode = TEXT("SavedWorldActorTargetMismatch");
                return false;
            }
            Row.Live = Actor;
            ActorClass = Actor->GetClass();
        } else if (Data.IsRuntime()) {
            auto &Class = SpawnClasses.FindOrAdd(Data.ActorClass);
            if (!Class.IsValid()) {
                Class.Reset(Data.ActorClass.TryLoadClass<AActor>());
                if (!SavedWorldActorPrivate::ValidateRuntimeSpawnClass(Class.Get(), OutDiagnosticCode)) return false;
            }
            ActorClass = Class.Get();
            Row.SpawnClass = ActorClass;
        } else {
            continue;
        }

        if (ActorClass->IsChildOf(AMythicWorldItem::StaticClass())) {
            AActor *Outer = Actor ? Actor : World->GetGameState();
            if (!Outer) {
                OutDiagnosticCode = TEXT("WorldItemOwnerUnavailable");
                return false;
            }
            if (!StageItem(Row, *Outer, OutDiagnosticCode)) return false;
            if (Data.IsRuntime()) {
                ++Drops;
                if (auto *Drop = Cast<AMythicWorldItem>(Actor); Drop && Drop->RecipientId != Row.Recipient) {
                    // A formerly public channel cannot be trusted to become owner-only in place.
                    Orphans.Add(Drop);
                    Row.Live.Reset();
                    Row.SpawnClass = ActorClass;
                }
            }
        }
    }
    if (Drops > 0) {
        auto *Loot = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(World);
        if (!Loot || !Loot->CanRestoreDrops(Drops)) {
            OutDiagnosticCode = TEXT("SavedWorldItemCapacityExceeded");
            return false;
        }
    }

    for (const auto &Entry : Live) {
        // Leased bodies do not save their contents. They must still retire before LivingWorld reinstalls its inventory.
        if (Entry.Key.GetDomain() == EMythicEntityDomain::Runtime && !Keys.Contains(Entry.Key)) {
            Orphans.Add(Entry.Value);
        }
    }
    PreparedWorld = World;
    OutDiagnosticCode = NAME_None;
    return true;
}

bool FSerializedWorldActorHelper::Apply(FPreparedActor &Row, AActor &Target) {
    const auto &Data = *Row.Record;
    auto *Saveable = Cast<IMythicSaveableActor>(&Target);
    if (!Saveable || !Saveable->ShouldCaptureWorldActor() || Saveable->GetSaveableActorId() != Data.ActorId
        || FSoftClassPath(Target.GetClass()) != Data.ActorClass) return false;

    FMemoryReader Reader(Data.ByteData);
    FObjectAndNameAsStringProxyArchive Ar(Reader, true);
    Ar.ArIsSaveGame = true;
    Target.Serialize(Ar);
    if (Ar.IsError() || !Reader.AtEnd()) return false;

    if (auto *Drop = Cast<AMythicWorldItem>(&Target)) {
        return Drop->CommitStagedRestore(Row.Item.Get(), Row.Recipient, Row.PublicAt, Row.bAutoPickup);
    }
    Saveable->DeserializeCustomData(Data.CustomData);
    return true;
}

bool FSerializedWorldActorHelper::DeserializeAll(TArray<FSerializedWorldActorData> &OutDeferredPlaced) {
    UWorld *World = PreparedWorld.Get();
    PreparedWorld.Reset();
    if (!SavedWorldActorPrivate::CanRestore(World)) return false;
    OutDeferredPlaced.Reset();

    for (auto &Weak : Orphans) {
        AActor *Actor = Weak.Get();
        if (Actor && !Actor->Destroy()) return false;
    }
    int32 Spawned = 0;
    auto *Loot = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(World);
    for (auto &Row : PreparedActors) {
        const auto &Data = *Row.Record;
        AActor *Target = Row.Live.Get();
        if (!Target && !Data.IsRuntime()) {
            OutDeferredPlaced.Add(Data);
            continue;
        }
        if (Row.SpawnClass) {
            FActorSpawnParameters Params;
            Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            Params.CustomPreSpawnInitialization = [Guid = Data.ActorId.GetAuthorityGuid(),
                                                   bPrivate = Row.Recipient.IsValid()](AActor *Actor) {
                if (bPrivate) Actor->bOnlyRelevantToOwner = true;
                CastChecked<IMythicSaveableActor>(Actor)->RuntimeSaveGuid = Guid;
            };
            if (Row.Item.IsValid()) {
                if (!Loot) return false;
                Target = Loot->SpawnForRestore(Row.SpawnClass, Data.Transform, Params);
            } else {
                Target = World->SpawnActor<AActor>(Row.SpawnClass, Data.Transform, Params);
            }
            ++Spawned;
        }
        if (!IsValid(Target) || !Apply(Row, *Target)) return false;
    }
    UE_LOG(MythSaveLoad, Log, TEXT("Restored %d actors, spawned %d, deferred %d, retired %d"),
           PreparedActors.Num() - OutDeferredPlaced.Num(), Spawned, OutDeferredPlaced.Num(), Orphans.Num());
    return true;
}

bool FSerializedWorldActorHelper::RestoreDeferredPlacedActors(ULevel *Level,
                                                              TArray<FSerializedWorldActorData> &InOutDeferred) {
    if (!Level || InOutDeferred.IsEmpty() || !SavedWorldActorPrivate::CanRestore(Level->GetWorld())) return false;

    TMap<FMythicEntityId, AActor *> Resident;
    for (AActor *Actor : Level->Actors) {
        if (!IsValid(Actor) || !Actor->HasAnyFlags(RF_WasLoaded)) continue;
        auto *Saveable = Cast<IMythicSaveableActor>(Actor);
        if (!Saveable || !Saveable->ShouldCaptureWorldActor()) continue;
        const auto Id = Saveable->GetSaveableActorId();
        if (!Id.IsValid() || Resident.Contains(Id)) return false;
        Resident.Add(Id, Actor);
    }
    if (Resident.IsEmpty()) return false;

    const int32 Before = InOutDeferred.Num();
    for (int32 Index = Before - 1; Index >= 0; --Index) {
        const auto &Data = InOutDeferred[Index];
        AActor *Actor = Resident.FindRef(Data.ActorId);
        if (!Actor) continue;

        FPreparedActor Row;
        Row.Record = &Data;
        FName Diagnostic;
        if ((Actor->IsA<AMythicWorldItem>() && !StageItem(Row, *Actor, Diagnostic)) || !Apply(Row, *Actor)) {
            UE_LOG(MythSaveLoad, Error, TEXT("Rejected deferred actor %s [%s]"),
                   *Data.ActorId.ToDebugString(), *Diagnostic.ToString());
            continue;
        }
        InOutDeferred.RemoveAtSwap(Index, EAllowShrinking::No);
    }
    return Before != InOutDeferred.Num();
}
