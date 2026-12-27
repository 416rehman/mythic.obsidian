#include "Itemization/Vendor/MythicVendorComponent.h"

#include "GameFramework/Actor.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Itemization/Vendor/MythicVendorInventory.h"
#include "Itemization/Vendor/MythicWorldVendors.h"
#include "Rewards/LootReward.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicVendorComponent)

#define LOCTEXT_NAMESPACE "MythicVendor"

bool UMythicVendorComponent::IsOpen(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const {
    return Living.GetVendors()->FindDuty(Id).IsSet();
}

void UMythicVendorComponent::GatherChoices(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id,
    const FMythicParticipant &User, const FMythicShelf &Shelf, TArray<FMythicWorldActionOffer> &Offers) const {
    const auto &Vendors = *Living.GetVendors();
    const auto Duty = Vendors.GetKeeper(Id) == User.GetId() ? TOptional<FMythicPostDuty>() : Vendors.FindDuty(Id);
    if (!Duty) return;
    const auto &World = *Living.GetWorld();
    FMythicVendorPricing(World, Terms, Duty->Faction, FMythicVendorPricing::FindScarcity(World, Duty->Faction)).Offer(User, *OpenAction, Shelf.Goods, Offers);
}

UMythicLootTable *UMythicVendorComponent::FindExtraStock(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const {
    const auto Duty = Living.GetVendors()->FindDuty(Id);
    return Duty ? Living.GetRoleCatalog().Find(Duty->Role)->TradeStock.Get() : nullptr;
}

UMythicContainerInventory *UMythicVendorComponent::MakeGoods(AActor &Host, const UMythicLivingWorldSubsystem &Living,
    const FMythicEntityId &Id) const {
    auto *Goods = NewObject<UMythicVendorInventory>(&Host);
    const auto Duty = Living.GetVendors()->FindDuty(Id);
    Goods->Staff(Terms, Living.GetVendors()->GetKeeper(Id), Duty ? Duty->Faction : FMythicFactionId());
    return Goods;
}

#if WITH_EDITOR
void UMythicVendorComponent::FindProblems(TArray<FText> &Problems) const {
    Super::FindProblems(Problems);
    const auto &Roles = MythicNpcSpawner::GetRoles();
    const auto *Job = Roles.FindAssignment(KeeperAssignment);
    const auto *Role = Job ? Roles.Find(Job->Role) : nullptr;
    if (!Role || !Role->TradeStock.IsValid()) {
        Problems.Add(LOCTEXT("Keeper", "Choose a Keeper Assignment whose role has Trade Stock. Without one, the stall never opens."));
    }
}
#endif

#undef LOCTEXT_NAMESPACE
