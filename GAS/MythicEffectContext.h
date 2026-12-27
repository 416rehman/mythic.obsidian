#pragma once

#include "Engine/HitResult.h"
#include "GAS/Life/MythicStatusMeter.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Abilities/MythicAbilityWindowTypes.h"
#include "Abilities/MythicAbilityActionTypes.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "World/Entity/MythicEntityId.h"
#include "Stats/MythicStat.h"

#include "MythicEffectContext.generated.h"

class AActor;
class AController;
class APawn;
class APlayerState;
class UObject;
class UPhysicalMaterial;
class UMythicCombatComponent;
class UMythicStatusEffectDefinition;
struct FMythicEffectContext;
struct FMythicEventData;
namespace MythicMassCombat { struct FAttack; struct FEventTarget; }

struct FMythicTerminalKill {
    TWeakObjectPtr<AActor> Source;
    TWeakObjectPtr<AActor> Victim;
    FMythicEntityId VictimId;
    TWeakObjectPtr<UMythicEntityPresentationComponent> Presentation;
    FMythicEntityPresentationInstance Instance;
    FGameplayTag NpcFaction;
    FGameplayTag NpcRole;
    FVector Location = FVector::ZeroVector;
    bool bHostile = false;

    static MYTHIC_API FMythicTerminalKill Capture(AActor *Source, AActor *Victim);
    bool MYTHIC_API IsSameVictim(const AActor *Target) const;
};

/** Shares one context between a hit or effect and everything that reacts to it. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEffectContextHandle {
    GENERATED_BODY()

    FMythicEffectContextHandle() = default;
    explicit FMythicEffectContextHandle(TSharedRef<FMythicEffectContext> Context) : Data(Context) {}
    static FMythicEffectContextHandle Make();

    bool IsValid() const { return Data.IsValid(); }
    FMythicEffectContext *Get() const { return Data.Get(); }
    /** A copy that later changes to this one do not reach. */
    FMythicEffectContextHandle Duplicate() const;

    void AddInstigator(AActor *Instigator, AActor *Causer) const;
    void AddSourceObject(const UObject *Source) const;
    void AddHitResult(const FHitResult &Hit) const;
    /** Whoever this counts for: a player state, a pawn, or the world's game state for a hazard. */
    AActor *GetInstigator() const;
    /** What touched the target, such as a projectile or the attacker's body. */
    AActor *GetEffectCauser() const;
    /** The skill, rune, item or status behind it. */
    UObject *GetSourceObject() const;
    const FHitResult *GetHitResult() const;

    bool operator==(const FMythicEffectContextHandle &) const = default;

private:
    TSharedPtr<FMythicEffectContext> Data;
};

template <>
struct TStructOpsTypeTraits<FMythicEffectContextHandle> : TStructOpsTypeTraitsBase2<FMythicEffectContextHandle> {
    enum { WithCopy = true, WithIdenticalViaEquality = true };
};

/** Everything one hit or effect carries from its cause to its result. It stays on the machine that made it. */
struct MYTHIC_API FMythicEffectContext {
    /** The player who caused this. Null for an NPC or a hazard. */
    UMythicCombatComponent *GetSource() const { return Character.Get(); }
    static UMythicCombatComponent *FindSource(const FMythicEffectContextHandle &Handle);

    void AddInstigator(AActor *InInstigator, AActor *InEffectCauser);
    AActor *GetInstigator() const { return Instigator.Get(); }
    AActor *GetEffectCauser() const { return EffectCauser.Get(); }
    void AddSourceObject(const UObject *Source) { SourceObject = const_cast<UObject *>(Source); }
    UObject *GetSourceObject() const { return SourceObject.Get(); }
    void AddHitResult(const FHitResult &Hit) { HitResult = MakeShared<FHitResult>(Hit); }
    const FHitResult *GetHitResult() const { return HitResult.Get(); }

    const UPhysicalMaterial *GetPhysicalMaterial() const;

    FGameplayTagContainer HitIntents;
    FGameplayTagContainer IntentOverrides;

    bool HasIntent(FGameplayTag Type) const { return HitIntents.HasTagExact(Type); }

    void SetCalculatedIntent(FGameplayTag Type, bool bEnabled) {
        if (bEnabled) HitIntents.AddTag(Type);
        else HitIntents.RemoveTag(Type);
    }

    void SetIntent(FGameplayTag Type, bool bEnabled) {
        IntentOverrides.AddTag(Type);
        SetCalculatedIntent(Type, bEnabled);
    }

    bool IsCriticalHit() const { return HasIntent(GAS_HIT_CRITICAL); }
    void SetCriticalHit(bool bEnabled) { SetIntent(GAS_HIT_CRITICAL, bEnabled); }

    bool IsDodged() const { return bDodged; }
    void SetDodged(bool bInDodged) { bDodged = bInDodged; }

    FGameplayTag DamageOrigin;
    FGuid SourceActivationId;
    uint32 ReactionGeneration = 0;

    const FMythicReactionPath &GetReactions() const { return Reactions; }
    void SetReactions(const FMythicReactionPath &Path) {
        Reactions = Path;
        ReactionGeneration = Path.Num();
    }

    FName ActionId;
    FGuid ActionGroupId;
    FGuid ActionOccurrenceId;
    FGameplayTagContainer ActionFacets;
    TSharedPtr<const FMythicAbilityActionSnapshot> ActionSnapshot;

    // A sweep shares its equipment bases. Each target still evaluates its own conditional modifiers.
    TSharedPtr<const TMap<FMythicStat, float>> HitBases;
    bool ReadSource(UMythicCombatComponent &Source, const FMythicStat &Stat,
        const FGameplayTagContainer &SourceTags, const FGameplayTagContainer &TargetTags, float &Value) const;

    // Authority only. A pooled causer's address can represent a different NPC on the next pulse.
    FMythicEntityId StatusSource;
    FMythicEntityId MassTarget;
    // A kill can retire the entity before a talent measures its facing or chooses a centre.
    const MythicMassCombat::FEventTarget *MassParticipant = nullptr;
    // Only the synchronous application may read the attacker's Mass row.
    const MythicMassCombat::FAttack *MassSource = nullptr;
    // A sweep copies the source intent for each target. Only the hit on that target settles HitRolls.
    MythicCombat::FHitRollKey SourceRolls;
    MythicCombat::FHitRollKey HitRolls;
    uint32 RollBranch = 0;
    const MythicCombat::FHitRollKey &EventRolls() const { return HitRolls.IsValid() ? HitRolls : SourceRolls; }
    float ActionShare = 1;
    FMythicAbilityDamageResult ResolvedDamage;
    // Consumed once when Life settles this hit. Follow-up attacks start empty.
    TArray<FMythicBuildup, TInlineAllocator<2>> PendingBuildups;
    FMythicAbilityHealResult ResolvedHealing;
    TArray<FMythicOwnedShieldAbsorption> OwnedShieldAbsorption;
    bool bDamagePreDispatched = false;
    // A delayed hit must resolve the current relationship again.
    uint64 HarmSequence = 0;
    const FMythicTerminalKill *GetTerminalKill(const FMythicEventData &Event) const { return TerminalKillEvent == &Event ? TerminalKill : nullptr; }

    // How much of this hit the target's shield ate. The on-hit chain adds it back so a fully absorbed hit
    // still counts as a hit.
    float GetShieldAbsorbed() const { return ShieldAbsorbed; }
    void SetShieldAbsorbed(float InShieldAbsorbed) { ShieldAbsorbed = InShieldAbsorbed; }

    // A rune's one-shot MORE multiplier on this hit. The execution applies it after the crit multiply and outside
    // the compose buckets, so it never rides a diminishing curve or the More stack cap.
    float GetBonusDamageMultiplier() const { return BonusDamageMultiplier; }
    void SetBonusDamageMultiplier(float Multiplier) { BonusDamageMultiplier = Multiplier; }

    // GAS.Hit.* tags this hit carries into the Dmg.Delivered / Dmg.Received payloads and the combat text.
    void AddHitTag(const FGameplayTag &Tag) { HitTags.AddTag(Tag); }
    const FGameplayTagContainer &GetHitTags() const { return HitTags; }

    /**
     * True when both contexts come from the same ability and the same source object, so an event raised by one
     * counts as "from this source" for the other. A missing source object never matches: two unattributed effects
     * are not one source.
     */
    static bool IsSameSource(const FMythicEffectContext &A, const FMythicEffectContext &B);

    /**
     * Records the event this effect answers and the trigger clause that fired, as a 1-based index into this
     * context's talent Triggers (0 for none). Call after the source object is set: a cause from the same source
     * stores nothing more, so only a cross-source cause pays for an object reference.
     */
    void SetCause(const FMythicEffectContext &Cause, uint8 InTriggerClause);
    bool HasCause() const { return bHasCause; }
    FGameplayTag GetCauseOrigin() const { return CauseOrigin; }
    uint8 GetTriggerClause() const { return TriggerClause; }
    bool IsCauseSameSource() const { return bCauseSameSource; }
    const UObject *GetCauseSourceObject() const;

    // The status this effect belongs to. It sits apart from the source object so a status keeps the source that
    // applied it, and a kill by the status still counts as that source's.
    const UMythicStatusEffectDefinition *GetStatusDefinition() const;
    void SetStatusDefinition(const UMythicStatusEffectDefinition *InStatusDefinition);

private:
    TWeakObjectPtr<AActor> Instigator;
    TWeakObjectPtr<AActor> EffectCauser;
    TWeakObjectPtr<UObject> SourceObject;
    TSharedPtr<FHitResult> HitResult;
    bool bDodged = false;
    float ShieldAbsorbed = 0.0f;
    float BonusDamageMultiplier = 1.0f;
    FGameplayTagContainer HitTags;
    FGameplayTag CauseOrigin;
    uint8 TriggerClause = 0;
    bool bHasCause = false;
    bool bCauseSameSource = false;
    // Empty for a same-source cause; the getter then answers with this context's own source object.
    TWeakObjectPtr<const UObject> CauseSourceObject;
    TWeakObjectPtr<const UMythicStatusEffectDefinition> StatusDefinition;
    TWeakObjectPtr<UMythicCombatComponent> Character;
    friend class UMythicCombatComponent;
    friend struct FMythicEffectContextHandle;
    // Only the depth is public. The path contains private identities and gear.
    FMythicReactionPath Reactions;
    const FMythicTerminalKill *TerminalKill = nullptr;
    const FMythicEventData *TerminalKillEvent = nullptr;
};

namespace MythicEffectOrigin {
/** Whether an effect comes from a skill, a rune, an equipped weapon or a talent. Empty when it is none of them. */
MYTHIC_API FGameplayTag Classify(const UObject *Source);
}

UCLASS()
class MYTHIC_API UMythicEffectContextLibrary : public UBlueprintFunctionLibrary {
    GENERATED_BODY()

public:
    /**
     * Resolves the pawn, controller and player state behind an instigator. A player instigates
     * from their player state and an NPC from its pawn, so a cast that only handles pawns drops every player.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|Combat|Hit")
    static void ResolveInstigator(AActor *Instigator, APawn *&OutPawn, AController *&OutController, APlayerState *&OutPlayerState);

    /** Marks the effect context as a critical hit. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Combat|Hit")
    static void SetCriticalHit(UPARAM(ref) FMythicEffectContextHandle &ContextHandle, bool bInIsCriticalHit) {
        if (auto *Context = ContextHandle.Get()) Context->SetCriticalHit(bInIsCriticalHit);
    }

    /** Set or veto the status on this hit. Explicit choices survive target-specific recalculation. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Combat|Hit")
    static void SetStatusIntent(UPARAM(ref) FMythicEffectContextHandle &ContextHandle,
                                UPARAM(meta = (Categories = "Status.Type")) FGameplayTag StatusType, bool bEnabled) {
        if (auto *Context = ContextHandle.Get()) Context->SetIntent(StatusType, bEnabled);
    }

    /** Returns whether the effect context represents a critical hit. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Combat|Hit")
    static bool GetCriticalHit(const FMythicEffectContextHandle &ContextHandle) {
        const auto *Context = ContextHandle.Get();
        return Context && Context->IsCriticalHit();
    }

    /** Does this hit carry a particular status intent? */
    UFUNCTION(BlueprintPure, Category = "Mythic|Combat|Hit")
    static bool HasStatusIntent(const FMythicEffectContextHandle &ContextHandle, FGameplayTag StatusType) {
        const auto *Context = ContextHandle.Get();
        return Context && Context->HasIntent(StatusType);
    }

    /** Marks the effect context as a dodged hit. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Combat|Hit")
    static void SetDodged(UPARAM(ref) FMythicEffectContextHandle &ContextHandle, bool bInIsDodged) {
        if (auto *Context = ContextHandle.Get()) Context->SetDodged(bInIsDodged);
    }

    /** Returns whether the effect context represents a dodged hit. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Combat|Hit")
    static bool GetDodged(const FMythicEffectContextHandle &ContextHandle) {
        const auto *Context = ContextHandle.Get();
        return Context && Context->IsDodged();
    }

    /** Sets the one-shot MORE multiplier on this hit's damage, applied after the crit multiply. 1 is neutral. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Combat|Hit")
    static void SetBonusDamageMultiplier(FMythicEffectContextHandle Handle, float Multiplier) {
        if (auto *Context = Handle.Get()) Context->SetBonusDamageMultiplier(Multiplier);
    }

    /** Stamps a GAS.Hit.* tag on this hit. Dmg.Delivered / Dmg.Received listeners and the combat text read it. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Combat|Hit")
    static void AddHitTag(FMythicEffectContextHandle Handle, FGameplayTag Tag) {
        if (auto *Context = Handle.Get()) Context->AddHitTag(Tag);
    }

    /** The one-shot MORE multiplier on this hit. 1 when none was set. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Combat|Hit")
    static float GetBonusDamageMultiplier(const FMythicEffectContextHandle &Handle) {
        const auto *Context = Handle.Get();
        return Context ? Context->GetBonusDamageMultiplier() : 1.0f;
    }
};

