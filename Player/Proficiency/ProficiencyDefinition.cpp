#include "ProficiencyDefinition.h"
#include "Mythic.h"
#include "ProficiencyComponent.h"
#include "Rewards/AttributeReward.h"
#include "Itemization/Affixes/MythicAffixTypes.h"
#include "Stats/MythicStatDefinition.h"
#include "System/MythicAssetManager.h"
#include "Misc/DataValidation.h"
#include "Stats/MythicStatRules.h"

const UProficiencyDefinition *UProficiencyDefinition::FindByProgressAttribute(const FMythicStat &Attribute) {
    const auto Tracks = UMythicAssetManager::Get().GetProficiencyTracks();
    const auto *Track = Tracks.FindByPredicate([&Attribute](const auto &Row) { return Row.Xp == Attribute; });
    return Track ? Track->Definition.Get() : nullptr;
}

FAttributeGoal::FAttributeGoal() {}

FAttributeGoal::FAttributeGoal(FMythicStatDefinitionHandle InStatDefinition,
                               const float InGoal,
                               const EMassAbilityOperation InModifier)
    : TargetStat(MoveTemp(InStatDefinition)), Goal(InGoal), Modifier(InModifier) {}

UProficiencyDefinition::UProficiencyDefinition() {}

FPrimaryAssetId UProficiencyDefinition::GetPrimaryAssetId() const {
    return FPrimaryAssetId(UMythicAssetManager::ProficiencyDefinitionType,
                           GetFName());
}

const UMythicStatDefinition *UProficiencyDefinition::GetProgressStatDefinition() const {
    // A definition loaded without its Runtime bundle, as registry lookups and tools load it, has no stat in memory yet.
    return ProgressStat.Asset.LoadSynchronous();
}

FMythicStat UProficiencyDefinition::GetProgressAttribute() const {
    const UMythicStatDefinition *Definition = GetProgressStatDefinition();
    return Definition ? FMythicStat(Definition->StatTag) : FMythicStat();
}

FMythicStat UProficiencyDefinition::GetProgressCapacityAttribute() const {
    const UMythicStatDefinition *Definition = GetProgressStatDefinition();
    const UMythicStatDefinition *Capacity = Definition
        ? Definition->PairedStat.GetAsset() : nullptr;
    return Capacity ? FMythicStat(Capacity->StatTag) : FMythicStat();
}

int32 UProficiencyDefinition::GetMilestoneLevel(int32 KeyMilestone) const {
    const int32 Later = KeyMilestones.Num() - 1 - KeyMilestone;
    return MaxLevel - Later * (MaxLevel / KeyMilestones.Num());
}

float UProficiencyDefinition::CalcXPCostForLevelUp(int32 Level, const UProficiencyDefinition *Def) {
    if (!Def) {
        UE_LOG(Myth, Error, TEXT("ProficiencyDefinition::CalcXPCostForLevelUp: Def is null."));
        return 0.0f;
    }
    if (Level < 1) {
        return 0.0f;
    }
    return STARTING_XP * FMath::Pow(Def->GrowthRate, Level - 1);
}

float UProficiencyDefinition::CalcCumulativeXPForLevel(int32 Level, const UProficiencyDefinition *Def) {
    if (!Def) {
        UE_LOG(Myth, Error, TEXT("ProficiencyDefinition::CalcCumulativeXPForLevel: Def is null."));
        return 0.0f;
    }
    if (Level <= 1) {
        return 0.0f;
    }
    if (FMath::IsNearlyEqual(Def->GrowthRate, 1.0f)) {
        return STARTING_XP * (Level - 1);
    }
    return STARTING_XP * ((FMath::Pow(Def->GrowthRate, Level - 1) - 1.0f) / (Def->GrowthRate - 1.0f));
}

int32 UProficiencyDefinition::CalcLevelAtXP(float XP, const UProficiencyDefinition *Def) {
    if (!Def) {
        UE_LOG(Myth, Error, TEXT("ProficiencyDefinition::CalcLevelAtXP: Def is null."));
        return 1;
    }
    if (XP < 0.0f) {
        return 1;
    }
    const int32 MaxLvl = FMath::Max(1, Def->MaxLevel);
    int32 Level = 1;
    while (Level < MaxLvl && CalcCumulativeXPForLevel(Level + 1, Def) <= XP) {
        ++Level;
    }
    return Level;
}

float UProficiencyDefinition::CalcXPRemainingForLevel(float CurrentXP, int32 TargetLevel, const UProficiencyDefinition *Def) {
    if (TargetLevel <= CalcLevelAtXP(CurrentXP, Def)) {
        return 0.0f;
    }
    float RequiredXP = CalcCumulativeXPForLevel(TargetLevel, Def);
    return FMath::Max(RequiredXP - CurrentXP, 0.0f);
}
#if WITH_EDITOR
EDataValidationResult UProficiencyDefinition::IsDataValid(FDataValidationContext &Context) const {
    EDataValidationResult Result = Super::IsDataValid(Context);
    auto Error = [&Context, &Result](const FText &Message) {
        Context.AddError(Message);
        Result = EDataValidationResult::Invalid;
    };

    if (Name.IsEmptyOrWhitespace()) {
        Error(NSLOCTEXT("MythicProficiencyDefinition", "MissingName",
                        "A localized proficiency Name is required."));
    }
    if (!TrackTag.IsValid()) {
        Error(NSLOCTEXT("MythicProficiencyDefinition", "MissingTrackTag",
                        "A gameplay-semantic Track Tag is required."));
    }
    const UMythicStatDefinition *ProgressDefinition = ProgressStat.Asset.LoadSynchronous();
    const UMythicStatDefinition *CapacityDefinition = ProgressDefinition
        ? ProgressDefinition->PairedStat.Asset.LoadSynchronous() : nullptr;
    const bool bHasValidProgressPair =
        ProgressDefinition && ProgressStat.IsValid() && ProgressDefinition->StatTag.IsValid()
        && ProgressDefinition->PairRole == EMythicStatPairRole::Current
        && CapacityDefinition && CapacityDefinition->StatTag.IsValid()
        && CapacityDefinition->PairRole == EMythicStatPairRole::Capacity
        && CapacityDefinition->PairedStat.GetAsset() == ProgressDefinition;
    if (!bHasValidProgressPair) {
        Error(NSLOCTEXT("MythicProficiencyDefinition", "InvalidProgressStat",
                        "Progress Stat must name a stat definition that is the Current side of a pair, and that pair must name it back."));
    }
    else if (ProgressDefinition->SheetVisibility != EMythicStatSheetVisibility::Hidden
             || CapacityDefinition->SheetVisibility != EMythicStatSheetVisibility::Hidden) {
        Error(NSLOCTEXT(
            "MythicProficiencyDefinition", "ProgressStatVisibleOnCharacterSheet",
            "Proficiency current and capacity Stat Definitions must both be Hidden from the character stat sheet; proficiency progression belongs on its dedicated progression UI."));
    }
    if (MaxLevel < 1) {
        Error(NSLOCTEXT("MythicProficiencyDefinition", "InvalidMaxLevel",
                        "Max Level must be at least one."));
    }
    if (!FMath::IsFinite(GrowthRate) || GrowthRate <= 0.0f) {
        Error(NSLOCTEXT("MythicProficiencyDefinition", "InvalidGrowthRate",
                        "Growth Rate must be finite and greater than zero."));
    }
    if (!FMath::IsFinite(BaseXPPerAction) || BaseXPPerAction <= 0.0f) {
        Error(NSLOCTEXT("MythicProficiencyDefinition", "InvalidBaseXP",
                        "Base XP Per Action must be finite and greater than zero."));
    }
    if (!FMath::IsFinite(OverallWeight) || OverallWeight < 0.0f) {
        Error(NSLOCTEXT("MythicProficiencyDefinition", "InvalidOverallWeight",
                        "Overall Weight must be zero or higher."));
    }
    if (AttributeGoals.IsEmpty()) {
        Error(NSLOCTEXT("MythicProficiencyDefinition", "MissingAttributeGoals",
                        "At least one typed Attribute Goal is required."));
    }
    if (KeyMilestones.IsEmpty()) {
        Error(NSLOCTEXT("MythicProficiencyDefinition", "MissingMilestones",
                        "At least one Key Milestone is required."));
    }
    else if (KeyMilestones.Num() > MaxLevel) {
        Error(NSLOCTEXT("MythicProficiencyDefinition", "TooManyMilestones",
                        "Key Milestone count cannot exceed Max Level."));
    }
    if (!AttributeGoals.IsEmpty()
        && (AttributeGoals.Num() > MaxLevel || MaxLevel % AttributeGoals.Num() != 0)) {
        Error(NSLOCTEXT("MythicProficiencyDefinition", "UnevenAttributeGoalDistribution",
                        "Max Level must divide evenly by Attribute Goal count so each authored goal is granted exactly."));
    }

    TSet<FSoftObjectPath> SeenStatDefinitions;
    for (int32 GoalIndex = 0; GoalIndex < AttributeGoals.Num(); ++GoalIndex) {
        const FAttributeGoal &Goal = AttributeGoals[GoalIndex];
        const FSoftObjectPath StatPath = Goal.TargetStat.Asset.ToSoftObjectPath();
        const UMythicStatDefinition *Definition = Goal.TargetStat.Asset.LoadSynchronous();
        if (!Definition || !Goal.TargetStat.IsValid() || !Definition->StatTag.IsValid()) {
            Error(FText::Format(
                NSLOCTEXT("MythicProficiencyDefinition", "InvalidGoalTarget",
                          "Attribute Goal {0} must name a stat definition with a Stat Tag."),
                FText::AsNumber(GoalIndex)));
        }
        else if (SeenStatDefinitions.Contains(StatPath)) {
            Error(FText::Format(
                NSLOCTEXT("MythicProficiencyDefinition", "DuplicateGoalTarget",
                          "Attribute Goal {0} duplicates another goal's Stat Definition."),
                FText::AsNumber(GoalIndex)));
        }
        else {
            SeenStatDefinitions.Add(StatPath);
        }

        const EMassAbilityOperation Operation = Goal.Modifier;
        if (!MythicAffix::IsSupportedModifierOp(Operation)) {
            Error(FText::Format(
                NSLOCTEXT("MythicProficiencyDefinition", "InvalidGoalModifier",
                          "Attribute Goal {0} uses an operation unsupported by the permanent-stat ledger."),
                FText::AsNumber(GoalIndex)));
        }
        if (!FMath::IsFinite(Goal.Goal)) {
            Error(FText::Format(
                NSLOCTEXT("MythicProficiencyDefinition", "NonFiniteGoal",
                          "Attribute Goal {0} must be finite."),
                FText::AsNumber(GoalIndex)));
        }
        else if (MythicAffix::ModifierRequiresNonZeroMagnitude(Operation)
                 && FMath::IsNearlyZero(Goal.Goal)) {
            Error(FText::Format(
                NSLOCTEXT("MythicProficiencyDefinition", "ZeroMultiplicativeGoal",
                          "Attribute Goal {0} requires a non-zero value for its multiplicative or divisive operation."),
                FText::AsNumber(GoalIndex)));
        }
        else if (Definition && Operation == EMassAbilityOperation::AddBase
                 && Goal.Goal > FMythicStatRules::GetHighest(Definition->StatTag)) {
            Error(FText::Format(
                NSLOCTEXT("MythicProficiencyDefinition", "GoalTooHigh",
                          "Attribute Goal {0} adds {1} to {2}, which goes no higher than {3}. Enter a fraction, such as 0.5 for 50%."),
                FText::AsNumber(GoalIndex), FText::AsNumber(Goal.Goal), Definition->DisplayName,
                FText::AsNumber(FMythicStatRules::GetHighest(Definition->StatTag))));
        }
    }

    return Result;
}

FString UProficiencyDefinition::GetProgressionBreakdown() const {
    if (GrowthRate > 1.4f) {
        UE_LOG(Myth, Warning, TEXT("High growth rate of %.2f may result in very high XP requirements for later levels."), GrowthRate);
    }

    FString Breakdown;
    Breakdown += FString::Printf(TEXT("Proficiency Track: %s\n"), *Name.ToString());
    Breakdown += FString::Printf(TEXT("Max Level: %d, Growth Rate: %.2f, Base XP Per Action: %.2f\n\n"),
                                 MaxLevel, GrowthRate, BaseXPPerAction);
    Breakdown += TEXT("Level | XP Required | Cumulative XP | Actions Needed* | Total Actions Needed | Milestone\n");
    Breakdown += TEXT("-------------------------------------------------------------\n");

    FProficiency Proficiency;
    Proficiency.Definition = const_cast<UProficiencyDefinition *>(this);
    Proficiency.Instantiate();

    if (Proficiency.Track.Num() < MaxLevel) {
        return Breakdown + FString::Printf(
                   TEXT("\n[no track] This definition cannot generate a progression track yet.\n")
                   TEXT("  AttributeGoals : %d  (must be >= 1)\n")
                   TEXT("  KeyMilestones  : %d  (must be >= 1)\n")
                   TEXT("  MaxLevel       : %d  (must be >= 1)\n")
                   TEXT("Fill all three, then re-edit any property to see the breakdown.\n"),
                   AttributeGoals.Num(), KeyMilestones.Num(), MaxLevel);
    }

    auto TotalActions = 0;
    for (int32 Level = 1; Level <= MaxLevel; ++Level) {
        float XPCost;
        float CumulativeXP;
        if (Level < MaxLevel) {
            XPCost = CalcXPCostForLevelUp(Level, this);
            CumulativeXP = CalcCumulativeXPForLevel(Level + 1, this);
        }
        else {
            XPCost = 0.0f;
            CumulativeXP = CalcCumulativeXPForLevel(Level, this);
        }
        int32 ActionsNeeded = (BaseXPPerAction > 0) ? FMath::CeilToInt(XPCost / BaseXPPerAction) : 0;
        TotalActions += ActionsNeeded;

        auto Milestone = Proficiency.Track[Level - 1];
        FString MilestoneText = Milestone.Name.ToString();

        if (!MilestoneText.IsEmpty()) {
            MilestoneText += TEXT("⭐");
        }
        bool bWroteAnyReward = false;
        for (int32 RewardIdx = 0; RewardIdx < Milestone.Rewards.Num(); ++RewardIdx) {
            const URewardBase *RewardDef = Milestone.Rewards[RewardIdx];
            if (!RewardDef) {
                continue;
            }

            if (bWroteAnyReward) {
                MilestoneText += TEXT(", ");
            }

            const UAttributeReward *AttributeRwdDef = Cast<UAttributeReward>(RewardDef);
            if (AttributeRwdDef) {
                const UMythicStatDefinition *Stat = AttributeRwdDef->TargetStat.GetAsset();
                MilestoneText += FString::Printf(TEXT(" (%s %s%.0f)"),
                                                 Stat ? *Stat->DeveloperName.ToString() : TEXT("Invalid Stat"),
                                                 AttributeRwdDef->Modifier == EMassAbilityOperation::AddBase ? TEXT("+") : TEXT("*"),
                                                 AttributeRwdDef->Magnitude);
            }
            else {
                MilestoneText += RewardDef->GetName();
            }
            bWroteAnyReward = true;
        }

        Breakdown += FString::Printf(TEXT("%3d   | %10.0f | %12.0f | %14d | %18d | %s\n"),
                                     Level, XPCost, CumulativeXP, ActionsNeeded, TotalActions, *MilestoneText);
    }

    Breakdown += TEXT("\n* Actions needed assumes base XP per action with no multipliers\n");
    return Breakdown;
}

FString UProficiencyDefinition::GetTimeToMaxLevelEstimate(float ActionsPerMinute) const {
    if (ActionsPerMinute <= 0.0f) {
        return TEXT("Invalid actions per minute.");
    }

    float TotalXPNeeded = CalcCumulativeXPForLevel(MaxLevel, this);
    float TotalActionsNeeded = (BaseXPPerAction > 0) ? TotalXPNeeded / BaseXPPerAction : 0.0f;
    float MinutesNeeded = TotalActionsNeeded / ActionsPerMinute;
    float HoursNeeded = MinutesNeeded / 60.0f;
    float DaysNeeded = HoursNeeded / 24.0f;

    return FString::Printf(TEXT("Estimated Time to Max Level:\nMinutes: %.2f\nHours: %.2f\nDays: %.2f"),
                           MinutesNeeded, HoursNeeded, DaysNeeded);
}

void UProficiencyDefinition::PostEditChangeProperty(FPropertyChangedEvent &PropertyChangedEvent) {
    Super::PostEditChangeProperty(PropertyChangedEvent);
    UMythicAssetManager::Get().ForgetProficiencyTracks();
    UE_LOG(Myth, Log, TEXT("%s"), *GetProgressionBreakdown());
}

#endif
