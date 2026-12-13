#pragma once

#include "CoreMinimal.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "Mass/EntityHandle.h"
#include "World/Hunting/MythicSkinningRules.h"

class AMythicCorpse;
class AMythicNPCCharacter;
class AMythicPlayerController;
class AMythicPlayerState;
class UMythicLifeComponent;
class UMythicLivingWorldSubsystem;
struct FMythicCorpseIdentity;

// Synchronous authority snapshot. Only the World Record projection crosses the frame boundary.
struct MYTHIC_API FMythicDeathRecord {
    FMythicEntityId VictimId;
    FMythicFactionId VictimFaction;
    FGameplayTag VictimRole;
    FMythicCellCoord Cell;
    bool bAffectsFaction = true;
    FMythicEntityId KillerId;
    FGuid IncidentId;
    double WorldTime = 0.;
    FMythicKillContext KillContext;
    FMythicMoralAction MoralVector;
    FTransform Pose;
    FVector Velocity = FVector::ZeroVector;
    EMythicDamageOrigin Origin = EMythicDamageOrigin::Other;
    FGameplayTag Status;
    FGameplayTagContainer HitTags;
    FMassEntityHandle Entity;
    TWeakObjectPtr<AMythicCorpse> Corpse;
    TArray<TWeakObjectPtr<AMythicPlayerController>, TInlineAllocator<4>> Credited;

    FMythicDeathRecord() = default;
    FMythicDeathRecord(FMythicEntityId Victim, FMythicFactionId Faction, FGameplayTag Role, FMythicCellCoord At, bool bAffects = true)
        : VictimId(Victim), VictimFaction(Faction), VictimRole(Role), Cell(At), bAffectsFaction(bAffects) {}

    static void Resolve(UMythicLifeComponent &Life, AActor *Killer);
    bool Publish(UMythicLivingWorldSubsystem &Living, const FMythicWitnessClaim *Claim = nullptr);

private:
    void Settle(UMythicLifeComponent &Life, AActor *Killer);
    void FindVictim(AActor &Owner, const UMythicLivingWorldSubsystem *Living);
    void CollectCredit(UWorld &World, AController *Controller, float Range);
    void AwardCredit(UMythicLifeComponent &Life, AActor &Owner, FGameplayTag Tier, int32 Rank, bool bLoot) const;
    void CaptureCorpse(UMythicLifeComponent &Life, AMythicNPCCharacter &Npc, const FMythicCorpseIdentity &Identity,
        UMythicLivingWorldSubsystem *LivingWorld);
    void NotifyMemory(AActor *Owner, const FMythicCorpseIdentity &Identity,
        AMythicPlayerState *KillerPS, AController *Controller, AActor *Killer) const;
};
