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
#include "Replication/MythicNpcReplication.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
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

UMythicContainerInventory *UMythicWorldStorage::Open(const FMythicEntityId &Id) {
    const auto *Settings = FindSettings(Id);
    const auto *Items = GetWorld()->GetGameInstance()->GetSubsystem<UItemizationSubsystem>();
    if (!Settings || !Settings->IsOpen(*Living, Id) || !Items || !Items->AreItemCreationClosuresPrewarmed()) return nullptr;
    auto *Container = Opened.FindRef(Id).Get();
    if (!Container) Container = Unpack(Id, *Settings);
    if (Container) Restock(Id, *Settings, *Container);
    return Container;
}

UMythicContainerInventory *UMythicWorldStorage::Unpack(const FMythicEntityId &Id, const UMythicContainerComponent &Settings) {
    auto *Host = AMythicLivingWorldReplicator::ForWorld(GetWorld());
    if (!Host) return nullptr;
    // The record keeps the goods it was opened with until the container closes.
    const auto *Record = Records.Find(Id);
    const bool bHasGoods = Record && !Record->Contents.IsEmpty();
    FSerializedInventoryData Saved;
    if (bHasGoods && !Saved.ReadResident(Record->Contents, Id)) {
        UE_LOG(MythSaveLoad, Error, TEXT("The saved goods of container %s cannot be read"), *Id.ToDebugString());
        return nullptr;
    }

    auto *Container = Settings.MakeGoods(*Host, *Living, Id);
    Container->InventoryProfile = Settings.Slots;
    Container->Subject = Id;
    UMythicContainerInventory::FPlace Place;
    if (const auto *Cover = Settings.Identity.LoadSynchronous()) Place.Name = Cover->PublicDisplayName;
    Place.Ownership = Settings.GetOwnership();
    Place.Location = Living->GetSites()->Find(Id)->Anchor;
    Place.Reach = Settings.Reach;
    Container->Describe(Place);
    if (Record && !Record->Memory.IsEmpty()) {
        FMemoryReader Reader(Record->Memory);
        Container->SerializeMemory(Reader);
        if (Reader.IsError()) UE_LOG(MythSaveLoad, Error, TEXT("Container %s forgot everything but its goods"), *Id.ToDebugString());
    }
    Container->SendToVisitorsOnly(NextGroup++);
    Container->SetIsReplicated(true);
    Container->RegisterComponent();
    if (bHasGoods && !FSerializedInventoryData::Deserialize(Container, Saved, FMythicInventoryRestoreContext::Resident(Id))) {
        Container->DestroyComponent();
        return nullptr;
    }
    Container->OnUnused.BindUObject(this, &ThisClass::PutAway, Id);
    Opened.Add(Id, Container);
    return Container;
}

void UMythicWorldStorage::Restock(const FMythicEntityId &Id, const UMythicContainerComponent &Settings, UMythicContainerInventory &Container) {
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    const auto Stock = Settings.GetStock(*Living, Id);
    if (const auto *Record = Records.Find(Id)) {
        const bool bDue = Record->RestockTime > 0. && Record->RestockTime <= Now;
        if (!bDue || (Stock.bOnlyWhenEmpty && !Container.IsEmpty())) return;
    }
    MythicContainerStock::Fill(Container, Stock, GetTypeHash(Id), Now);
    Records.FindOrAdd(Id).RestockTime = Stock.GetNextDelivery(Now, 0., Container.IsEmpty());
}

bool UMythicWorldStorage::Write(UMythicContainerInventory &Container, FRecord &Record) const {
    const bool bEmpty = Container.IsEmpty();
    if (const auto *Settings = FindSettings(Container.Subject)) {
        Record.RestockTime = Settings->GetStock(*Living, Container.Subject)
            .GetNextDelivery(UMythicClockSubsystem::Now(*GetWorld()), Record.RestockTime, bEmpty);
    }
    Record.Memory.Reset();
    FMemoryWriter Memory(Record.Memory);
    Container.SerializeMemory(Memory);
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

void UMythicWorldStorage::Close(const FMythicEntityId &Id) {
    if (auto *Container = Opened.FindRef(Id).Get()) Container->CloseForAll();
}

const UMythicContainerComponent *UMythicWorldStorage::ResolveSubject(FMythicEntityPresentationInstance Subject, FMythicEntityId &Id) const {
    const auto *World = GetWorld();
    const auto *Registry = World ? World->GetSubsystem<UMythicEntityPresentationRegistry>() : nullptr;
    const auto *Views = World ? World->GetSubsystem<UMythicNpcReplicationSubsystem>() : nullptr;
    if (!Registry || !Views || !Registry->ResolveAuthorityEntity(Subject, Id)) return nullptr;
    const auto View = Living->GetSites()->FindView(Id);
    return View.IsSet() && View == Views->Resolve(Subject) ? FindSettings(Id) : nullptr;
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
    auto *Container = Open(Id);
    if (Container && CastChecked<AMythicPlayerController>(Viewer)->OpenContainer(*Container)) return true;
    if (Container && !Container->IsOpen()) PutAway(Id);
    Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
    return false;
}

bool UMythicWorldStorage::CaptureCheckpoint(FCheckpoint &Pending) const {
    Pending.Records = Records;
    for (const auto &[Id, Weak] : Opened) {
        auto *Container = Weak.Get();
        if (Container && !Write(*Container, Pending.Records.FindOrAdd(Id))) return false;
    }
    return true;
}

void UMythicWorldStorage::SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending) {
    int32 Version = SaveVersion;
    int32 Count = Pending.Records.Num();
    Ar << Version << Count;
    // An identity, a time and two empty rows of bytes.
    constexpr int64 MinimumBytes = sizeof(uint8) + sizeof(FGuid) + sizeof(double) + 2 * sizeof(int32);
    if (Version != SaveVersion || Count < 0 || (Ar.IsLoading() && Count > (Ar.TotalSize() - Ar.Tell()) / MinimumBytes)) {
        Ar.SetError();
        return;
    }
    const auto VisitBytes = [&Ar](TArray<uint8> &Bytes) {
        int32 Size = Bytes.Num();
        Ar << Size;
        if (Ar.IsError() || Size < 0 || (Ar.IsLoading() && Size > Ar.TotalSize() - Ar.Tell())) {
            Ar.SetError();
            return;
        }
        if (Ar.IsLoading()) Bytes.SetNumUninitialized(Size);
        Ar.Serialize(Bytes.GetData(), Size);
    };
    const auto Visit = [&](FMythicEntityId &Id, FRecord &Record) {
        Id.SerializeAuthority(Ar);
        Ar << Record.RestockTime;
        if (!Id.IsValid() || !FMath::IsFinite(Record.RestockTime) || Record.RestockTime < 0.) Ar.SetError();
        if (!Ar.IsError()) VisitBytes(Record.Contents);
        if (!Ar.IsError()) VisitBytes(Record.Memory);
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
