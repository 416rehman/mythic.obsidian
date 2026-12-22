#pragma once

#include "MassAbilityRuntime.h"

class UAnimMontage;
class UAttackFragment;
class UMythicAnimNotify_SphereOverlap;
class UMythicItemizationDataRegistrySubsystem;

namespace MythicMassCombat {
class FAttackActions {
    using FKey = TTuple<TWeakObjectPtr<const UAttackFragment>, TWeakObjectPtr<const UAnimMontage>>;
    using FSamples = TArray<TWeakObjectPtr<const UMythicAnimNotify_SphereOverlap>>;
    FMassAbilityProgram Program;
    FGameplayTag PlayRate;
    TMap<FKey, TArray<int32>> Variants;
    TArray<FSamples> Samples;

public:
    UE::MassAbilities::FActionRuntime Runtime{Program};

    bool Prepare(const UMythicItemizationDataRegistrySubsystem &Registry, FText &Error);
    int32 BindWeapon(const UAttackFragment &Definition, const UAnimMontage &Montage, int32 Variant);
    bool Start(UE::MassAbilities::FParticipant Source, UE::MassAbilities::FParticipant Target, int32 Action,
        uint64 Sequence, float Rate, UE::MassAbilities::FActionHandle &Handle);
    const UMythicAnimNotify_SphereOverlap *Sample(int32 Action, int32 Index) const;
};
}
