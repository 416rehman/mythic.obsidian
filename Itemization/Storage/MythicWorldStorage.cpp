#include "Itemization/Storage/MythicWorldStorage.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/Storage/MythicContainerComponent.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Mythic.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "Utility/MythicArchive.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWorldStorage)

void UMythicWorldStorage::Initialize(UMythicLivingWorldSubsystem &InLiving) {
    Living = &InLiving;
    Living->GetSites()->OnLeaving.AddUObject(this, &ThisClass::Close);
}

const UMythicContainerComponent *UMythicWorldStorage::FindSettings(const FMythicEntityId &Id) const {
    const auto *Site = Living->GetSites()->Find(Id);
    return Site ? Cast<UMythicContainerComponent>(Site->Settings.Get()) : nullptr;
}

UMythicContainerInventory *UMythicWorldStorage::Open(const FMythicEntityId &Site, const FMythicEntityId &Visitor) {
    const auto *Settings = FindSettings(Site);
    const auto *Items = GetWorld()->GetGameInstance()->GetSubsystem<UItemizationSubsystem>();
    if (!Settings || !Settings->IsOpen(*Living, Site) || !Items || !Items->AreItemCreationClosuresPrewarmed()) return nullptr;
    const bool bPrivate = Settings->IsPrivate();
    if (bPrivate && !Visitor.IsValid()) return nullptr;
    const FKey Key{Site, bPrivate ? Visitor : FMythicEntityId()};
    auto *Container = Opened.FindRef(Key).Get();
    if (!Container) Container = Unpack(Key, *Settings);
    if (!Container) return nullptr;
    if (!bPrivate) Restock(Key, *Settings, *Container);
    Container->CatchUp();
    return Container;
}

UMythicContainerInventory *UMythicWorldStorage::Unpack(const FKey &Key, const UMythicContainerComponent &Settings) {
    auto *Host = AMythicLivingWorldReplicator::ForWorld(GetWorld());
    if (!Host) return nullptr;
    // The record keeps the goods it was opened with until the container closes.
    const auto *Record = Records.Find(Key);
    const bool bHasGoods = Record && !Record->Contents.IsEmpty();
    FSerializedInventoryData Saved;
    if (bHasGoods && !Saved.ReadResident(Record->Contents, Key.Site)) {
        UE_LOG(MythSaveLoad, Error, TEXT("The saved goods of container %s cannot be read"), *Key.Site.ToDebugString());
        return nullptr;
    }

    auto *Container = Settings.MakeGoods(*Host, *Living, Key.Site);
    Container->InventoryProfile = Settings.Slots;
    Container->Subject = Key.Site;
    Container->Holder = Key.Holder;
    UMythicContainerInventory::FPlace Place;
    Place.Name = Settings.GetPlaceName(*Living, Key.Site);
    Place.Ownership = Settings.GetOwnership();
    Place.Location = Living->GetSites()->Find(Key.Site)->Anchor;
    Place.Reach = Settings.Reach;
    Container->Describe(Place);
    if (Record && !Record->Memory.IsEmpty()) {
        FMemoryReader Reader(Record->Memory);
        Container->SerializeMemory(Reader);
        if (Reader.IsError()) UE_LOG(MythSaveLoad, Error, TEXT("Container %s forgot everything but its goods"), *Key.Site.ToDebugString());
    }
    Container->SendToVisitorsOnly(NextGroup++);
    Container->SetIsReplicated(true);
    Container->RegisterComponent();
    if (bHasGoods && !FSerializedInventoryData::Deserialize(Container, Saved, FMythicInventoryRestoreContext::Resident(Key.Site))) {
        Container->DestroyComponent();
        return nullptr;
    }
    Container->OnUnused.BindUObject(this, &ThisClass::PutAway, Key);
    Opened.Add(Key, Container);
    return Container;
}

void UMythicWorldStorage::Restock(const FKey &Key, const UMythicContainerComponent &Settings, UMythicContainerInventory &Container) {
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    const auto Stock = Settings.GetStock(*Living, Key.Site);
    if (const auto *Record = Records.Find(Key)) {
        const bool bDue = Record->RestockTime > 0. && Record->RestockTime <= Now;
        if (!bDue || (Stock.bOnlyWhenEmpty && !Container.IsEmpty())) return;
    }
    MythicContainerStock::Fill(Container, Stock, GetTypeHash(Key.Site), Now);
    Records.FindOrAdd(Key).RestockTime = Stock.GetNextDelivery(Now, 0., Container.IsEmpty());
}

bool UMythicWorldStorage::Write(UMythicContainerInventory &Container, FRecord &Record) const {
    const bool bEmpty = Container.IsEmpty();
    const auto *Settings = FindSettings(Container.Subject);
    if (Settings && !Settings->IsPrivate()) {
        Record.RestockTime = Settings->GetStock(*Living, Container.Subject)
            .GetNextDelivery(UMythicClockSubsystem::Now(*GetWorld()), Record.RestockTime, bEmpty);
    }
    Record.bOccupied = Container.IsOccupied();
    Record.Memory.Reset();
    FMemoryWriter Memory(Record.Memory);
    Container.SerializeMemory(Memory);
    Record.Contents.Reset();
    return bEmpty || FSerializedInventoryData().WriteResident(Container.GetAllSlots(), Container.Subject, Record.Contents);
}

void UMythicWorldStorage::PutAway(FKey Key) {
    auto *Container = Opened.FindRef(Key).Get();
    if (!Container) return;
    FRecord Record;
    if (const auto *Kept = Records.Find(Key)) Record.RestockTime = Kept->RestockTime;
    if (!Write(*Container, Record)) {
        UE_LOG(MythSaveLoad, Error, TEXT("The goods of container %s cannot be written, so it stays open"), *Key.Site.ToDebugString());
        return;
    }
    if (Key.Holder.IsValid() && !Record.bOccupied) {
        // A shared container keeps an empty record, or its first goods would come again.
        Records.Remove(Key);
    } else {
        Records.Add(Key, MoveTemp(Record));
    }
    Opened.Remove(Key);
    Container->TryResetSlots();
    Container->DestroyComponent();
    OnPutAway.Broadcast(Key.Site);
}

void UMythicWorldStorage::Close(const FMythicEntityId &Site) {
    TArray<UMythicContainerInventory *, TInlineAllocator<4>> Closing;
    for (const auto &[Key, Weak] : Opened) {
        auto *Container = Key.Site == Site ? Weak.Get() : nullptr;
        if (Container) Closing.Add(Container);
    }
    for (auto *Container : Closing) Container->CloseForAll();
}

bool UMythicWorldStorage::IsOpen(const FMythicEntityId &Site) const {
    for (const auto &[Key, Weak] : Opened) {
        if (Key.Site == Site && Weak.IsValid()) return true;
    }
    return false;
}

bool UMythicWorldStorage::IsEmpty(const FMythicEntityId &Site) const {
    if (IsOpen(Site)) return false;
    for (const auto &[Key, Record] : Records) {
        if (Key.Site == Site && Record.bOccupied) return false;
    }
    return true;
}

void UMythicWorldStorage::Forget(const FMythicEntityId &Site) {
    for (auto It = Records.CreateIterator(); It; ++It) {
        if (It.Key().Site == Site) It.RemoveCurrent();
    }
}

const UMythicContainerComponent *UMythicWorldStorage::ResolveSubject(FMythicEntityPresentationInstance Subject, FMythicEntityId &Id) const {
    const auto *Site = Living->GetSites()->Resolve(Subject, Id);
    return Site ? Cast<UMythicContainerComponent>(Site->Settings.Get()) : nullptr;
}

void UMythicWorldStorage::GatherContextActions_Implementation(AController *, FMythicEntityPresentationInstance Subject,
    TArray<FMythicContextActionOffer> &Offers) const {
    FMythicEntityId Id;
    const auto *Settings = ResolveSubject(Subject, Id);
    if (!Settings || !Settings->OpenAction) return;
    auto &Offer = Offers.AddDefaulted_GetRef();
    Offer.Definition = Settings->OpenAction;
    if (Settings->IsOpen(*Living, Id)) {
        Offer.Availability = EMythicContextActionAvailability::Available;
    } else {
        Offer.Availability = EMythicContextActionAvailability::UnavailableWithReason;
        Offer.UnavailableReasonTag = CONTEXT_ACTION_REASON_UNAVAILABLE;
    }
}

bool UMythicWorldStorage::CanExecuteContextAction_Implementation(AController *Viewer, FMythicEntityPresentationInstance Subject,
    FGameplayTag Action, int64, FGameplayTag &Failure) const {
    FMythicEntityId Id;
    const auto *Settings = ResolveSubject(Subject, Id);
    if (Cast<AMythicPlayerController>(Viewer) && Settings && Settings->OpenAction && Settings->OpenAction->ActionTag == Action
        && Settings->IsOpen(*Living, Id)) {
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
    auto *Player = CastChecked<AMythicPlayerController>(Viewer);
    const auto *State = Player->GetPlayerState<AMythicPlayerState>();
    auto *Container = Open(Id, State ? State->GetPersistentEntityId() : FMythicEntityId());
    if (Container && Player->OpenContainer(*Container)) return true;
    if (Container) Container->PutAwayIfUnused();
    Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
    return false;
}

bool UMythicWorldStorage::CaptureCheckpoint(FCheckpoint &Pending) const {
    Pending.Records = Records;
    for (const auto &[Key, Weak] : Opened) {
        auto *Container = Weak.Get();
        if (Container && !Write(*Container, Pending.Records.FindOrAdd(Key))) return false;
    }
    return true;
}

void UMythicWorldStorage::SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending) {
    int32 Version = SaveVersion;
    int32 Count = Pending.Records.Num();
    Ar << Version << Count;
    // Two identities, a time, a flag and two empty rows of bytes.
    constexpr int64 MinimumBytes = 2 * (sizeof(uint8) + sizeof(FGuid)) + sizeof(double) + sizeof(uint32) + 2 * sizeof(int32);
    if (Version != SaveVersion || Count < 0 || (Ar.IsLoading() && Count > (Ar.TotalSize() - Ar.Tell()) / MinimumBytes)) {
        Ar.SetError();
        return;
    }
    const auto Visit = [&Ar](FKey &Key, FRecord &Record) {
        Key.Site.SerializeAuthority(Ar);
        Key.Holder.SerializeAuthority(Ar);
        Ar << Record.RestockTime << Record.bOccupied;
        if (!Key.Site.IsValid() || !FMath::IsFinite(Record.RestockTime) || Record.RestockTime < 0.) Ar.SetError();
        if (!Ar.IsError()) MythicArchive::VisitBytes(Ar, Record.Contents);
        if (!Ar.IsError()) MythicArchive::VisitBytes(Ar, Record.Memory);
        return !Ar.IsError();
    };
    if (Ar.IsLoading()) {
        Pending.Records.Reserve(Count);
        for (int32 Index = 0; Index < Count; ++Index) {
            FKey Key;
            FRecord Record;
            if (!Visit(Key, Record)) return;
            Pending.Records.Add(Key, MoveTemp(Record));
        }
    } else {
        for (const auto &[Key, Record] : Pending.Records) {
            if (!Visit(const_cast<FKey &>(Key), const_cast<FRecord &>(Record))) return;
        }
    }
}

void UMythicWorldStorage::InstallCheckpoint(FCheckpoint &&Pending) {
    const auto Closing = MoveTemp(Opened);
    Opened.Reset();
    for (const auto &[Key, Weak] : Closing) {
        auto *Container = Weak.Get();
        if (!Container) continue;
        Container->OnUnused.Unbind();
        Container->CloseForAll();
        Container->TryResetSlots();
        Container->DestroyComponent();
    }
    Records = MoveTemp(Pending.Records);
}
