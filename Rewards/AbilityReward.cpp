#include "AbilityReward.h"
#include "GameFramework/PlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Progression/Skills/MythicSkillComponent.h"

bool UAbilityReward::Give(FRewardContext& Context) const {
    const auto* PC = Context.PlayerController;
    if (!IsValid(PC) || !PC->HasAuthority() || !SkillDefinition) return false;
    auto* State = PC->GetPlayerState<AMythicPlayerState>();
    auto* Skills = State ? State->GetSkillComponent() : nullptr;
    return Skills && Skills->AcceptRewardSkill(SkillDefinition);
}
FText UAbilityReward::GetPreviewText() const {
    return SkillDefinition ? FText::Format(NSLOCTEXT("Mythic","LearnAbilityReward","Learn {0}"),SkillDefinition->Name) : FText::GetEmpty();
}

TSoftObjectPtr<UTexture2D> UAbilityReward::GetPreviewIcon() const {
    return SkillDefinition ? SkillDefinition->Icon : nullptr;
}
