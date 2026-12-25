#include "World/Farming/MythicCropDefinition.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicCropDefinition)

TSoftObjectPtr<UStaticMesh> UMythicCropDefinition::FindMesh(int32 Stage, bool bWithered) const {
    if (bWithered && !WitheredMesh.IsNull()) return WitheredMesh;
    for (int32 Index = FMath::Min(Stage, StageMeshes.Num() - 1); Index >= 0; --Index) {
        if (!StageMeshes[Index].IsNull()) return StageMeshes[Index];
    }
    return nullptr;
}

const FRewardsToGive& UMythicCropDefinition::FindRewards(EMythicYieldQuality Quality) const {
    if (Quality == EMythicYieldQuality::Pristine && HarvestRewardsPristine.HasAny()) return HarvestRewardsPristine;
    return Quality >= EMythicYieldQuality::Fine && HarvestRewardsFine.HasAny() ? HarvestRewardsFine : HarvestRewards;
}

#if WITH_EDITOR
EDataValidationResult UMythicCropDefinition::IsDataValid(FDataValidationContext& Context) const {
    auto Result = Super::IsDataValid(Context);
    const auto Require = [&](bool bRight, const FText& Problem) {
        if (bRight) return;
        Context.AddError(Problem);
        Result = EDataValidationResult::Invalid;
    };
    Require(!StageDurations.IsEmpty() && !StageDurations.ContainsByPredicate([](float Seconds) { return Seconds <= 0.f; }),
        NSLOCTEXT("MythicCrop", "Stages", "Give Stage Durations at least one stage, each longer than zero seconds."));
    Require(!FindMesh(0, false).IsNull(), NSLOCTEXT("MythicCrop", "Meshes", "Choose the first of Stage Meshes, or nobody sees that something grows."));
    Require(HarvestRewards.HasAny(), NSLOCTEXT("MythicCrop", "Rewards", "Set Harvest Rewards, or a harvest gives nothing."));
    Require(YieldMin <= YieldMax, NSLOCTEXT("MythicCrop", "Yield", "Yield Min is above Yield Max."));
    Require(!bRegrowable || RegrowToStage < GetMatureStageIndex(),
        NSLOCTEXT("MythicCrop", "Regrow", "Regrow To Stage must come before the ripe stage, or the plant is ripe again at once."));
    return Result;
}
#endif
