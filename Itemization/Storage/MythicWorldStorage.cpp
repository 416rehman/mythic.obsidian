#include "Itemization/Storage/MythicWorldStorage.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/Storage/MythicContainerComponent.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Mythic.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "Rewards/LootReward.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "Utility/MythicArchive.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/Changes/MythicStores.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWorldStorage)

namespace {
TArray<TWeakObjectPtr<const UItemDefinition>> ListGoods(const UMythicContainerInventory &Container, bool bForSale) {
    TArray<TWeakObjectPtr<const UItemDefinition>> Kinds;
    for (const auto &Slot : Container.GetAllSlots()) {
        const auto *Item = bForSale || Slot.bCanPlayerTake ? Slot.SlottedItemInstance.Get() : nullptr;
        if (Item) Kinds.AddUnique(Item->GetItemDefinition());
    }
    return Kinds;
}
}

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
    Place.Location = Living->GetSites()->Find(Key.Site)->Anchor;
    Place.Reach = Settings.Reach;
    Place.bIsStore = Settings.DescribeUse({}).bStored;
    Container->Describe(Place);
    if (Record && !Record->Memory.IsEmpty()) {
        FMemoryReader Reader(Record->Memory);
        Container->SerializeMemory(Reader);
        if (Reader.IsError()) UE_LOG(MythSaveLoad, Error, TEXT("Container %s forgot everything but its goods"), *Key.Site.ToDebugString());
    }
    Container->SendToVisitorsOnly(NextGroup++);
    Container->SetIsReplicated(true);
    Container->RegisterComponent();
    // Iris needs the registered component's handle to apply the visitor group to its entire inventory.
    UE::Net::FReplicationSystemUtil::UpdateSubObjectGroupMemberships(Container, GetWorld());
    if (bHasGoods) {
        Settings.FitSavedGoods(*Container, Saved.Slots);
        if (!FSerializedInventoryData::Deserialize(Container, Saved, FMythicInventoryRestoreContext::Resident(Key.Site))) {
            Container->DestroyComponent();
            return nullptr;
        }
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
    const auto Side = Container.FindSupplier();
    // What lies here already is part of the stores.
    const auto CountLeft = [&](const UItemDefinition &Goods) {
        const auto Stored = MythicStores::CountGoods(*Living, Side, Goods);
        if (!Stored) return MAX_int32;
        const auto &Simulation = UMythicWorldSimulationSettings::Get();
        const auto Reserve = Simulation.FindReserve(Goods);
        int32 Shown = 0;
        for (const auto &Slot : Container.GetAllSlots()) {
            const auto *Item = Slot.SlottedItemInstance.Get();
            if (Item && Simulation.FindReserve(*Item->GetItemDefinition()) == Reserve) Shown += Item->GetStacks();
        }
        return *Stored - Shown;
    };
    for (int32 Slot = Container.GetNumSlots() - 1; Slot >= 0; --Slot) {
        auto *Item = Container.GetAllSlots()[Slot].SlottedItemInstance.Get();
        const int32 Left = Item ? CountLeft(*Item->GetItemDefinition()) : 0;
        // The town used up what nobody bought.
        if (Left < 0) Container.ServerRemoveItem(Item, FMath::Min(-Left, Item->GetStacks()));
    }
    MythicContainerStock::Fill(Container, Stock, GetTypeHash(Key.Site), Now, CountLeft);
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
    Record.Inside = ListGoods(Container, Settings && Settings->ShowsGoods());
    Record.AskingPrice = Container.GetAskingPrice();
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

bool UMythicWorldStorage::IsAbandoned(const FKey &Key) const {
    return Key.Holder.GetDomain() == EMythicEntityDomain::LivingWorld && Living->GetPersistentNPCRegistry()->IsPermaDead(Key.Holder);
}

bool UMythicWorldStorage::IsEmpty(const FMythicEntityId &Site) const {
    if (IsOpen(Site)) return false;
    for (const auto &[Key, Record] : Records) {
        if (Key.Site == Site && Record.bOccupied && !IsAbandoned(Key)) return false;
    }
    return true;
}

void UMythicWorldStorage::Forget(const FMythicEntityId &Site) {
    for (auto It = Records.CreateIterator(); It; ++It) {
        if (It.Key().Site == Site) It.RemoveCurrent();
    }
}

TArray<FMythicOfferedGoods> UMythicWorldStorage::FindGoods(const FMythicParticipant &User, const FMythicEntityId &Site,
    const UMythicContainerComponent &Settings) const {
    TArray<FMythicOfferedGoods> Goods;
    if (Settings.IsPrivate()) {
        // Everybody knows what they left at a place of their own.
        const auto *Mine = Records.Find({Site, User.GetId()});
        if (!Mine || !Mine->Inside) return Goods;
        for (const auto &Definition : *Mine->Inside) {
            if (Definition.IsValid()) Goods.Add({Definition.Get()});
        }
        return Goods;
    }
    const bool bKnows = Settings.ShowsGoods()
        || MythicProperty::IsShared(*Living, MythicProperty::FindOwner(*Living, Site), User.GetId(), User.GetFaction());
    if (const auto *Container = bKnows ? Opened.FindRef({Site}).Get() : nullptr) {
        for (const auto &Definition : ListGoods(*Container, Settings.ShowsGoods())) Goods.Add({Definition.Get()});
        return Goods;
    }
    const auto *Record = bKnows ? Records.Find({Site}) : nullptr;
    const bool bDelivered = Record && Record->RestockTime > 0. && Record->RestockTime <= UMythicClockSubsystem::Now(*GetWorld());
    if (Record && Record->Inside && !bDelivered) {
        for (const auto &Definition : *Record->Inside) {
            if (Definition.IsValid()) Goods.Add({Definition.Get()});
        }
        return Goods;
    }
    const auto Expect = [&Goods, &Settings](const UMythicLootTable *Table) {
        if (!Table) return;
        Goods.Reserve(Goods.Num() + Table->Entries.Num());
        for (const auto &Row : Table->Entries) {
            const float Chance = Table->DropChance * (Row.OverrideDropChance > 0.f ? Row.OverrideDropChance : Settings.Stock.DefaultRowChance);
            if (Row.Item) Goods.Add({Row.Item, Chance});
        }
    };
    Expect(Settings.FindExtraStock(*Living, Site));
    for (const auto &Table : Settings.Stock.Tables) Expect(Table);
    return Goods;
}

float UMythicWorldStorage::FindAskingPrice(const FMythicEntityId &Site) const {
    if (const auto *Container = Opened.FindRef({Site}).Get()) return Container->GetAskingPrice();
    const auto *Record = Records.Find({Site});
    return Record ? Record->AskingPrice : FRecord().AskingPrice;
}

bool UMythicWorldStorage::Show(FMythicParticipant &User, const FMythicEntityId &Site) {
    auto *Container = Open(Site, User.GetId());
    if (!Container) return false;
    const bool bVisited = User.Visit(*Container);
    Container->PutAwayIfUnused();
    return bVisited;
}

void UMythicWorldStorage::GatherActions(const FMythicParticipant &User, const FMythicEntityId &Subject,
    TArray<FMythicWorldActionOffer> &Offers) const {
    const auto *Settings = FindSettings(Subject);
    if (!Settings || !Settings->OpenAction || !User.HasHands()) return;
    auto &Offer = Offers.Emplace_GetRef(*Settings->OpenAction, Settings->DescribeUse(FindGoods(User, Subject, *Settings)));
    Offer.Effect.Against(MythicProperty::FindOwner(*Living, Subject));
    if (!Settings->IsOpen(*Living, Subject)) Offer.Refuse(CONTEXT_ACTION_REASON_UNAVAILABLE);
}

void UMythicWorldStorage::GatherChoices(const FMythicParticipant &User, const FMythicEntityId &Subject,
    TArray<FMythicWorldActionOffer> &Offers) const {
    const auto *Settings = FindSettings(Subject);
    if (!Settings || !Settings->OpenAction || !User.HasHands() || !Settings->IsOpen(*Living, Subject)) return;
    FMythicShelf Shelf;
    if (Settings->ShowsGoods()) Shelf = {FindGoods(User, Subject, *Settings), FindAskingPrice(Subject)};
    Settings->GatherChoices(*Living, Subject, User, Shelf, Offers);
}

bool UMythicWorldStorage::Perform(FMythicParticipant &User, const FMythicEntityId &Subject, const FMythicWorldActionOffer &Offer,
    FGameplayTag &Failure) {
    if (!Offer.Choice.IsValid()) {
        if (Show(User, Subject)) return true;
    } else if (auto *Container = Open(Subject, User.GetId())) {
        const bool bBegun = Container->Begin(User, Offer.Choice);
        Container->PutAwayIfUnused();
        if (bBegun) return true;
    }
    Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
    return false;
}

bool UMythicWorldStorage::CaptureCheckpoint(FCheckpoint &Pending) const {
    Pending.Records = Records.FilterByPredicate([this](const auto &Row) { return !IsAbandoned(Row.Key); });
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
