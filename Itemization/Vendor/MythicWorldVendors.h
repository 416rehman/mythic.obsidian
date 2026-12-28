#pragma once

#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "MythicWorldVendors.generated.h"

class UMythicLivingWorldSubsystem;
class UMythicVendorComponent;

/** The residents who keep the stalls in the loaded part of the world. */
UCLASS()
class MYTHIC_API UMythicWorldVendors final : public UObject {
    GENERATED_BODY()

public:
    void Initialize(UMythicLivingWorldSubsystem &InLiving);

    /** The resident who keeps a stall. Invalid when nobody does. */
    FMythicEntityId GetKeeper(const FMythicEntityId &Stall) const { return Keepers.FindRef(Stall); }

    /** The same action as using the open counter, while standing in reach of it. */
    TOptional<FMythicWorldActionOffer> FindTrade(const FMythicEntityId &Keeper, const FMythicParticipant &Customer,
        FMythicEntityId &OutStall) const;

    /** What the keeper is doing for the stall, or nothing while it is closed. */
    TOptional<FMythicPostDuty> FindDuty(const FMythicEntityId &Stall) const;

private:
    const UMythicVendorComponent *FindSettings(const FMythicEntityId &Stall) const;
    void HandleArrived(const FMythicEntityId &Site);
    void HandleLeaving(const FMythicEntityId &Site);
    void HandleDuty(const FMythicPostDuty &Duty, FMythicEntityId Stall);
    void HirePopulation();
    void Hire(const FMythicEntityId &Stall, FMythicEntityId &Keeper);

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    /** By stall. A stall without a keeper yet has an invalid one. */
    TMap<FMythicEntityId, FMythicEntityId> Keepers;
};
