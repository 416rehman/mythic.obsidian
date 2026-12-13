#include "GAS/Effects/MythicBuildupExpiry.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "World/Clock/MythicClockSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicBuildupExpiry)

UMythicGE_BuildupExpiry::UMythicGE_BuildupExpiry() {
    DurationPolicy = EGameplayEffectDurationType::Instant;
    Executions.AddDefaulted_GetRef().CalculationClass = UMythicBuildupExpiry::StaticClass();
}

void UMythicBuildupExpiry::Execute_Implementation(const FGameplayEffectCustomExecutionParameters &Parameters,
                                                 FGameplayEffectCustomExecutionOutput &Output) const {
    const auto *ASC = Parameters.GetTargetAbilitySystemComponent();
    const auto *Defense = ASC ? ASC->GetSet<UMythicAttributeSet_Defense>() : nullptr;
    if (!Defense || !ASC->IsOwnerActorAuthoritative()) return;
    const double Now = UMythicClockSubsystem::Now(*ASC->GetWorld());
    const auto Attributes = Defense->GetBuildupAttributes();
    for (int32 Index = 0; Index < Attributes.Num(); ++Index) {
        const double End = Defense->BuildupEndsAt[Index];
        if (End > 0. && End <= Now) {
            Output.AddOutputModifier(FGameplayModifierEvaluatedData(Attributes[Index], EGameplayModOp::Override, 0.f));
        }
    }
}
