#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "RewardBase.generated.h"

class UItemReward;
class ULootReward;
class UAbilityReward;
class UAttributeReward;
class UXPReward;
class AMythicPlayerController;
struct FItemRewardContext;
struct FLootRewardContext;
/** One bundle may deliver part of its contents to the ground and fail a different grant. */
struct FMythicRewardReceipt {
    bool bSucceeded = false;
    bool bDroppedNearby = false;
};

USTRUCT(Blueprintable, BlueprintType)
struct FRewardContext {
    GENERATED_BODY()

    FRewardContext() {}
    FRewardContext(APlayerController *PlayerController) : PlayerController(PlayerController) {}

    /** Authoritative player controller that owns and receives this reward. */
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Reward Context")
    APlayerController *PlayerController = nullptr;

    /** Set by a successful inventory overflow or world drop. */
    bool bDropped = false;
};

UCLASS(Abstract)
class MYTHIC_API URewardBase : public UDataAsset {
    GENERATED_BODY()

public:
    virtual bool Give(FRewardContext &Context) const {
        return false;
    };

    virtual FText GetPreviewText() const { return FText::GetEmpty(); }

    /** The picture on the reward itself. Leave empty for a grant described by its value alone. */
    virtual TSoftObjectPtr<UTexture2D> GetPreviewIcon() const { return {}; }

    virtual bool CanReapplyOnLoad() const { return false; }
};

USTRUCT(BlueprintType, Blueprintable)
struct FRewardsToGive {
    GENERATED_BODY()

    /** Optional proficiency XP reward granted by this bundle. */
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rewards")
    TObjectPtr<UXPReward> XPReward;

    /** Optional exact item reward granted by this bundle. */
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rewards")
    TObjectPtr<UItemReward> ItemReward;

    /** Optional randomized loot-table reward granted by this bundle. */
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rewards")
    TObjectPtr<ULootReward> LootReward;

    /** Optional Gameplay Ability reward granted by this bundle. */
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rewards")
    TObjectPtr<UAbilityReward> AbilityReward;

    /** Optional source-addressed permanent stat reward granted by this bundle. */
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rewards")
    TObjectPtr<UAttributeReward> AttributeReward;

    /** True when at least one kind of reward is set. */
    bool HasAny() const;

    bool Give(APlayerController *PlayerController, bool IsPrivateItem = true, int32 ItemLevel = 0, FVector SpawnLocation = FVector::ZeroVector) const;

    /** Items go into the player's pack. What does not fit drops beside the player. */
    FMythicRewardReceipt GiveToPack(AMythicPlayerController &Player, bool bAnnouncedByMilestone = false) const;

    /** The level announces its own items. A separate item notice would celebrate them twice. */
    static FMythicRewardReceipt GiveMilestoneGrant(URewardBase &Reward, AMythicPlayerController &Player);

    FText GetPreviewText() const;

private:
    bool GiveAll(FItemRewardContext& Items, FLootRewardContext& Loot) const;
};
