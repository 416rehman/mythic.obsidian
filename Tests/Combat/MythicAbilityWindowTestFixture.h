#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/MythicCombatComponent.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "Tests/Combat/MythicAbilityWindowTestProbe.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Stats/MythicTags_Stats.h"

inline UMythicLifeComponent *FillAbilityTestStamina(UMythicCombatComponent &System, float Maximum) {
    auto *Life = UMythicLifeComponent::FindHealthComponent(System.GetAvatarActor());
    if (!Life) return nullptr;
    System.SetStatBase(STAT_MAX_STAMINA, Maximum);
    return Life->AdjustStamina(Maximum) && Life->GetCurrentStamina() == Maximum ? Life : nullptr;
}

inline UMythicSkillDefinition* MakeAbilityWindowTestDefinition(UObject* Outer,FGameplayTag CooldownTag) {
    auto* Definition=NewObject<UMythicSkillDefinition>(Outer);
    Definition->Name=FText::FromString(TEXT("Automation action probe"));
    Definition->Description=FText::FromString(TEXT("Test fixture for production action admission."));
    Definition->Hint=FText::FromString(TEXT("Automation only"));
    Definition->Icon=FSoftObjectPath(TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    Definition->RuntimeAbility=UMythicAbilityWindowTestProbe::StaticClass();
    Definition->CooldownTag=CooldownTag; Definition->CooldownSeconds=10;
    Definition->bHasMasteryTrack=true; Definition->MasteryUseThresholds={10,25};
    FMythicAbilityActionProfile& Action=Definition->Actions.AddDefaulted_GetRef();
    Action.ActionId=TEXT("Probe"); Action.MinimumDamage=Action.MaximumDamage=10; Action.bScaleWithPrimaryStats=false;
    for (const auto* Tag:{TEXT("Ability.Action.Reach.Ranged"),TEXT("Ability.Action.Element.Physical"),TEXT("Ability.Action.Effect.Damage")})
        Action.Facets.AddTag(FGameplayTag::RequestGameplayTag(Tag));
    return Definition;
}

/** Equips a skill that runs this class, as a player with a body would. Null when the skill component refuses it. */
template <typename WindowType>
WindowType *EquipAbilityTestWindow(AMythicPlayerState &Player, UMythicSkillDefinition &Definition, int32 Slot = 0) {
    auto *Skills = Player.GetSkillComponent();
    Definition.RuntimeAbility = WindowType::StaticClass();
    RegisterAbilityTestDefinition(Skills, &Definition);
    Skills->ServerEquipSkill(Slot, &Definition);
    return Cast<WindowType>(Skills->GetWindow(Slot));
}
#endif
