
#pragma once

#include "CoreMinimal.h"
#include "GAS/Life/MythicStatusMeter.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "Stats/MythicStat.h"
#include "GAS/MythicEffectContext.h"
#include "GameplayTagContainer.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "Itemization/MythicDataAsset.h"
#include "NativeGameplayTags.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "UObject/ObjectKey.h"
#include "MythicStatusRegistry.generated.h"

// Magnitudes an authored status effect reads so the same effect can carry a different number per application.
MYTHIC_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GAS_SETBYCALLER_STATUS_DAMAGE);
MYTHIC_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GAS_SETBYCALLER_STATUS_DURATION);
MYTHIC_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE);

class UMythicEffect;
class UMythicCombatComponent;
class FMythicVitalSchedule;
struct FMythicCombatQueryHit;
struct FMythicEffectSpec;
struct FMythicStatusReaction;
struct FMythicStatusSpill;
struct FMythicStrikeStats;
namespace MythicMassCombat { struct FAttack; }
class UMythicStatusEffectDefinition;
struct FStreamableHandle;
enum class EMythicStatusControlOperation : uint8;

/** The registry resolves each on-hit definition once. Both executions walk these same rows. */
struct FMythicStatusProc {
    FGameplayTag Type;
    EMythicStatusMeter Meter = EMythicStatusMeter::None;
    FMythicStat Chance;
    FMythicStat Resistance;
    uint32 RollId = 0;
};

/** Every stat the status library names, so a new status needs no code to be read. */
struct FMythicStatusStats {
    /** Read from the attacker: how likely a hit is to build each status up. */
    TArray<FMythicStat> Chances;
    /** Read from the target. */
    TArray<FMythicStat> Resistances;
    /** Read from the attacker: how strong, how long and how controlling each status is. */
    TArray<FMythicStat> Scaling;
};

UCLASS(BlueprintType)
class MYTHIC_API UMythicStatusEffectLibrary : public UMythicDataAsset {
    GENERATED_BODY()

public:
    /** Every status the game can apply and show. A status missing here never lands on anyone. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Status")
    TArray<TObjectPtr<UMythicStatusEffectDefinition>> Statuses;
};

/** Loaded once for players and NPCs. The two rates come from the effect itself. */
USTRUCT()
struct FMythicMappedSurvivalStatus {
    GENERATED_BODY()

    UPROPERTY()
    TSubclassOf<UMythicEffect> Effect;

    FText Name;
    FGameplayTag TermTag;
    float HealthRegen = 0.f;
    float StaminaRegen = 0.f;
    uint8 Bit = 0;
};

UCLASS()
class MYTHIC_API UMythicStatusRegistry : public UGameInstanceSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;
    TConstArrayView<FMythicMappedSurvivalStatus> GetSurvivalEffects() const { return SurvivalEffects; }
    TConstArrayView<FMythicStatusProc> GetOnHit() const { EnsureIndexed(); return OnHit; }
    static TConstArrayView<FMythicStatusProc> OnHitFor(const UMythicCombatComponent *ASC);
    /** The first call loads the status library, so it has to come from the game thread. */
    static const FMythicStatusStats &GetStats();

    /** Returns the canonical definition for a Status.Type.* tag, or null when the tag is not authored. */
    UFUNCTION(BlueprintPure, Category = "Status")
    UMythicStatusEffectDefinition *FindStatus(FGameplayTag StatusType) const;

    UMythicStatusEffectDefinition *FindStatusByMeter(EMythicStatusMeter Meter) const;

    /** Returns every canonical authored status for deterministic UI and tooling enumeration. */
    UFUNCTION(BlueprintPure, Category = "Status")
    TArray<UMythicStatusEffectDefinition *> GetAllStatuses() const;

    /** Applies a canonical status directly to a target, bypassing buildup while retaining cues and reactions. */
    UFUNCTION(BlueprintCallable, Category = "Status", meta = (DefaultToSelf = "Instigator"))
    static bool ApplyStatusToActor(AActor *Target, FGameplayTag StatusType, AActor *Instigator, float DurationOverride = 0);

    /** Native reactive producers retain activation/depth without changing the existing Blueprint call surface. */
    static bool ApplyStatusToActorWithContext(AActor *Target, FGameplayTag StatusType, AActor *Instigator, float DurationOverride,
                                              const FMythicEffectContextHandle &SourceContext,
                                              const MythicCombat::FHitRollKey &RollKey = {});

    static float GetStatusResistance(const AActor *Target, FGameplayTag Status);
    static bool ApplyFromMass(AActor &Target, const MythicMassCombat::FAttack &Source, FGameplayTag Status, float Duration,
                              const MythicCombat::FHitRollKey &Key, float ResistRoll);

    /** Applies an already-resolved status to an ASC. Returns false when the status has no effect authored. */
    static bool ApplyStatusEffect(UMythicCombatComponent *TargetASC, const UMythicStatusEffectDefinition *Definition, AActor *Instigator,
                                  AActor *Causer, float DurationOverride = 0, const FMythicEffectContextHandle &SourceContext = {},
                                  const MythicCombat::FHitRollKey &RollKey = {}, float ExposureLevel = 0.f,
                                  const MythicMassCombat::FAttack *MassSource = nullptr);

    static bool ApplyWorldExposure(UWorld &World, const FMythicCombatQueryHit &Target, const UMythicStatusEffectDefinition *Definition,
                                   float Severity, float Duration);

    static bool RemoveMatching(UMythicCombatComponent &System, TFunctionRef<bool(const FMythicEffectSpec &)> Matches);
    static void RemoveGrantedStatuses(UMythicCombatComponent &System, FGameplayTag Tag);
    static bool ClearCapturedGroups(UMythicCombatComponent &ASC);
    static bool CaptureGroups(UMythicCombatComponent &ASC, double Now, TArray<FMythicStatusSpill> &Groups);
    bool ResumeGroup(UMythicCombatComponent &ASC, const FMythicStatusSpill &Group, double Remaining, double Delay) const;

    /** A captured action can supply the stats after the source actor leaves. */
    static bool ComposeMagnitudes(FMythicEffectSpec &Spec, const FMythicEffectSpec *Previous,
                                  const FMythicEffectContextHandle &SourceContext, float DurationOverride,
                                  const AActor *Instigator, const FMythicStrikeStats *MassStats = nullptr);

    static void RefreshSource(const FMythicEffectSpec &Spec, const UWorld &World);

    static void VisitStatusEvents(const UMythicStatusEffectDefinition &Status, const FMythicStatusReaction *Reaction,
        TFunctionRef<void(FGameplayTag Event, FGameplayTag Cue, float Magnitude)> Emit);

    static void PlayStatusCue(UMythicCombatComponent *TargetASC, const FGameplayTag &CueTag);

    /**
      * Whether this application is the one that should teach the player what the status is. True only for a player
      * meeting it for the first time, and only when there is something authored to read.
      */
    static bool ShouldTeachStatus(bool bTargetIsPlayer, bool bAlreadyKnown, bool bHasDescription);

    /**
     * What the applier's gear scales a status by, after its diminishing curve. Returns 1.0 - no change - when the
     * status names no stat, when there is no applier, or when the applier has no ability system.
     *
     * Two flavours because the project runs two stat conventions and the name picks which: a *Multiplier stat is
     * 1.0-based and read bare, a Bonus* stat is 0.0-based and read as (1 + x). Passing one to the other is off by
     * exactly one, in a direction nothing would catch.
     */
    static float ResolveApplierMultiplier(const AActor *Instigator, const FMythicStat &Attribute, const FMythicEffectContextHandle& SourceContext = {});

    static float ResolveApplierBonus(const AActor *Instigator, const FMythicStat &Attribute, const FMythicEffectContextHandle& SourceContext = {});

    /**
     * How much the applier's Power lifts a status's base damage, through the same authored contribution a weapon
     * roll rides. Returns 1.0 for a source with no Power (a trap, a hazard, a scripted tick), so those still deal
     * their authored band. This is what keeps a damage-over-time build's ticks scaling with the character instead
     * of dealing the same few points at level 200.
     */
    static float ResolveApplierPowerMultiplier(const AActor *Instigator, const FMythicEffectContextHandle& SourceContext = {});

    /**
     * The combined strength of every active control status of one kind on a target. Each one carries the
     * exact multiplicative aggregate snapshotted from all of its application rolls. Reductions (Slow, Weaken) are
     * floored so they can never reach a full stop; bonuses (Terrify) multiply upward. When no authored aggregate is
     * present, the pre-band constant is used once. Returns 1.0 when the target carries no status of this kind.
     */
    static float GetControlReductionMultiplier(const UMythicCombatComponent *TargetASC, FGameplayTag StateTag, float FallbackMagnitude);
    static float GetControlBonusMultiplier(const UMythicCombatComponent *TargetASC, FGameplayTag StateTag, float FallbackMagnitude);

    // Shared by both: the applier's raw stat value, or a sentinel when there is no stat to read.
    static bool TryReadApplierStat(const AActor *Instigator, const FMythicStat &Attribute, float &OutRaw, const FMythicEffectContextHandle& SourceContext = {});

    /**
     * The status's own band, or the global baseline when it authors none, scaled by everything the applier brings.
     * A status with no authored band is playable before it is tuned rather than silently dealing nothing.
     */
    static float RollMagnitudeOrBase(const FRollDefinition &Range, float BaseWhenUnauthored, float Scale, float Roll01);

    /**
     * Adds one rolled stack to the snapshotted aggregate tick magnitude. Once the authored cap is reached,
     * reapplication preserves the aggregate so refreshing duration cannot reroll or rewrite existing stacks.
     */
    static float ResolveStackedDamageMagnitude(float ExistingAggregate, float NewStackRoll,
                                               int32 ExistingStackCount, int32 StackLimit);

    /**
     * Folds one rolled control stack into its equivalent aggregate fraction. This snapshots every roll, so UE's
     * newest-spec stack replacement cannot make earlier Slow/Weaken/Terrify applications drift with the newest roll.
     */
    static float ResolveStackedControlMagnitude(float ExistingAggregate, float NewStackRoll,
                                                int32 ExistingStackCount, int32 StackLimit,
                                                EMythicStatusControlOperation Operation);

    // Rolls a range, scales it by the applier's multiplier, and never returns a negative.
    static float RollScaledMagnitude(const FRollDefinition &Range, int32 Level, float SourceMultiplier, float Roll01);

private:
    void EnsureIndexed() const { if (!bIndexed) { const_cast<UMythicStatusRegistry *>(this)->BuildIndex(); } }
    void BuildIndex();
    void IndexSurvivalEffects();

    UPROPERTY(Transient)
    TArray<FMythicMappedSurvivalStatus> SurvivalEffects;
    TArray<FMythicStatusProc> OnHit;
    /** Every effect a status can put on a player, with the tags they need to receive it. */
    TMap<FObjectKey, FGameplayTagQuery> Recipients;

    bool bIndexed = false;

    UPROPERTY(Transient)
    TObjectPtr<UMythicStatusEffectLibrary> Library;

    UPROPERTY(Transient)
    TMap<FGameplayTag, TObjectPtr<UMythicStatusEffectDefinition>> StatusByType;

    UPROPERTY(Transient)
    TObjectPtr<UMythicStatusEffectDefinition> StatusByMeter[static_cast<int32>(EMythicStatusMeter::None)] = {};

    TSharedPtr<FStreamableHandle> StatusIcons;
};
