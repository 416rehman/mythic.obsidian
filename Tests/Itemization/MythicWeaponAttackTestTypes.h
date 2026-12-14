#pragma once

#include "CoreMinimal.h"
#include "Destructible.h"
#include "GAS/Abilities/MythicWeaponAttackAbility.h"
#include "GameFramework/Actor.h"
#include "MythicWeaponAttackTestTypes.generated.h"

/** Hidden weapon-attack subclass using native default target filtering for reflection-cache verification. */
UCLASS(NotBlueprintable, Hidden)
class MYTHIC_API UMythicWeaponAttackDefaultFilterTestFixture final : public UMythicWeaponAttackAbility {
    GENERATED_BODY()
};

/** Hidden weapon-attack subclass overriding FilterWeaponAttackTargets for reflection-cache verification. */
UCLASS(NotBlueprintable, Hidden)
class MYTHIC_API UMythicWeaponAttackCustomFilterTestFixture final : public UMythicWeaponAttackAbility {
    GENERATED_BODY()

protected:
    virtual TArray<FHitResult> FilterWeaponAttackTargets_Implementation(
        const TArray<FHitResult> &CanonicalHits) const override {
        return CanonicalHits;
    }
};

/** Hidden actor-backed destructible used to verify canonical attack target identity. */
UCLASS(NotBlueprintable, Hidden)
class MYTHIC_API AMythicWeaponAttackActorDestructibleTestFixture final
    : public AActor,
      public IDestructible {
    GENERATED_BODY()

public:
    virtual FRewardsToGive GetOnKillRewards(AActor * = nullptr) override {
        return {};
    }
};
