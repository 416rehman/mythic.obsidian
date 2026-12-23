#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/HitResult.h"
#include "GAS/Combat/MythicMassCombat.h"

class AActor;
class UAbilitySystemComponent;
class UAttackFragment;
struct FMythicAbilityDamageResult;

/** Hits of a fixed size through the paths the game uses. Item data must be loaded first (see FMythicTestItemCatalog). */
namespace MythicMassHit {
FMythicStrikeTarget Subject(const UMythicLivingWorldSubsystem &Living, FMassEntityHandle Entity);

/** The victim's armor and shield still reduce Damage, so compare with the receipt. */
MythicMassCombat::FReceipt NpcHitsNpc(UMythicLivingWorldSubsystem &Living, FMassEntityHandle Attacker, FMassEntityHandle Victim,
    float Damage, FGameplayTag Origin = {});
MythicMassCombat::FReceipt NpcHitsPlayer(UMythicLivingWorldSubsystem &Living, FMassEntityHandle Attacker, AActor &Player,
    float Damage, FGameplayTag Origin = {});
FMythicAbilityDamageResult PlayerHitsNpc(UMythicLivingWorldSubsystem &Living, UAbilitySystemComponent &Attacker,
    FMassEntityHandle Victim, float Damage, bool bCritical = false, const UAttackFragment *Weapon = nullptr, const FHitResult &Contact = {});

bool NpcGivesNpcStatus(UMythicLivingWorldSubsystem &Living, FMassEntityHandle Attacker, FMassEntityHandle Victim,
    FGameplayTag Status, float Seconds);
bool NpcGivesPlayerStatus(UMythicLivingWorldSubsystem &Living, FMassEntityHandle Attacker, AActor &Player,
    FGameplayTag Status, float Seconds, const FMythicReactionPath &Reactions = {});
}
#endif
