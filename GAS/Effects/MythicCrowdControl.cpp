
#include "GAS/Effects/MythicCrowdControl.h"

#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_IMMUNE_HARDCC, "GAS.Immune.HardCC",
                               "Target is temporarily immune to hard crowd control (Stun/Freeze); granted by the CC-escalation framework");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_IMMUNE_FALLDAMAGE, "GAS.Immune.FallDamage",
                               "Target takes no fall damage while this is on its ASC; held by a rune as a loose server tag");

UMythicGE_CCImmune::UMythicGE_CCImmune() {
    // Each target's tier sets the length in Mythic Combat settings.
    DurationPolicy = EGameplayEffectDurationType::HasDuration;
}

void UMythicGE_CCImmune::PostInitProperties() {
    Super::PostInitProperties();

    UTargetTagsGameplayEffectComponent &TagComp = FindOrAddComponent<UTargetTagsGameplayEffectComponent>();
    FInheritedTagContainer Container;
    Container.AddTag(GAS_IMMUNE_HARDCC);
    TagComp.SetAndApplyTargetTagChanges(Container);
}
