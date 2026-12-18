#pragma once

#include "GAS/Abilities/MythicGameplayAbility.h"
#include "MythicCastTimingProbe.generated.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
namespace MythicWindowStudy {
struct FNativeCast;
}
#endif

/** Compare the same payments and deadlines in isolation from targeting, movement and presentation. */
UCLASS(NotBlueprintable, Transient, Hidden)
class UMythicCastTimingProbe : public UMythicGameplayAbility {
    GENERATED_BODY()

public:
    UMythicCastTimingProbe() { NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly; }

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
private:
    MythicWindowStudy::FNativeCast *CastRecord = nullptr;

    void Ready();
    void Complete();

public:
    void Configure(MythicWindowStudy::FNativeCast &Record);
    virtual const FGameplayTagContainer *GetCooldownTags() const override;
    virtual void ApplyCooldown(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *Info,
        FGameplayAbilityActivationInfo Activation) const override;
    virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *Info,
        FGameplayAbilityActivationInfo Activation, const FGameplayEventData *Trigger) override;
#endif
};
