#include "Itemization/Vendor/MythicWorldVendors.h"

#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActions.h"
#include "Itemization/Storage/MythicWorldStorage.h"
#include "Itemization/Vendor/MythicVendorComponent.h"
#include "Rewards/LootReward.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWorldVendors)

void UMythicWorldVendors::Initialize(UMythicLivingWorldSubsystem &InLiving) {
    Living = &InLiving;
    Living->GetSites()->OnArrived.AddUObject(this, &ThisClass::HandleArrived);
    Living->GetSites()->OnLeaving.AddUObject(this, &ThisClass::HandleLeaving);
    Living->OnPopulationReady.AddUObject(this, &ThisClass::HirePopulation);
}

const UMythicVendorComponent *UMythicWorldVendors::FindSettings(const FMythicEntityId &Stall) const {
    const auto *Site = Living->GetSites()->Find(Stall);
    return Site ? Cast<UMythicVendorComponent>(Site->Settings.Get()) : nullptr;
}

TOptional<FMythicWorldActionOffer> UMythicWorldVendors::FindTrade(const FMythicEntityId &Keeper,
    const FMythicParticipant &Customer, FMythicEntityId &OutStall) const {
    OutStall = Living->GetDesignerSpawnerRegistry()->FindPost(Keeper);
    if (!OutStall.IsValid() || GetKeeper(OutStall) != Keeper) return {};
    const auto *Site = Living->GetSites()->Find(OutStall);
    const auto *Stall = Site ? Cast<UMythicVendorComponent>(Site->Settings.Get()) : nullptr;
    if (!Stall || !Stall->OpenAction
        || !Stall->OpenAction->IsInRange(FVector::DistSquared(Customer.GetLocation(), Site->Anchor))) return {};

    TArray<FMythicWorldActionOffer> Offers;
    Living->GetWorldActions()->Gather(Customer, OutStall, Offers);
    for (const auto &Offer : Offers) {
        if (Offer.Definition == Stall->OpenAction && Offer.IsAvailable()) return Offer;
    }
    return {};
}

TOptional<FMythicPostDuty> UMythicWorldVendors::FindDuty(const FMythicEntityId &Stall) const {
    const auto Keeper = GetKeeper(Stall);
    if (!Keeper.IsValid() || !Living->IsSystemActive()) return {};
    const auto Duty = Living->GetDesignerSpawnerRegistry()->ReadDuty(Keeper);
    const auto *Role = Living->GetRoleCatalog().Find(Duty.Role);
    if (!Duty.bWorking || !Duty.Faction.IsValid() || !Role || !Role->TradeStock.IsValid()) return {};
    return Duty;
}

void UMythicWorldVendors::HandleArrived(const FMythicEntityId &Site) {
    if (!FindSettings(Site)) return;
    auto &Keeper = Keepers.FindOrAdd(Site);
    // Before the population is ready there is nobody to hire.
    if (Living->IsSystemActive()) Hire(Site, Keeper);
}

void UMythicWorldVendors::HandleLeaving(const FMythicEntityId &Site) {
    FMythicEntityId Keeper;
    if (Keepers.RemoveAndCopyValue(Site, Keeper)) Living->GetDesignerSpawnerRegistry()->UnbindPost(Keeper);
}

void UMythicWorldVendors::HirePopulation() {
    for (auto &[Stall, Keeper] : Keepers) Hire(Stall, Keeper);
}

void UMythicWorldVendors::Hire(const FMythicEntityId &Stall, FMythicEntityId &Keeper) {
    const auto *Settings = FindSettings(Stall);
    if (!Settings) return;
    auto *Posts = Living->GetDesignerSpawnerRegistry();
    Posts->UnbindPost(Keeper);
    const auto &Pose = Living->GetSites()->Find(Stall)->Pose;
    Keeper = Posts->BindPost(Stall, Settings->KeeperAssignment, FTransform(Pose.GetRotation(), Pose.TransformPosition(Settings->KeeperPost)),
        UMythicDesignerSpawnerRegistry::FPostChanged::CreateUObject(this, &ThisClass::HandleDuty, Stall));
}

void UMythicWorldVendors::HandleDuty(const FMythicPostDuty &, FMythicEntityId Stall) {
    if (!FindDuty(Stall)) Living->GetStorage()->Close(Stall);
}
