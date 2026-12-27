
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/Effects/MythicEffect.h"


UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_IMMUNE_HARDCC, "GAS.Immune.HardCC",
                               "Target is temporarily immune to hard crowd control (Stun/Freeze); granted by the CC-escalation framework");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_IMMUNE_FALLDAMAGE, "GAS.Immune.FallDamage",
                               "Takes no fall damage while a rune holds this tag on the character");

UMythicGE_CCImmune::UMythicGE_CCImmune() {
    // Each target's tier sets the length in Mythic Combat settings.
    Lifetime = EMassEffectLifetime::Timed;
    GrantedTags.AddTag(GAS_IMMUNE_HARDCC);
}
