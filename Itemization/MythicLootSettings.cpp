#include "Itemization/MythicLootSettings.h"
#include "Algo/Count.h"
#include "Engine/DataTable.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Itemization/Inventory/Fragments/Passive/YieldQualityFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "NiagaraSystem.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Entity/MythicEntityPresentationTags.h"
#include "World/Harvesting/MythicHarvestRewardEscrowTypes.h"
#include "World/Harvesting/MythicHarvestSaveTypes.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#define LOCTEXT_NAMESPACE "MythicLootSettings"

void UMythicLootSettings::GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const {
    if (!RarityRepresentations.IsNull()) OutPaths.Add(RarityRepresentations.ToSoftObjectPath());
    for (const auto &Entry : StartingLoadout) {
        if (!Entry.Definition.IsNull()) OutPaths.Add(Entry.Definition.ToSoftObjectPath());
    }
    if (!ActiveItemizationRuleset.IsNull()) OutPaths.Add(ActiveItemizationRuleset.ToSoftObjectPath());
    if (!CurrencyItemDefinition.IsNull()) OutPaths.Add(CurrencyItemDefinition.ToSoftObjectPath());
    if (!DigSiteRegistry.IsNull()) OutPaths.Add(DigSiteRegistry.ToSoftObjectPath());
    if (!WorldItemPickupAction.IsNull()) OutPaths.Add(WorldItemPickupAction.ToSoftObjectPath());
    if (!WorldItemDismantleAction.IsNull()) OutPaths.Add(WorldItemDismantleAction.ToSoftObjectPath());
    if (!GatherAction.IsNull()) OutPaths.Add(GatherAction.ToSoftObjectPath());
    const auto Add = [&OutPaths](const FSoftObjectPath &Path) {
        if (!Path.IsNull()) OutPaths.Add(Path);
    };
    Add(WorldItems.Identity.ToSoftObjectPath());
    Add(DeathStake.Stone.ToSoftObjectPath());
    Add(DeathStake.RecoverAction.ToSoftObjectPath());
    Add(DeathStake.ReadAction.ToSoftObjectPath());
    // The server names these in the message to the player who hears them.
    Add(WorldItems.PickupSound.ToSoftObjectPath());
    for (const auto &Sound : WorldItems.DismantleSounds) Add(Sound.ToSoftObjectPath());
    if (!IsRunningDedicatedServer()) {
        Add(WorldItems.Glow.ToSoftObjectPath());
        Add(WorldItems.LandingSound.ToSoftObjectPath());
        Add(WorldItems.SoundAttenuation.ToSoftObjectPath());
        for (const auto &Pair : WorldItems.Rarities) Add(Pair.Value.LandingSound.ToSoftObjectPath());
        if (!PromptWidgetClass.IsNull()) OutPaths.Add(PromptWidgetClass.ToSoftObjectPath());
        if (!BlockedPlacementMaterial.IsNull()) OutPaths.Add(BlockedPlacementMaterial.ToSoftObjectPath());
        if (!WorldItemFocusOverlayMaterial.IsNull()) OutPaths.Add(WorldItemFocusOverlayMaterial.ToSoftObjectPath());
    }
}

UItemDefinition *UMythicLootSettings::GetCurrencyItemDefinition() const {
    return CurrencyItemDefinition.Get();
}

bool UMythicLootSettings::HasValidHarvestWorkRange() const {
    return FMath::IsFinite(MinimumWorkMultiplier) && MinimumWorkMultiplier > 0.f
        && FMath::IsFinite(MaximumWorkMultiplier) && MaximumWorkMultiplier >= MinimumWorkMultiplier;
}

bool UMythicLootSettings::TryClampHarvestWorkMultiplier(
    const double RawMultiplier, double &OutMultiplier) const {
    OutMultiplier = 0.0;
    if (!FMath::IsFinite(RawMultiplier) || !HasValidHarvestWorkRange()) return false;
    OutMultiplier = FMath::Clamp(RawMultiplier, double(MinimumWorkMultiplier), double(MaximumWorkMultiplier));
    return true;
}

bool UMythicLootSettings::CanSkin(const FMythicNpcHarvestYield &Yield) {
    const auto* Item = Yield.Item.Get();
    return Item && Item->ItemType.IsValid() && Item->StackSizeMax > 0
        && Yield.Quantity > 0 && Yield.LevelsPerUnit >= 0 && Yield.UnitsPerTier >= 0
        && Algo::CountIf(Item->Fragments, [](const UItemFragment *Fragment) { return Cast<UYieldQualityFragment>(Fragment) != nullptr; }) == 1;
}

bool UMythicLootSettings::ValidateHarvest(TArray<FText> &OutErrors) const {
    const int32 InitialErrorCount = OutErrors.Num();
    if (HarvestCollisionProfile.IsNone()) {
        OutErrors.Add(LOCTEXT("MissingHarvestCollisionProfile", "Choose a collision profile for harvest providers."));
    }
#if WITH_EDITORONLY_DATA
    TSet<FName> GraphNames;
    for (const FSoftObjectPath &Path : PersistedHarvestGraphs) {
        const FName Name = Path.GetAssetFName();
        if (!Path.IsAsset() || Name.IsNone() || GraphNames.Contains(Name)) {
            OutErrors.Add(LOCTEXT("InvalidHarvestGraph", "Choose harvest graph assets with distinct names for the PCG builder."));
            break;
        }
        GraphNames.Add(Name);
    }
    if (PersistedHarvestGraphs.IsEmpty()) {
        OutErrors.Add(LOCTEXT("MissingHarvestGraphs", "Choose at least one PCG graph to build harvest providers."));
    }
#endif
    auto RequireFinitePositive = [&OutErrors](const float Value, const FText &Message) {
        if (!FMath::IsFinite(Value) || Value <= 0.0f) {
            OutErrors.Add(Message);
        }
    };
    auto RequireFiniteNonNegative = [&OutErrors](const float Value, const FText &Message) {
        if (!FMath::IsFinite(Value) || Value < 0.0f) {
            OutErrors.Add(Message);
        }
    };

    RequireFinitePositive(AuthoritativeRangeCentimeters, LOCTEXT("InvalidRange", "Authoritative Range must be finite and positive."));
    if (LineOfSightTraceChannel.GetValue() < ECC_WorldStatic || LineOfSightTraceChannel.GetValue() >= ECC_MAX) {
        OutErrors.Add(LOCTEXT("InvalidTraceChannel", "Line Of Sight Trace Channel must be a valid collision channel."));
    }
    RequireFiniteNonNegative(CadenceToleranceSeconds, LOCTEXT("InvalidCadenceTolerance", "Cadence Tolerance must be finite and non-negative."));
    RequireFinitePositive(SoftClaimDurationSeconds, LOCTEXT("InvalidClaimDuration", "Soft Claim Duration must be finite and positive."));
    if (!FMath::IsFinite(MinimumContributionFraction) || MinimumContributionFraction < 0.0f || MinimumContributionFraction > 1.0f) {
        OutErrors.Add(LOCTEXT("InvalidContributionThreshold", "Minimum Contribution Fraction must be finite and inside [0,1]."));
    }
    RequireFinitePositive(MinimumWorkMultiplier, LOCTEXT("InvalidMinimumWorkMultiplier", "Minimum Work Multiplier must be finite and positive."));
    if (!FMath::IsFinite(MaximumWorkMultiplier) || MaximumWorkMultiplier < MinimumWorkMultiplier || MaximumWorkMultiplier <= 0.0f) {
        OutErrors.Add(LOCTEXT("InvalidMaximumWorkMultiplier", "Maximum Work Multiplier must be finite, positive, and at least the minimum."));
    }
    RequireFinitePositive(FocusScanIntervalSeconds, LOCTEXT("InvalidFocusScanInterval", "Focus Scan Interval must be finite and positive."));
    RequireFiniteNonNegative(FocusRadiusCentimeters, LOCTEXT("InvalidFocusRadius", "Focus Radius must be finite and non-negative."));
    if (!FMath::IsFinite(FocusRangeCentimeters) || FocusRangeCentimeters <= 0.0f || FocusRangeCentimeters > AuthoritativeRangeCentimeters) {
        OutErrors.Add(LOCTEXT("InvalidFocusRange", "Focus Range must be finite, positive, and no greater than Authoritative Range."));
    }
    if (!FMath::IsFinite(FocusMaxViewAngleDegrees) || FocusMaxViewAngleDegrees <= 0.0f || FocusMaxViewAngleDegrees >= 180.0f) {
        OutErrors.Add(LOCTEXT("InvalidFocusViewAngle", "Focus Max View Angle must be finite and inside (0, 180) degrees."));
    }
    RequireFiniteNonNegative(FocusAngleWeight, LOCTEXT("InvalidFocusAngleWeight", "Focus Angle Weight must be finite and non-negative."));
    RequireFiniteNonNegative(FocusDistanceWeight, LOCTEXT("InvalidFocusDistanceWeight", "Focus Distance Weight must be finite and non-negative."));
    if (FMath::IsFinite(FocusAngleWeight) && FMath::IsFinite(FocusDistanceWeight)
        && FocusAngleWeight <= 0.0f && FocusDistanceWeight <= 0.0f) {
        OutErrors.Add(LOCTEXT("NoFocusRanking", "Focus Angle Weight and Focus Distance Weight cannot both be zero, or every candidate ties."));
    }
    RequireFiniteNonNegative(FocusStickinessBonus, LOCTEXT("InvalidFocusStickiness", "Focus Stickiness Bonus must be finite and non-negative."));
    RequireFiniteNonNegative(FocusLineOfSightSlackCentimeters,
                             LOCTEXT("InvalidFocusSightSlack", "Focus Line Of Sight Slack must be finite and non-negative."));
    RequireFiniteNonNegative(PromptAnchorLiftCentimeters,
                             LOCTEXT("InvalidPromptLift", "Prompt Anchor Lift must be finite and non-negative."));
    if (!FMath::IsFinite(PromptDrawSize.X) || !FMath::IsFinite(PromptDrawSize.Y)
        || PromptDrawSize.X <= 0.0 || PromptDrawSize.Y <= 0.0) {
        OutErrors.Add(LOCTEXT("InvalidPromptDrawSize", "Prompt Draw Size must be finite and positive on both axes, or the prompt draws nothing."));
    }
    RequireFinitePositive(ReplicationGridSizeCentimeters, LOCTEXT("InvalidReplicationGrid", "Replication Grid Size must be finite and positive."));
    if (IsInGameThread() && FMath::IsFinite(ReplicationGridSizeCentimeters) && ReplicationGridSizeCentimeters > 0.0f) {
        if (const UMythicWorldSimulationSettings *WorldSim = GetDefault<UMythicWorldSimulationSettings>()) {
            if (const UMythicTerritoryGridSettings *GridSettings = WorldSim->TerritorySettings.LoadSynchronous()) {
                if (!FMythicGridHierarchy::IsWholeMultiple(ReplicationGridSizeCentimeters, GridSettings->CellWorldSize)) {
                    OutErrors.Add(LOCTEXT(
                        "ReplicationGridNotMultipleOfTerritory",
                        "Replication Grid Size must be a whole multiple of the Living World territory cell size."));
                }
            }
        }
    }
    RequireFinitePositive(ReplicationCullDistanceCentimeters, LOCTEXT("InvalidReplicationCull", "Replication Cull Distance must be finite and positive."));
    RequireFiniteNonNegative(ReplicationRelevancyMarginCentimeters,
                             LOCTEXT("InvalidReplicationMargin", "Replication Relevancy Margin must be finite and non-negative."));
    if (FMath::IsFinite(ReplicationGridSizeCentimeters)
        && FMath::IsFinite(ReplicationCullDistanceCentimeters)
        && FMath::IsFinite(ReplicationRelevancyMarginCentimeters)) {
        const double MinimumCull =
            static_cast<double>(ReplicationGridSizeCentimeters)
                * UE_DOUBLE_INV_SQRT_2
            + static_cast<double>(ReplicationRelevancyMarginCentimeters);
        if (static_cast<double>(ReplicationCullDistanceCentimeters)
            < MinimumCull) {
            OutErrors.Add(LOCTEXT(
                "ReplicationCullDoesNotCoverCell",
                "Replication Cull Distance must cover the grid half-diagonal plus the configured relevancy margin."));
        }
    }
    if (RestoreMaximumTouchedNodes < 1
        || RestoreMaximumTouchedNodes
            > FMythicHarvestWorldSaveV1::AbsoluteMaximumNodes
        || RestoreMaximumContributorsPerNode < 1
        || RestoreMaximumContributorsPerNode
            > FMythicHarvestWorldSaveV1::
                AbsoluteMaximumContributorsPerNode
        || RestoreMaximumTotalContributors < 1
        || RestoreMaximumTotalContributors
            > FMythicHarvestWorldSaveV1::
                AbsoluteMaximumTotalContributors
        || RestoreMaximumReplicationCells < 1
        || RestoreMaximumReplicationCells
            > FMythicHarvestWorldSaveV1::
                AbsoluteMaximumReplicationCells
        || RestoreMaximumCellCoordinateMagnitude < 1
        || RestoreMaximumCellCoordinateMagnitude
            > FMythicHarvestWorldSaveV1::
                AbsoluteMaximumCellCoordinateMagnitude) {
        OutErrors.Add(LOCTEXT(
            "InvalidHarvestRestoreCapacity",
            "Harvest restore limits must be positive and no greater than their native serialization safety ceilings."));
    }
    RequireFiniteNonNegative(FeedbackRateLimitSeconds, LOCTEXT("InvalidFeedbackRate", "Feedback Rate Limit must be finite and non-negative."));
    RequireFinitePositive(RewardOutboxRetryIntervalSeconds,
                          LOCTEXT("InvalidRewardRetryInterval", "Reward Outbox Retry Interval must be finite and positive."));
    if (RewardOutboxGrantBudget < 1 || RewardOutboxGrantBudget > 256) {
        OutErrors.Add(LOCTEXT("InvalidRewardRetryBudget", "Reward Outbox Grant Budget must be inside [1,256]."));
    }
    if (RewardItemEscrowMaximumRows < 1
        || RewardItemEscrowMaximumRows
            > FMythicHarvestItemEscrowSaveV1::AbsoluteMaximumRows) {
        OutErrors.Add(LOCTEXT(
            "InvalidRewardItemEscrowMaximumRows",
            "Reward Item Escrow Maximum Rows must be inside [1,4096]."));
    }
    if (RewardReceiptCompactionThreshold < 1
        || RewardReceiptCompactionThreshold > 65536) {
        OutErrors.Add(LOCTEXT(
            "InvalidRewardReceiptCompactionThreshold",
            "Reward Receipt Compaction Threshold must be inside [1,65536]."));
    }
    if (RewardReceiptMaximumRows < RewardReceiptCompactionThreshold
        || RewardReceiptMaximumRows > 65536) {
        OutErrors.Add(LOCTEXT(
            "InvalidRewardReceiptMaximumRows",
            "Reward Receipt Maximum Rows must be inside [threshold,65536]."));
    }
    if (!FMath::IsFinite(RewardReceiptSaveDebounceSeconds)
        || RewardReceiptSaveDebounceSeconds < 0.0f
        || RewardReceiptSaveDebounceSeconds > 2.0f) {
        OutErrors.Add(LOCTEXT(
            "InvalidRewardReceiptSaveDebounce",
            "Reward Receipt Save Debounce must be finite and inside [0,2] seconds."));
    }
    RequireFiniteNonNegative(RespawnVisibilityRadiusCentimeters,
                             LOCTEXT("InvalidVisibilityRadius", "Respawn Visibility Radius must be finite and non-negative."));
    RequireFinitePositive(RespawnVisibilityRecheckSeconds, LOCTEXT("InvalidVisibilityRecheck", "Respawn Visibility Recheck must be finite and positive."));
    if (RespawnEntriesPerFrame < 1 || RespawnEntriesPerFrame > 256) {
        OutErrors.Add(LOCTEXT("InvalidRespawnBudget", "Respawn Entries Per Frame must be inside [1,256]."));
    }

    return OutErrors.Num() == InitialErrorCount;
}

bool UMythicLootSettings::ValidateWorldItems(TArray<FText> &OutErrors) const {
    const int32 InitialErrorCount = OutErrors.Num();
    const auto *Identity = WorldItems.Identity.LoadSynchronous();
    if (!Identity || Identity->PublicKindTag != MythicEntityPresentationTags::EntityKindWorldObject) {
        OutErrors.Add(LOCTEXT("BadItemIdentity", "World Items needs an Identity of the World Object kind, or nothing can be dropped."));
    }
    if (WorldItems.ThrowSeconds <= 0.f || WorldItems.WalkOverReach <= 0.f || WorldItems.PromptHeight <= 0.f || PrivateDropSeconds <= 0) {
        OutErrors.Add(LOCTEXT("BadItemRanges", "World Items needs Throw Seconds, Walk Over Reach, Prompt Height and Private Drop Seconds above zero."));
    }
    if (GetDefault<UMythicClockSettings>()->CadenceInterval(WorldItems.WalkOverCadence) <= 0.) {
        OutErrors.Add(FText::Format(LOCTEXT("BadItemCadence", "World Items uses the cadence {0}, which is not in the Clock settings."),
            FText::FromName(WorldItems.WalkOverCadence)));
    }
    if (!GatherAction.LoadSynchronous()) {
        OutErrors.Add(LOCTEXT("MissingGather", "Choose a Gather Action, or NPCs cannot fell trees and mine rocks."));
    }
    if (!WorldItemPickupAction.LoadSynchronous()) {
        OutErrors.Add(LOCTEXT("MissingPickup", "Choose a World Item Pickup Action, or players cannot pick up items that wait for the key."));
    }
    return OutErrors.Num() == InitialErrorCount;
}

#if WITH_EDITOR
EDataValidationResult UMythicLootSettings::IsDataValid(FDataValidationContext &Context) const {
    const EDataValidationResult ParentResult = Super::IsDataValid(Context);
    TArray<FText> Errors;
    ValidateHarvest(Errors);
    for (const auto &Entry : StartingLoadout) {
        const auto *Item = Entry.Definition.LoadSynchronous();
        if (!Item || Entry.Quantity <= 0 || Entry.Quantity > Item->StackSizeMax) {
            Errors.Add(LOCTEXT("BadLoadout", "Every starting item must resolve and fit in one stack."));
        }
    }
    ValidateWorldItems(Errors);
    const auto *Stone = DeathStake.Stone.LoadSynchronous();
    if (!Stone || !Stone->StationaryMesh || !DeathStake.RecoverAction.LoadSynchronous() || !DeathStake.ReadAction.LoadSynchronous()
        || DeathStake.Epitaph.IsEmpty()) {
        Errors.Add(LOCTEXT("BadGravestone", "Death Stake needs a Stone with a Stationary Mesh, a Recover Action, a Read Action and an Epitaph."));
    }
    for (const FText &Error : Errors) {
        Context.AddError(Error);
    }
    return ParentResult == EDataValidationResult::Invalid || !Errors.IsEmpty() ? EDataValidationResult::Invalid : EDataValidationResult::Valid;
}
#endif

#undef LOCTEXT_NAMESPACE
