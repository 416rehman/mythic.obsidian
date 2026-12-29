
#pragma once

#include "CoreMinimal.h"
#include "RewardBase.h"
#include "AbilityReward.generated.h"

class UMythicSkillDefinition;

UCLASS(BlueprintType, Blueprintable)
class MYTHIC_API UAbilityReward : public URewardBase {
    GENERATED_BODY()

public:
    /** Skill the player learns. Learning it does not equip it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ability")
    TObjectPtr<UMythicSkillDefinition> SkillDefinition;

    virtual bool Give(FRewardContext &Context) const override;

    virtual FText GetPreviewText() const override;
    virtual TSoftObjectPtr<UTexture2D> GetPreviewIcon() const override;

    virtual bool CanReapplyOnLoad() const override { return true; }

    /** Teach the reward's skill to this player. Only the server can. */
    UFUNCTION(BlueprintCallable)
    static bool GiveAbilityReward(UAbilityReward *Reward, APlayerController *PlayerController) {
        auto Context = FRewardContext(PlayerController);
        return Reward && Reward->Give(Context);
    }
};
