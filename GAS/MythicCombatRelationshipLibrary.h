#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "GAS/MythicCombatRelationship.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "Experimental/ConcurrentLinearAllocator.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicCombatRelationshipLibrary.generated.h"

class AActor;
class AMythicPlayerState;
class UMythicHarvestClaimMembershipSubsystem;
class UMythicPartySubsystem;
class UWorld;
struct FGameplayEffectContextHandle;
struct FGameplayEffectSpec;
struct FHitResult;

/** Only the current call can reuse a relationship. A delayed hit must check again. */
class MYTHIC_API FMythicHarmScope {
public:
    FMythicHarmScope(const UObject &Action, const AActor *Attacker);
    FMythicHarmScope(const FMythicHarmScope &) = delete;
    FMythicHarmScope &operator=(const FMythicHarmScope &) = delete;

    static FMythicHarmScope *Find(const UObject &Action);
    static FMythicHarmScope *Pending(const UObject &Action);
    static void Bind(const UObject &Action, const FGameplayEffectContextHandle &Context);
    static bool Admit(const UObject &Action, const AActor *Source, const AActor *Target);
    static bool Admit(const UObject &Action, const UWorld *World, const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId);
    static bool Allows(const FGameplayEffectSpec &Spec, const AActor *Source, const AActor *Target);
    static bool Allows(const FGameplayEffectSpec &Spec, const UWorld *World, const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId);
    static bool Allows(const FGameplayEffectContextHandle &Context, const AActor *Source, const AActor *Target);
    static bool Allows(const FGameplayEffectContextHandle &Context, const UWorld *World, const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId);
    static MythicCombat::FHitRollKey ClaimHit(const FGameplayEffectContextHandle &Handle, AActor *Source, AActor *Target);
    static MythicCombat::FHitRollKey StatusHit(const UObject &Action, AActor *Source, AActor *Target);
    MythicCombat::FHitRollKey StatusHit(const FMythicEntityId &Target) const;

#if WITH_DEV_AUTOMATION_TESTS
    int32 ResolutionCount = 0;
    int32 ReuseCount = 0;
#endif

private:
    friend struct FMythicDamageAction;
    struct FParticipant {
        const AMythicPlayerState *Player = nullptr;
        FMythicEntityId Identity;
        uint32 KeyRevision = 0;
        int32 SessionId = 0;
        bool bPlayerPawn = false;
        bool Read(const AActor *Actor);
        bool Read(const UWorld *World, const FMythicEntityId &InIdentity);
        bool operator==(const FParticipant &Other) const;
    };
    struct FVerdict {
        FParticipant Target;
        EMythicCombatRelation Relation;
        MythicCombat::FHitRollKey LastHit;
    };

    void RefreshFor(const FParticipant &CurrentSource);
    static FMythicHarmScope *Find(const FGameplayEffectContextHandle &Handle);
    bool Check(const AActor *Source, const AActor *Target);
    bool Check(const UWorld *QueryWorld, const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId);
    TWeakObjectPtr<const AActor> PendingTarget;
    const UObject &Action;
    const AActor *Attacker;
    const UWorld *World;
    const UMythicHarvestClaimMembershipSubsystem *Roster;
    const UMythicPartySubsystem *Companions;
    uint64 Sequence;
    bool bApplying = false;
    uint64 RosterRevision = 0;
    uint64 BindingRevision = 0;
    FParticipant Instigator;
    TGuardValue<FMythicHarmScope *> Binding;
    TMap<TWeakObjectPtr<const AActor>, FVerdict, TInlineSetAllocator<1, FConcurrentLinearSetAllocator>> Verdicts;
    TMap<FMythicEntityId, FVerdict, TInlineSetAllocator<1, FConcurrentLinearSetAllocator>> EntityVerdicts;
};

/** The one door every damage, status and targeting path asks before touching another player's side. */
UCLASS()
class MYTHIC_API UMythicCombatRelationshipLibrary : public UBlueprintFunctionLibrary {
    GENERATED_BODY()

public:
    /** Resolves canonical FMythicEntityId for any player, companion, pawn, or presented actor. */
    static FMythicEntityId ResolveEntityId(const AActor *Actor);

    /**
     * Canonical key of the player behind an actor: a PlayerState, a possessed pawn or controller, a ridden or
     * summoned mount, or a companion through its party leader. Empty when nobody owns it.
     */
    static FString ResolveOwnerKey(const AActor *Actor);
    static FString ResolveOwnerKey(const UWorld *World, const FMythicEntityId &EntityId);

    /**
     * True for a PlayerState, a pawn a player stands in, or a pawn whose ability system a PlayerState owns; a mount is
     * never a player pawn.
     */
    static bool IsPlayerPawn(const AActor *Actor);
    static bool IsPlayerEntity(const UWorld *World, const FMythicEntityId &EntityId);

    static EMythicCombatRelation Resolve(const AActor *Source, const AActor *Target);
    static EMythicCombatRelation Resolve(const UWorld *World, const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId);

    /** Whether Source may hurt Target under the live FriendlyFire and PvP rules. Self and unowned pairs always may. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Combat|Relationship")
    static bool CanHarm(const AActor *Source, const AActor *Target);
    static bool CanHarm(const UWorld *World, const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId);

    /** Whether Target is an enemy of Source under the live PvP rule; allies and unowned actors never are. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Combat|Relationship")
    static bool IsHostileTarget(const AActor *Source, const AActor *Target);
    static bool IsHostileTarget(const UWorld *World, const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId);

    /** True for Source itself, or when Source is a player and Target is in its party: a player or a companion NPC. */
    static bool IsAbilityPartyMember(const AActor *Source, const AActor *Target);
    static bool IsAbilityPartyMember(const UWorld *World, const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId);

    /**
     * IsHostileTarget, except a party member never counts and a pair with an unowned side asks AI/faction attitude. An NPC
     * that is fighting either side's party, or still remembers a wound from it, counts whatever its faction. So does an NPC
     * in any fight if its kind preys on or competes with the other side's kind.
     */
    static bool IsHostileForAbilityEffects(const AActor *Source, const AActor *Target);
    static bool IsHostileForAbilityEffects(const UWorld *World, const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId);

    /** Whether an area effect from Source hits Target: an enemy, an ally while friendly fire is on, or a training target. A neutral is spared. */
    static bool AreaReaches(const AActor *Source, const AActor *Target);
    static bool AreaReaches(const UWorld *World, const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId);

    /** Drops the targets Source may not harm, so targeting never names what application would refuse. */
    static void RemoveRefusedTargets(TArray<FHitResult> &Hits, const AActor *Source);
    static void RemoveRefusedTargets(TArray<AActor *> &Targets, const AActor *Source);
};
