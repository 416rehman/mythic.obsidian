#include "Itemization/Storage/MythicWorldStorage.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Itemization/Storage/MythicStorageComponent.h"
#include "Mythic.h"
#include "Player/MythicPlayerController.h"
#include "Replication/MythicNpcReplication.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWorldStorage)

void UMythicWorldStorage::Initialize(UMythicWorldSites &InSites) {
    Sites = &InSites;
    Sites->OnLeaving.AddUObject(this, &ThisClass::HandleLeaving);
}

const UMythicStorageComponent *UMythicWorldStorage::FindSettings(const FMythicEntityId &Id) const {
    const auto *Site = Sites->Find(Id);
    return Site ? Cast<UMythicStorageComponent>(Site->Settings.Get()) : nullptr;
}

UMythicContainerInventory *UMythicWorldStorage::Open(const FMythicEntityId &Id) {
    if (auto *Live = Opened.FindRef(Id).Get()) return Live;
    const auto *Settings = FindSettings(Id);
    auto *World = GetWorld();
    auto *Host = AMythicLivingWorldReplicator::ForWorld(World);
    const auto *Items = World->GetGameInstance()->GetSubsystem<UItemizationSubsystem>();
    if (!Settings || !Host || !Items || !Items->AreItemCreationClosuresPrewarmed()) return nullptr;

    const auto &Site = *Sites->Find(Id);
    const auto *Record = Records.Find(Id);
    FSerializedInventoryData Saved;
    if (Record && !Record->Contents.IsEmpty() && !Saved.ReadResident(Record->Contents, Id)) {
        UE_LOG(MythSaveLoad, Error, TEXT("The saved goods of container %s cannot be read"), *Id.ToDebugString());
        return nullptr;
    }

    auto *Container = NewObject<UMythicContainerInventory>(Host);
    Container->InventoryProfile = Settings->Slots;
    Container->Subject = Id;
    UMythicContainerInventory::FPlace Place;
    if (const auto *Cover = Settings->Identity.LoadSynchronous()) Place.Name = Cover->PublicDisplayName;
    Place.Ownership = Settings->Ownership;
    Place.Location = Site.GetAnchor();
    Place.Reach = Settings->Reach;
    Container->Describe(Place);
    Container->SendToVisitorsOnly(NextGroup++);
    Container->SetIsReplicated(true);
    Container->RegisterComponent();
    if (Record && !Record->Contents.IsEmpty()
        && !FSerializedInventoryData::Deserialize(Container, Saved, FMythicInventoryRestoreContext::Resident(Id))) {
        Container->DestroyComponent();
        return nullptr;
    }

    // The record keeps the goods it was opened with until the container closes.
    const double Now = UMythicClockSubsystem::Now(*World);
    const bool bDelivered = Record && Record->RestockTime > 0. && Record->RestockTime <= Now
        && (!Settings->Stock.bOnlyWhenEmpty || Container->IsEmpty());
    if (!Record || bDelivered) {
        MythicContainerStock::Fill(*Container, Settings->Stock, GetTypeHash(Id), Now);
        Records.FindOrAdd(Id).RestockTime = 0.;
    }
    Container->OnUnused.BindUObject(this, &ThisClass::PutAway, Id);
    Opened.Add(Id, Container);
    return Container;
}

bool UMythicWorldStorage::Write(const UMythicContainerInventory &Container, FRecord &Record) const {
    const bool bEmpty = Container.IsEmpty();
    if (const auto *Settings = FindSettings(Container.Subject)) {
        Record.RestockTime = Settings->Stock.GetNextDelivery(UMythicClockSubsystem::Now(*GetWorld()), Record.RestockTime, bEmpty);
    }
    Record.Contents.Reset();
    return bEmpty || FSerializedInventoryData().WriteResident(Container.GetAllSlots(), Container.Subject, Record.Contents);
}

void UMythicWorldStorage::PutAway(FMythicEntityId Id) {
    auto *Container = Opened.FindRef(Id).Get();
    if (!Container) return;
    auto &Kept = Records.FindOrAdd(Id);
    FRecord Record;
    Record.RestockTime = Kept.RestockTime;
    if (!Write(*Container, Record)) {
        UE_LOG(MythSaveLoad, Error, TEXT("The goods of container %s cannot be written, so it stays open"), *Id.ToDebugString());
        return;
    }
    Kept = MoveTemp(Record);
    Opened.Remove(Id);
    Container->TryResetSlots();
    Container->DestroyComponent();
}

void UMythicWorldStorage::HandleLeaving(const FMythicEntityId &Id) {
    if (auto *Container = Opened.FindRef(Id).Get()) Container->CloseForAll();
}

const UMythicStorageComponent *UMythicWorldStorage::ResolveSubject(FMythicEntityPresentationInstance Subject, FMythicEntityId &Id) const {
    const auto *World = GetWorld();
    const auto *Registry = World ? World->GetSubsystem<UMythicEntityPresentationRegistry>() : nullptr;
    const auto *Views = World ? World->GetSubsystem<UMythicNpcReplicationSubsystem>() : nullptr;
    if (!Registry || !Views || !Registry->ResolveAuthorityEntity(Subject, Id)) return nullptr;
    const auto View = Sites->FindView(Id);
    return View.IsSet() && View == Views->Resolve(Subject) ? FindSettings(Id) : nullptr;
}

void UMythicWorldStorage::GatherContextActions_Implementation(AController *, FMythicEntityPresentationInstance Subject,
    TArray<FMythicContextActionOffer> &Offers) const {
    FMythicEntityId Id;
    const auto *Settings = ResolveSubject(Subject, Id);
    if (!Settings || !Settings->OpenAction) return;
    auto &Offer = Offers.AddDefaulted_GetRef();
    Offer.Definition = Settings->OpenAction;
    Offer.Availability = EMythicContextActionAvailability::Available;
}

bool UMythicWorldStorage::CanExecuteContextAction_Implementation(AController *Viewer, FMythicEntityPresentationInstance Subject,
    FGameplayTag Action, int64, FGameplayTag &Failure) const {
    FMythicEntityId Id;
    const auto *Settings = ResolveSubject(Subject, Id);
    if (Cast<AMythicPlayerController>(Viewer) && Settings && Settings->OpenAction && Settings->OpenAction->ActionTag == Action) {
        Failure = {};
        return true;
    }
    Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
    return false;
}

bool UMythicWorldStorage::ExecuteContextAction_Implementation(AController *Viewer, FMythicEntityPresentationInstance Subject,
    FGameplayTag Action, int64 Revision, FGameplayTag &Failure) {
    if (!CanExecuteContextAction_Implementation(Viewer, Subject, Action, Revision, Failure)) return false;
    FMythicEntityId Id;
    ResolveSubject(Subject, Id);
    auto *Container = Open(Id);
    if (Container && CastChecked<AMythicPlayerController>(Viewer)->OpenContainer(*Container)) return true;
    if (Container && !Container->IsOpen()) PutAway(Id);
    Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
    return false;
}

bool UMythicWorldStorage::CaptureCheckpoint(FCheckpoint &Pending) const {
    Pending.Records = Records;
    for (const auto &[Id, Weak] : Opened) {
        const auto *Container = Weak.Get();
        if (Container && !Write(*Container, Pending.Records.FindOrAdd(Id))) return false;
    }
    return true;
}

void UMythicWorldStorage::SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending) {
    int32 Version = SaveVersion;
    int32 Count = Pending.Records.Num();
    Ar << Version << Count;
    // An identity, a time and an empty content row.
    constexpr int64 MinimumBytes = sizeof(uint8) + sizeof(FGuid) + sizeof(double) + sizeof(int32);
    if (Version != SaveVersion || Count < 0 || (Ar.IsLoading() && Count > (Ar.TotalSize() - Ar.Tell()) / MinimumBytes)) {
        Ar.SetError();
        return;
    }
    const auto Visit = [&Ar](FMythicEntityId &Id, FRecord &Record) {
        Id.SerializeAuthority(Ar);
        int32 Bytes = Record.Contents.Num();
        Ar << Record.RestockTime << Bytes;
        if (Ar.IsError() || !Id.IsValid() || !FMath::IsFinite(Record.RestockTime) || Record.RestockTime < 0. || Bytes < 0
            || (Ar.IsLoading() && Bytes > Ar.TotalSize() - Ar.Tell())) {
            Ar.SetError();
            return false;
        }
        if (Ar.IsLoading()) Record.Contents.SetNumUninitialized(Bytes);
        Ar.Serialize(Record.Contents.GetData(), Bytes);
        return !Ar.IsError();
    };
    if (Ar.IsLoading()) {
        Pending.Records.Reserve(Count);
        for (int32 Index = 0; Index < Count; ++Index) {
            FMythicEntityId Id;
            FRecord Record;
            if (!Visit(Id, Record)) return;
            Pending.Records.Add(Id, MoveTemp(Record));
        }
    } else {
        for (auto &[Id, Record] : Pending.Records) {
            if (!Visit(Id, Record)) return;
        }
    }
}

void UMythicWorldStorage::InstallCheckpoint(FCheckpoint &&Pending) {
    const auto Closing = MoveTemp(Opened);
    Opened.Reset();
    for (const auto &[Id, Weak] : Closing) {
        auto *Container = Weak.Get();
        if (!Container) continue;
        Container->OnUnused.Unbind();
        Container->CloseForAll();
        Container->TryResetSlots();
        Container->DestroyComponent();
    }
    Records = MoveTemp(Pending.Records);
}
