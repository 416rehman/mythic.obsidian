#include "World/LivingWorld/Changes/MythicStores.h"

#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Ownership/MythicOwnership.h"

namespace {
    void MoveUnits(UMythicLivingWorldSubsystem &Living, FMythicFactionId Side, EMythicResourceType Resource, float Units, FMythicWorldCause &Cause) {
        FMythicStoresChange Change;
        Change.Resource = Resource;
        Change.Amount = Units;
        Cause.Giver = Side;
        Living.Change(Change, Cause);
    }

    bool HasStores(const UMythicLivingWorldSubsystem &Living, FMythicFactionId Side) {
        const auto *Factions = Living.GetFactionDatabase();
        return Factions && Factions->HasEconomy(Side);
    }

    bool IsCoin(const UItemDefinition &Goods) { return Goods.ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY); }
}

bool MythicStores::IsOutsider(const UMythicLivingWorldSubsystem &Living, FMythicFactionId Side, const FMythicEntityId &Who) {
    return HasStores(Living, Side) && Who.IsValid()
        && (Who.GetDomain() == EMythicEntityDomain::PlayerCharacter || MythicCurrency::ResolveNpcFaction(*Living.GetWorld(), Who) != Side);
}

TOptional<int32> MythicStores::CountGoods(const UMythicLivingWorldSubsystem &Living, FMythicFactionId Side, const UItemDefinition &Goods) {
    if (!HasStores(Living, Side)) return {};
    if (IsCoin(Goods)) return CountCoins(Living, Side);
    const auto &Settings = UMythicWorldSimulationSettings::Get();
    const auto Resource = Settings.FindReserve(Goods);
    if (!Resource) return {};
    return FMath::Max(0, FMath::FloorToInt32(Living.GetStores(Side).GetResource(*Resource) * Settings.Trading.GoodsPerUnit));
}

int32 MythicStores::CountCoins(const UMythicLivingWorldSubsystem &Living, FMythicFactionId Side) {
    if (!HasStores(Living, Side)) return 0;
    return FMath::Max(0, FMath::FloorToInt32(Living.GetStores(Side).Wealth * UMythicWorldSimulationSettings::Get().Trading.CoinsPerUnit));
}

int32 MythicStores::FindPurse(const UMythicLivingWorldSubsystem &Living, FMythicFactionId Side, const FMythicEntityId &Who) {
    return IsOutsider(Living, Side, Who) ? CountCoins(Living, Side) : MAX_int32;
}

void MythicStores::MoveGoods(UMythicLivingWorldSubsystem &Living, FMythicFactionId Side, const UItemDefinition &Goods, int32 Pieces, FMythicWorldCause Cause) {
    if (Pieces == 0) return;
    if (IsCoin(Goods)) {
        MoveCoins(Living, Side, Pieces, Cause);
        return;
    }
    const auto &Settings = UMythicWorldSimulationSettings::Get();
    const auto Resource = Settings.FindReserve(Goods);
    if (!Resource) return;
    MoveUnits(Living, Side, *Resource, Pieces / Settings.Trading.GoodsPerUnit, Cause);
    Living.OnGoodsMoved.Broadcast(Side, Goods, Pieces, Cause.Who);
}

void MythicStores::MoveCoins(UMythicLivingWorldSubsystem &Living, FMythicFactionId Side, int32 Coins, FMythicWorldCause Cause) {
    if (Coins == 0) return;
    MoveUnits(Living, Side, EMythicResourceType::Wealth, Coins / UMythicWorldSimulationSettings::Get().Trading.CoinsPerUnit, Cause);
}

void MythicStores::MoveProperty(UMythicLivingWorldSubsystem &Living, const FMythicOwner &Owner, const FMythicEntityId &Who, const FVector &Place,
    const UItemDefinition &Goods, int32 Pieces) {
    if (!IsOutsider(Living, Owner.Faction, Who)) return;
    MoveGoods(Living, Owner.Faction, Goods, Pieces,
        {Who, Pieces < 0 ? TAG_LIVINGWORLD_ACTION_THEFT_STEAL : TAG_LIVINGWORLD_ACTION_PROPERTY_GIVE, Owner.Faction, Place});
}

FMythicOwner MythicStores::FindLandOwner(const UMythicLivingWorldSubsystem &Living, const FVector &Place, const FMythicEntityId &Who) {
    const auto *Grid = Living.GetTerritoryGrid();
    const auto Holder = Grid ? Grid->GetDominantFaction(Grid->WorldToCell(Place)) : FMythicFactionId();
    return IsOutsider(Living, Holder, Who) ? FMythicOwner{Holder} : FMythicOwner();
}

void MythicStores::TakeFromLand(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Who, const FVector &Place, TConstArrayView<FTaken> Goods) {
    const auto Owner = FindLandOwner(Living, Place, Who);
    if (!Owner.IsOwned() || Goods.IsEmpty()) return;
    for (const auto &[Kind, Pieces] : Goods) {
        if (Kind) MoveGoods(Living, Owner.Faction, *Kind, -Pieces, {Who, TAG_LIVINGWORLD_ACTION_PROPERTY_GATHER, Owner.Faction, Place});
    }
    auto &World = *Living.GetWorld();
    auto *Actions = World.GetSubsystem<UMythicActionEventSubsystem>();
    if (!Actions) return;
    FMythicActionEvent Gathering;
    Gathering.Perpetrator = MythicCurrency::ResolveActorForEntity(&World, Who);
    Gathering.PerpetratorId = Who;
    Gathering.IncidentLocation = Place;
    Gathering.VictimFactionOverride = Owner.Faction;
    Gathering.ActionTag = TAG_LIVINGWORLD_ACTION_PROPERTY_GATHER;
    Gathering.CategoryFlags = EMythicEventCategory::Trade;
    Actions->SubmitAction(Gathering);
}
