// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameplayEffectTypes.h"
#include "GAS/AttributeSets/Shared/MythicStatusMeter.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "MythicAbilitySourceInterface.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Abilities/MythicAbilityWindowTypes.h"
#include "Abilities/MythicAbilityActionTypes.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "World/Entity/MythicEntityId.h"

#include "MythicGameplayEffectContext.generated.h"

class AActor;
class AController;
class APawn;
class APlayerState;
class FArchive;
class UObject;
class UPhysicalMaterial;
class UMythicAttributeSet_Life;
class UGameplayAbility;
class UMythicStatusEffectDefinition;
struct FGameplayEventData;
struct FGameplayEffectCustomExecutionParameters;
namespace MythicMassCombat { struct FAttack; struct FEventTarget; }

struct FMythicTerminalKill {
    TWeakObjectPtr<AActor> Source;
    TWeakObjectPtr<AActor> Victim;
    FMythicEntityId VictimId;
    TWeakObjectPtr<UMythicEntityPresentationComponent> Presentation;
    FMythicEntityPresentationInstance Instance;
    uint64 Activation = 0;
    FGameplayTag NpcFaction;
    FGameplayTag NpcRole;
    FVector Location = FVector::ZeroVector;
    bool bHostile = false;

    static MYTHIC_API FMythicTerminalKill Capture(AActor *Source, AActor *Victim);
    bool MYTHIC_API IsSameVictim(const AActor *Target) const;
};

#define MYTHIC_CONTEXT_BOOL_PROPERTY(PropertyName) \
    protected: \
    UPROPERTY() \
    bool b##PropertyName = false; \
    public: \
    bool Is##PropertyName() const { return b##PropertyName; } \
    void Set##PropertyName(bool bIn##PropertyName) { b##PropertyName = bIn##PropertyName; }

USTRUCT(BlueprintType, Blueprintable)
struct FMythicGameplayEffectContext : public FGameplayEffectContext {
    GENERATED_BODY()

    FMythicGameplayEffectContext()
        : FGameplayEffectContext() {}

    FMythicGameplayEffectContext(AActor *InInstigator, AActor *InEffectCauser)
        : FGameplayEffectContext(InInstigator, InEffectCauser) {}

    static FMythicGameplayEffectContext *ExtractEffectContext(struct FGameplayEffectContextHandle Handle);

    /**
     * Pins the authoritative ASC used as this context's GAS source identity. This is the invariant fallback for a
     * truly actor-less world status whose stack is owned by the GameState ASC; actor hazards own transient source ASCs.
     */
    void SetInstigatorAbilitySystemComponentForStacking(UAbilitySystemComponent *SourceASC) {
        InstigatorAbilitySystemComponent = SourceASC;
    }

    void SetAbilitySource(const IMythicAbilitySourceInterface *InObject, float InSourceLevel);

    const IMythicAbilitySourceInterface *GetAbilitySource() const;
    const UPhysicalMaterial *GetPhysicalMaterial() const;

    UPROPERTY() FGameplayTagContainer HitIntents;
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

    MYTHIC_CONTEXT_BOOL_PROPERTY(Dodged)

    UPROPERTY() FGameplayTag DamageOrigin;
    UPROPERTY() FGuid SourceActivationId;
    UPROPERTY() uint32 ReactionGeneration = 0;

    const FMythicReactionPath &GetReactions() const { return Reactions; }
    void SetReactions(const FMythicReactionPath &Path) {
        Reactions = Path;
        ReactionGeneration = Path.Num();
    }

    UPROPERTY() FName ActionId;
    UPROPERTY() FGuid ActionGroupId;
    UPROPERTY() FGuid ActionOccurrenceId;
    UPROPERTY() FGameplayTagContainer ActionFacets;
    /** Authoritative work budget and snapshot never travel to clients. */
    TSharedPtr<const FMythicAbilityActionSnapshot> ActionSnapshot;

    // A sweep shares its equipment bases. Each target still evaluates its own conditional modifiers.
    TSharedPtr<const TMap<FGameplayAttribute, float>> HitBases;
    bool Evaluate(const FGameplayEffectAttributeCaptureSpec &Capture,
        const FAggregatorEvaluateParameters &Evaluation, float &Value) const;
    bool Evaluate(const FGameplayEffectCustomExecutionParameters &Execution, const FGameplayEffectAttributeCaptureDefinition &Capture,
        const FAggregatorEvaluateParameters &Evaluation, float &Value) const;
    bool ReadSource(UAbilitySystemComponent &Source, const FGameplayAttribute &Attribute,
        const FAggregatorEvaluateParameters &Evaluation, float &Value) const;

    // Authority only. A pooled causer's address can represent a different NPC on the next pulse.
    FMythicEntityId StatusSource;
    FMythicEntityId MassTarget;
    // A kill can retire the entity before a talent measures its facing or chooses a centre.
    const MythicMassCombat::FEventTarget *MassParticipant = nullptr;
    // Only the synchronous application may read the attacker's Mass row.
    const MythicMassCombat::FAttack *MassSource = nullptr;
    // GAS duplicates the source intent for a sweep. Only the target execution settles HitRolls.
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
    // Only a synchronous call on the same ability instance can use this local sequence.
    uint64 HarmSequence = 0;
    const FMythicTerminalKill *GetTerminalKill(const FGameplayEventData &Event) const { return TerminalKillEvent == &Event ? TerminalKill : nullptr; }

protected:
    UPROPERTY()
    float ShieldAbsorbed = 0.0f;

public:
    // How much of this hit the target's shield ate. The on-hit chain adds it back so a fully absorbed hit
    // still counts as a hit.
    float GetShieldAbsorbed() const { return ShieldAbsorbed; }
    void SetShieldAbsorbed(float InShieldAbsorbed) { ShieldAbsorbed = InShieldAbsorbed; }

protected:
    UPROPERTY()
    float BonusDamageMultiplier = 1.0f;

    UPROPERTY()
    FGameplayTagContainer HitTags;

public:
    // A rune's one-shot MORE multiplier on this hit. The execution applies it after the crit multiply and outside
    // the compose buckets, so it never rides a diminishing curve or the More stack cap.
    float GetBonusDamageMultiplier() const { return BonusDamageMultiplier; }
    void SetBonusDamageMultiplier(float Multiplier) { BonusDamageMultiplier = Multiplier; }

    // GAS.Hit.* tags this hit carries into the Dmg.Delivered / Dmg.Received payloads and the combat text.
    void AddHitTag(const FGameplayTag &Tag) { HitTags.AddTag(Tag); }
    const FGameplayTagContainer &GetHitTags() const { return HitTags; }

    static constexpr uint32 TriggerClauseNetBits = 5;
    // The wire width caps how many Triggers an ability can name.
    static constexpr uint8 MaxTriggerClause = (1u << TriggerClauseNetBits) - 1;

    /**
     * True when both contexts come from the same ability and the same source object, so an event raised by one
     * counts as "from this source" for the other. A missing source object never matches: two unattributed effects
     * are not one source.
     */
    static bool IsSameSource(const FGameplayEffectContext &A, const FGameplayEffectContext &B);

    /**
     * Records the event this effect answers and the trigger clause that fired, as a 1-based index into this
     * context's ability Triggers (0 for none). Call after the ability and source object are set: a cause from the
     * same source stores nothing more, so only a cross-source cause pays for two object references.
     */
    void SetCause(const FGameplayEffectContext &Cause, uint8 InTriggerClause);
    bool HasCause() const { return bHasCause; }
    FGameplayTag GetCauseOrigin() const { return CauseOrigin; }
    uint8 GetTriggerClause() const { return TriggerClause; }
    bool IsCauseSameSource() const { return bCauseSameSource; }
    const UGameplayAbility *GetCauseAbility() const;
    const UObject *GetCauseSourceObject() const;

    // The status this effect belongs to. It sits apart from the source object so a status keeps the source that
    // applied it, and a kill by the status still counts as that source's.
    const UMythicStatusEffectDefinition *GetStatusDefinition() const;
    void SetStatusDefinition(const UMythicStatusEffectDefinition *InStatusDefinition);

protected:
    UPROPERTY()
    FGameplayTag CauseOrigin;

    UPROPERTY()
    uint8 TriggerClause = 0;

    UPROPERTY()
    bool bHasCause = false;

    UPROPERTY()
    bool bCauseSameSource = false;

    // Empty for a same-source cause; the getters then answer with this context's own ability and source object.
    UPROPERTY()
    TWeakObjectPtr<const UGameplayAbility> CauseAbility;

    UPROPERTY()
    TWeakObjectPtr<const UObject> CauseSourceObject;

    UPROPERTY()
    TWeakObjectPtr<const UMythicStatusEffectDefinition> StatusDefinition;

public:
    virtual FGameplayEffectContext *Duplicate() const override {
        FMythicGameplayEffectContext *NewContext = new FMythicGameplayEffectContext();
        *NewContext = *this;
        NewContext->MassParticipant = nullptr;
        NewContext->MassSource = nullptr;
        NewContext->MassTarget.Reset();
        NewContext->PendingBuildups.Reset();
        NewContext->TerminalKill = nullptr;
        NewContext->TerminalKillEvent = nullptr;
        if (GetHitResult()) {
            NewContext->AddHitResult(*GetHitResult(), true);
        }
        return NewContext;
    }

    virtual UScriptStruct *GetScriptStruct() const override {
        return StaticStruct();
    }

    virtual bool NetSerialize(FArchive &Ar, class UPackageMap *Map, bool &bOutSuccess) override;

protected:
    UPROPERTY()
    TWeakObjectPtr<const UObject> AbilitySourceObject;

private:
    const float *FindHitBase(const FGameplayEffectAttributeCaptureDefinition &Capture) const;

    friend class UMythicAttributeSet_Life;
    friend struct FMythicGameplayEffectContextIrisWire;
    // Only the depth is public. The path contains private identities and gear.
    FMythicReactionPath Reactions;
    const FMythicTerminalKill *TerminalKill = nullptr;
    const FGameplayEventData *TerminalKillEvent = nullptr;
};

template <>
struct TStructOpsTypeTraits<FMythicGameplayEffectContext> : TStructOpsTypeTraitsBase2<FMythicGameplayEffectContext> {
    enum {
        WithNetSerializer = true,
        WithCopy = true
    };
};

namespace MythicEffectOrigin {
/**
 * The one rule for which kind of source an effect comes from. Ability may be an instance or its CDO: only its class
 * is read, so both give the same answer.
 */
MYTHIC_API FGameplayTag Classify(const UGameplayAbility *Ability, const UObject *Source);
}

UCLASS()
class MYTHIC_API UMythicGameplayEffectContextLibrary : public UBlueprintFunctionLibrary {
    GENERATED_BODY()

public:
    /**
     * Resolves the pawn, controller and player state behind whatever GAS names as an instigator. A player
     * instigates from their PlayerState because that owns their ASC, an NPC from its pawn, so a cast chain
     * that only handles pawns and controllers silently drops every player.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|GAS|GameplayEffectContext")
    static void ResolveInstigator(AActor *Instigator, APawn *&OutPawn, AController *&OutController, APlayerState *&OutPlayerState);

    /** Marks the effect context as a critical hit. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|GAS|GameplayEffectContext")
    static void SetCriticalHit(UPARAM(ref) FGameplayEffectContextHandle &ContextHandle, bool bInIsCriticalHit) {
        if (ContextHandle.IsValid()) {
            auto MythicContext = static_cast<FMythicGameplayEffectContext *>(ContextHandle.Get());
            if (MythicContext) {
                MythicContext->SetCriticalHit(bInIsCriticalHit);
            }
        }
    }

    /** Set or veto the status on this hit. Explicit choices survive target-specific recalculation. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|GAS|GameplayEffectContext")
    static void SetStatusIntent(UPARAM(ref) FGameplayEffectContextHandle &ContextHandle,
                                UPARAM(meta = (Categories = "Status.Type")) FGameplayTag StatusType, bool bEnabled) {
        if (auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(ContextHandle)) {
            Context->SetIntent(StatusType, bEnabled);
        }
    }

    /** Returns whether the effect context represents a critical hit. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|GAS|GameplayEffectContext")
    static bool GetCriticalHit(const FGameplayEffectContextHandle &ContextHandle) {
        if (ContextHandle.IsValid()) {
            auto MythicContext = static_cast<const FMythicGameplayEffectContext *>(ContextHandle.Get());
            if (MythicContext) {
                return MythicContext->IsCriticalHit();
            }
        }
        return false;
    }

    /** Does this hit carry a particular status intent? */
    UFUNCTION(BlueprintPure, Category = "Mythic|GAS|GameplayEffectContext")
    static bool HasStatusIntent(const FGameplayEffectContextHandle &ContextHandle, FGameplayTag StatusType) {
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(ContextHandle);
        return Context && Context->HasIntent(StatusType);
    }

    /** Marks the effect context as a dodged hit. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|GAS|GameplayEffectContext")
    static void SetDodged(UPARAM(ref) FGameplayEffectContextHandle &ContextHandle, bool bInIsDodged) {
        if (ContextHandle.IsValid()) {
            auto MythicContext = static_cast<FMythicGameplayEffectContext *>(ContextHandle.Get());
            if (MythicContext) {
                MythicContext->SetDodged(bInIsDodged);
            }
        }
    }

    /** Returns whether the effect context represents a dodged hit. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|GAS|GameplayEffectContext")
    static bool GetDodged(const FGameplayEffectContextHandle &ContextHandle) {
        if (ContextHandle.IsValid()) {
            auto MythicContext = static_cast<const FMythicGameplayEffectContext *>(ContextHandle.Get());
            if (MythicContext) {
                return MythicContext->IsDodged();
            }
        }
        return false;
    }

    /** Sets the one-shot MORE multiplier on this hit's damage, applied after the crit multiply. 1 is neutral. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|GAS|GameplayEffectContext")
    static void SetBonusDamageMultiplier(FGameplayEffectContextHandle Handle, float Multiplier) {
        if (FMythicGameplayEffectContext *MythicContext = FMythicGameplayEffectContext::ExtractEffectContext(Handle)) {
            MythicContext->SetBonusDamageMultiplier(Multiplier);
        }
    }

    /** Stamps a GAS.Hit.* tag on this hit. Dmg.Delivered / Dmg.Received listeners and the combat text read it. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|GAS|GameplayEffectContext")
    static void AddHitTag(FGameplayEffectContextHandle Handle, FGameplayTag Tag) {
        if (FMythicGameplayEffectContext *MythicContext = FMythicGameplayEffectContext::ExtractEffectContext(Handle)) {
            MythicContext->AddHitTag(Tag);
        }
    }

    /** The one-shot MORE multiplier on this hit. 1 when none was set or the context is not a Mythic one. */
    UFUNCTION(BlueprintPure, Category = "Mythic|GAS|GameplayEffectContext")
    static float GetBonusDamageMultiplier(const FGameplayEffectContextHandle &Handle) {
        if (const FMythicGameplayEffectContext *MythicContext = FMythicGameplayEffectContext::ExtractEffectContext(Handle)) {
            return MythicContext->GetBonusDamageMultiplier();
        }
        return 1.0f;
    }
};

#undef MYTHIC_CONTEXT_BOOL_SETTER
#undef MYTHIC_CONTEXT_BOOL_PROPERTY
