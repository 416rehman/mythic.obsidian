
#pragma once

#include "CoreMinimal.h"
#include "World/LivingWorld/Changes/MythicWorldChange.h"

struct FMythicStoryConditionSpec {
    TArray<FString> RequireAll;
    TArray<FString> RequireAny;
    TArray<FString> BlockAny;

    bool operator==(const FMythicStoryConditionSpec &O) const {
        return RequireAll == O.RequireAll && RequireAny == O.RequireAny && BlockAny == O.BlockAny;
    }
    bool operator!=(const FMythicStoryConditionSpec &O) const { return !(*this == O); }
};

struct FMythicRewardsSpec {
    float XpPercentage = 0.0f;
    FString XpProficiency;
    FString ItemId;
    int32 ItemQuantity = 0;

    bool IsEmpty() const { return XpPercentage <= 0.0f && (ItemId.IsEmpty() || ItemQuantity <= 0); }

    bool operator==(const FMythicRewardsSpec &O) const {
        return XpPercentage == O.XpPercentage && XpProficiency == O.XpProficiency && ItemId == O.ItemId &&
               ItemQuantity == O.ItemQuantity;
    }
    bool operator!=(const FMythicRewardsSpec &O) const { return !(*this == O); }
};

struct FMythicBranchSpec {
    FString Outcome;
    TArray<FString> GrantFlags;
    TArray<FString> Next;
    TArray<FString> Cancel;

    bool operator==(const FMythicBranchSpec &O) const {
        return Outcome == O.Outcome && GrantFlags == O.GrantFlags && Next == O.Next && Cancel == O.Cancel;
    }
    bool operator!=(const FMythicBranchSpec &O) const { return !(*this == O); }
};

struct FMythicTaskSpec {
    FString Id;
    FString Display;
    FString TriggerTag;
    FString PayloadTag;
    FString TargetFaction;
    FString TargetRole;
    int32 Count = 1;
    bool bOptional = false;
    FMythicStoryConditionSpec Precondition;
    TArray<FString> GrantStoryTags;
    TArray<FMythicBranchSpec> Branches;
    TArray<FString> Next;

    bool operator==(const FMythicTaskSpec &O) const {
        return Id == O.Id && Display == O.Display && TriggerTag == O.TriggerTag && PayloadTag == O.PayloadTag &&
               TargetFaction == O.TargetFaction && TargetRole == O.TargetRole &&
               Count == O.Count && bOptional == O.bOptional && Precondition == O.Precondition &&
               GrantStoryTags == O.GrantStoryTags && Branches == O.Branches && Next == O.Next;
    }
    bool operator!=(const FMythicTaskSpec &O) const { return !(*this == O); }
};

struct FMythicOutcomeSpec {
    FString Outcome;
    FMythicStoryConditionSpec When;
    FMythicRewardsSpec Rewards;
    TArray<FString> GrantStoryTags;
    TArray<FMythicWorldChangeRow> WorldChanges;

    bool operator==(const FMythicOutcomeSpec &O) const {
        return Outcome == O.Outcome && When == O.When && Rewards == O.Rewards && GrantStoryTags == O.GrantStoryTags && WorldChanges == O.WorldChanges;
    }
    bool operator!=(const FMythicOutcomeSpec &O) const { return !(*this == O); }
};

struct FMythicQuestFactionAuthorizationSpec {
    FString IssuerFaction;
    FString TargetFaction;
    FString TargetRole;
    FString ServiceKind;
    float DurationSeconds = 0.0f;
    TArray<FString> MissionActions;

    bool operator==(const FMythicQuestFactionAuthorizationSpec &O) const {
        return IssuerFaction == O.IssuerFaction && TargetFaction == O.TargetFaction && TargetRole == O.TargetRole &&
               ServiceKind == O.ServiceKind && DurationSeconds == O.DurationSeconds && MissionActions == O.MissionActions;
    }
};

struct FMythicQuestSpec {
    FString Id;
    FString Display;
    FMythicStoryConditionSpec UnlockCondition;
    TArray<FString> ExclusiveLockTags;
    bool bOptional = false;
    TArray<FMythicTaskSpec> Tasks;
    TArray<FMythicOutcomeSpec> Outcomes;
    FMythicRewardsSpec Rewards;
    TArray<FString> GrantStoryTags;
    TOptional<FMythicQuestFactionAuthorizationSpec> FactionAuthorization;

    bool operator==(const FMythicQuestSpec &O) const {
        return Id == O.Id && Display == O.Display && UnlockCondition == O.UnlockCondition &&
               ExclusiveLockTags == O.ExclusiveLockTags && bOptional == O.bOptional && Tasks == O.Tasks &&
               Outcomes == O.Outcomes && Rewards == O.Rewards && GrantStoryTags == O.GrantStoryTags &&
               FactionAuthorization == O.FactionAuthorization;
    }
    bool operator!=(const FMythicQuestSpec &O) const { return !(*this == O); }
};

struct FMythicStorylineSpec {
    FString Id;
    FString Display;
    FString ArcTag;
    FMythicStoryConditionSpec ArcGate;
    TArray<FMythicQuestSpec> Quests;
    FMythicRewardsSpec Rewards;
    TArray<FString> GrantStoryTags;

    bool operator==(const FMythicStorylineSpec &O) const {
        return Id == O.Id && Display == O.Display && ArcTag == O.ArcTag && ArcGate == O.ArcGate && Quests == O.Quests &&
               Rewards == O.Rewards && GrantStoryTags == O.GrantStoryTags;
    }
    bool operator!=(const FMythicStorylineSpec &O) const { return !(*this == O); }
};

class MYTHIC_API FMythicNarrativeJson {
public:
    static bool ParseTaskSpec(const FString &Json, FMythicTaskSpec &Out);
    static FString SerializeTaskSpec(const FMythicTaskSpec &Spec);

    static bool ParseStorylineSpec(const FString &Json, FMythicStorylineSpec &Out);
    static FString SerializeStorylineSpec(const FMythicStorylineSpec &Spec);
};
