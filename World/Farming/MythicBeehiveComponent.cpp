#include "World/Farming/MythicBeehiveComponent.h"

#include "World/Farming/MythicFarms.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicBeehiveComponent)

UObject* UMythicBeehiveComponent::FindProvider(const UMythicLivingWorldSubsystem& Living) const {
    return Living.GetFarms();
}

#if WITH_EDITOR
void UMythicBeehiveComponent::FindProblems(TArray<FText>& Problems) const {
    Super::FindProblems(Problems);
    if (!Varieties.ContainsByPredicate([](const FMythicHoneyVarietyRow& Row) { return Row.MinDistinctCropTypes <= 0 && Row.Rewards.HasAny(); })) {
        Problems.Add(NSLOCTEXT("MythicBeehive", "Varieties",
            "Add a row to Varieties that needs zero crops and has a reward. Collecting gives nothing without one."));
    }
}
#endif
