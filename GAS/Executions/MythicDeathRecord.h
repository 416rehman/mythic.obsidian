#pragma once

#include "CoreMinimal.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "Mass/EntityHandle.h"
#include "World/Hunting/MythicSkinningRules.h"

class AMythicPlayerController;
class AMythicPlayerState;
class UMythicLifeComponent;
class UMythicLivingWorldSubsystem;
struct FMythicCorpseIdentity;
struct FMythicLethalBodyImpact;
class UMythicNpcKindDefinition;
namespace MythicCombat { struct FMassVictim; }

struct FMythicMassDeath {
    const MythicCombat::FMassVictim &Subject;
    const UMythicNpcKindDefinition &Kind;
    const FGameplayTagContainer &Tags;
    const FMythicLethalBodyImpact &Impact;
    FMythicEntityId Source;
    int32 Level;
    float Experience;
    bool bTrained;
};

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
    FGameplayTag Origin;
    FGameplayTag Status;
    FMassEntityHandle Entity;
    bool bUnseen = false;

    FMythicDeathRecord() = default;
    FMythicDeathRecord(FMythicEntityId Victim, FMythicFactionId Faction, FGameplayTag Role, FMythicCellCoord At, bool bAffects = true)
        : VictimId(Victim), VictimFaction(Faction), VictimRole(Role), Cell(At), bAffectsFaction(bAffects) {}

    static FGameplayTagContainer CauseTags(FGameplayTag Origin, FGameplayTag Status, FGameplayTag State, bool bCritical,
        const FGameplayTagContainer &Facets, const FGameplayTagContainer &HitTags = FGameplayTagContainer::EmptyContainer);
    static void Resolve(UMythicLifeComponent &Life, AActor *Killer);
    bool ResolveMass(UWorld &World, const FMythicMassDeath &Death, AActor *Killer);
    bool Publish(UMythicLivingWorldSubsystem &Living, const FMythicWitnessClaim *Claim = nullptr);
    /**
     * Somebody dies whom nobody struck down, such as in a famine, near a player or not. Everything that follows a death in a fight
     * follows this one too. Elsewhere is where it happens when nobody knows where they are.
     */
    static bool Befall(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, FGameplayTag Cause, const FMythicCellCoord &Elsewhere = {});

private:
    struct FVictim;
    struct FCredit {
        TWeakObjectPtr<AMythicPlayerController> Player;
        bool bHostile;
    };
    TArray<FCredit, TInlineAllocator<4>> Credited;
    bool Settle(UWorld *World, const FVictim &Victim, AActor *Killer);
    void FindVictim(UMythicLifeComponent &Life, AActor &Owner, const UMythicLivingWorldSubsystem *Living);
    FGameplayTag FindCause() const;
    void PlaceOnGround(UWorld &World, UMythicLivingWorldSubsystem &Living);
    /** Whatever stays behind of an NPC. */
    void LeaveRemains(UWorld &World, UMythicLivingWorldSubsystem &Living, const FMythicCorpseIdentity &Identity,
        const FMythicLethalBodyImpact *Impact) const;
    void CollectCredit(UWorld &World, AController *Controller, float Range);
    void AwardCredit(UWorld &World, const FVictim &Victim, FGameplayTag Tier, int32 Rank, bool bLoot) const;
    void NotifyMemory(UWorld *World, const FMythicCorpseIdentity &Identity,
        AMythicPlayerState *KillerPS, AController *Controller, AActor *Killer) const;
};
