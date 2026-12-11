#include "MythicSaveGame.h"
#include "Progression/Skills/MythicSkillComponent.h"

void UMythicSaveGame::FixupData() {
    if (CharacterData.DataVersion == CurrentCharacterSaveVersion) {
        CharacterData.UnlockedSkillSlots = UMythicSkillComponent::SlotCount;
        CharacterData.EquippedSkills.SetNum(UMythicSkillComponent::SlotCount);
    }
}
