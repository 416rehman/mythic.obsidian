
#pragma once

#include "CoreMinimal.h"
#include "GAS/AttributeSets/Shared/MythicStatusMeter.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "AttributeSet.h"
#include "GameplayEffectTypes.h"
#include "GameplayEffectAttributeCaptureDefinition.h"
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

class UGameplayEffect;
class UAbilitySystemComponent;
class UMythicAbilitySystemComponent;
class FMythicVitalSchedule;
struct FMythicCombatQueryHit;
struct FMythicStatusReaction;
struct FMythicStatusSpill;
struct FMythicStrikeStats;
namespace MythicMassCombat { struct FAttack; }
class UMythicGameplayAbility;
class UMythicStatusEffectDefinition;
struct FStreamableHandle;
enum class EMythicStatusControlOperation : uint8;

/** The registry resolves each on-hit definition once. Both executions walk these same rows. */
struct FMythicStatusProc {
    FGameplayTag Type;
    EMythicStatusMeter Meter = EMythicStatusMeter::None;
    FGameplayEffectAttributeCaptureDefinition Chance;
    FGameplayEffectAttributeCaptureDefinition Resistance;
    uint32 RollId = 0;
};

class UNiagaraSystem;
class USoundBase;
class UCameraShakeBase;
class UForceFeedbackEffect;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicStatusBurst {
    GENERATED_BODY()

    /** One-shot Niagara system at contact. Leave empty for audio and controller feedback only. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Status")
    TSoftObjectPtr<UNiagaraSystem> Particles;

    /** Sound at contact. Leave empty for a silent status. Its attenuation asset controls audibility. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Status")
    TSoftObjectPtr<USoundBase> Sound;

    /** Camera shake on the affected player, or on nearby players when Outer Radius is positive. Leave empty for none. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera")
    TSoftClassPtr<UCameraShakeBase> Shake;

    /** Strength before the player's accessibility setting. Zero disables shake and one uses the authored strength. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera", meta = (ClampMin = "0"))
    float ShakeScale = 1.f;

    /** Full shake radius in cm, from zero to Outer Radius. Raising this puts more viewers inside the strongest area. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera", meta = (ClampMin = "0", Units = "cm"))
    float InnerRadius = 0.f;

    /** End of shake in cm. Zero limits shake to the affected player. Raise it for larger area impacts. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera", meta = (ClampMin = "0", Units = "cm"))
    float OuterRadius = 0.f;

    /** Fade between the two radii. Zero holds full strength and one fades linearly. Higher values fade faster. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera", meta = (ClampMin = "0"))
    float Falloff = 1.f;

    /** Vibration for the affected player's controller. Leave empty to skip vibration. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Controller")
    TSoftObjectPtr<UForceFeedbackEffect> Rumble;

    /** Send vibration to the player who caused the status instead of the player receiving it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Controller")
    bool bRumbleFromSource = false;

    /** Visibility range in cm. Zero uses the world's FX distance. Raising this sends the burst to more viewers. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Status", meta = (ClampMin = "0", Units = "cm"))
    float ViewDistance = 0.f;
};

UCLASS(BlueprintType)
class MYTHIC_API UMythicStatusEffectLibrary : public UMythicDataAsset {
    GENERATED_BODY()

public:
    /** Every canonical status definition the game can apply and expose to UI or tools. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Status")
    TArray<TObjectPtr<UMythicStatusEffectDefinition>> Statuses;

    /** World feedback keyed by the onset or reaction cue on each status. Several statuses may share one burst. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Status", meta = (Categories = "GameplayCue"))
    TMap<FGameplayTag, FMythicStatusBurst> Bursts;
};

/** Loaded once for players and NPCs. The two rate contributions come from the same effect that GAS applies. */
USTRUCT()
struct FMythicMappedSurvivalStatus {
    GENERATED_BODY()

    UPROPERTY()
    TSubclassOf<UGameplayEffect> Effect;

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
    static TConstArrayView<FMythicStatusProc> OnHitFor(const UAbilitySystemComponent *ASC);
    static void AppendCaptures(TArray<FGameplayEffectAttributeCaptureDefinition> &Out,
                               EGameplayEffectAttributeCaptureSource Side);
    static TConstArrayView<FGameplayAttribute> ProcAttributes(EGameplayEffectAttributeCaptureSource Side);
    static TConstArrayView<FGameplayAttribute> ScalingAttributes();

    /** Returns the canonical definition for a Status.Type.* tag, or null when the tag is not authored. */
    UFUNCTION(BlueprintPure, Category = "Status")
    UMythicStatusEffectDefinition *FindStatus(FGameplayTag StatusType) const;

    UMythicStatusEffectDefinition *FindStatusByMeter(EMythicStatusMeter Meter) const;
    bool PaysDamageDirectly(const UGameplayEffect *Effect) const;

    /** Returns every canonical authored status for deterministic UI and tooling enumeration. */
    UFUNCTION(BlueprintPure, Category = "Status")
    TArray<UMythicStatusEffectDefinition *> GetAllStatuses() const;

    /** Applies a canonical status directly to a target, bypassing buildup while retaining cues and reactions. */
    UFUNCTION(BlueprintCallable, Category = "Status", meta = (DefaultToSelf = "Instigator"))
    static bool ApplyStatusToActor(AActor *Target, FGameplayTag StatusType, AActor *Instigator, float DurationOverride = 0);

    /** Native reactive producers retain activation/depth without changing the existing Blueprint call surface. */
    static bool ApplyStatusToActorWithContext(AActor *Target, FGameplayTag StatusType, AActor *Instigator, float DurationOverride,
                                              const FGameplayEffectContextHandle &SourceContext, const UMythicGameplayAbility *Ability = nullptr,
                                              const MythicCombat::FHitRollKey &RollKey = {});

    /** Reuse an existing source component. Only a world effect with no instigator can use the game state's component. */
    static UAbilitySystemComponent *ResolveStatusEffectSourceASC(AActor *Instigator, UAbilitySystemComponent *TargetASC);

    static float GetStatusResistance(const AActor *Target, FGameplayTag Status);
    static bool ApplyFromMass(AActor &Target, const MythicMassCombat::FAttack &Source, FGameplayTag Status, float Duration,
                              const MythicCombat::FHitRollKey &Key, float ResistRoll);

    /** Applies an already-resolved status to an ASC. Returns false when the status has no effect authored. */
    static bool ApplyStatusEffect(UAbilitySystemComponent *TargetASC, const UMythicStatusEffectDefinition *Definition, AActor *Instigator,
                                  AActor *Causer, float DurationOverride = 0, const FGameplayEffectContextHandle &SourceContext = {},
                                  const UMythicGameplayAbility *Ability = nullptr,
                                  const MythicCombat::FHitRollKey &RollKey = {}, float ExposureLevel = 0.f,
                                  const MythicMassCombat::FAttack *MassSource = nullptr);

    static bool ApplyWorldExposure(const FMythicCombatQueryHit &Target, const UMythicStatusEffectDefinition *Definition,
                                   AActor &Causer, float Severity, float Duration);

    static bool ApplyWorldExposure(UAbilitySystemComponent &Target, const UMythicStatusEffectDefinition *Definition,
                                   AActor &Causer, float Severity, float Duration);

    static bool RemoveMatching(UAbilitySystemComponent &System, TFunctionRef<bool(const FGameplayEffectSpec &)> Matches);
    static void RemoveGrantedStatuses(UAbilitySystemComponent &System, FGameplayTag Tag);
    static bool ClearCapturedGroups(UMythicAbilitySystemComponent &ASC);
    static bool CaptureGroups(const UMythicAbilitySystemComponent &ASC, double Now, TArray<FMythicStatusSpill> &Groups);
    bool ResumeGroup(UMythicAbilitySystemComponent &ASC, const FMythicStatusSpill &Group, double Remaining, double Delay) const;

    /** A captured action can supply the stats after the source actor leaves. */
    static bool ComposeMagnitudes(FGameplayEffectSpec &Spec, const FGameplayEffectSpec *Previous,
                                  const FGameplayEffectContextHandle &SourceContext, float DurationOverride,
                                  const AActor *Instigator, const FMythicStrikeStats *MassStats = nullptr);

    static void RefreshSource(const FGameplayEffectSpec &Spec, const UWorld &World);

    static void VisitStatusEvents(const UMythicStatusEffectDefinition &Status, const FMythicStatusReaction *Reaction,
        TFunctionRef<void(FGameplayTag Event, FGameplayTag Cue, float Magnitude)> Emit);

    const FMythicStatusBurst *FindBurst(FGameplayTag Tag) const { return Library ? Library->Bursts.Find(Tag) : nullptr; }

    static void PlayStatusCue(UAbilitySystemComponent *TargetASC, const FGameplayTag &CueTag);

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
    static float ResolveApplierMultiplier(const AActor *Instigator, const FGameplayAttribute &Attribute, const FGameplayEffectContextHandle& SourceContext = {});

    static float ResolveApplierBonus(const AActor *Instigator, const FGameplayAttribute &Attribute, const FGameplayEffectContextHandle& SourceContext = {});

    /**
     * How much the applier's Power lifts a status's base damage, through the same authored contribution a weapon
     * roll rides. Returns 1.0 for a source with no Power (a trap, a hazard, a scripted tick), so those still deal
     * their authored band. This is what keeps a damage-over-time build's ticks scaling with the character instead
     * of dealing the same few points at level 200.
     */
    static float ResolveApplierPowerMultiplier(const AActor *Instigator, const FGameplayEffectContextHandle& SourceContext = {});

    /**
     * The combined strength of every active control-status handle of one kind on a target. Each handle carries the
     * exact multiplicative aggregate snapshotted from all of its application rolls. Reductions (Slow, Weaken) are
     * floored so they can never reach a full stop; bonuses (Terrify) multiply upward. When no authored aggregate is
     * present, the pre-band constant is used once. Returns 1.0 when the target carries no status of this kind.
     */
    static float GetControlReductionMultiplier(const UAbilitySystemComponent *TargetASC, FGameplayTag StateTag, float FallbackMagnitude);
    static float GetControlBonusMultiplier(const UAbilitySystemComponent *TargetASC, FGameplayTag StateTag, float FallbackMagnitude);

    // Shared by both: the applier's raw stat value, or a sentinel when there is no stat to read.
    static bool TryReadApplierStat(const AActor *Instigator, const FGameplayAttribute &Attribute, float &OutRaw, const FGameplayEffectContextHandle& SourceContext = {});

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
    enum class EStatusDelivery : uint8 { Engine, DirectPulse, TimedPulse, TimedTags };
    TMap<FObjectKey, EStatusDelivery> StatusDelivery;
    static EStatusDelivery Classify(const UGameplayEffect &Effect);
    static bool ObservesApplication(const UAbilitySystemComponent &Target, const UAbilitySystemComponent *Source);
    TSharedPtr<FMythicVitalSchedule> StatusClock(UMythicAbilitySystemComponent &System, const FGameplayEffectSpec &Spec) const;

    static bool PrepareStatusPeriod(FGameplayEffectSpec &Spec, UAbilitySystemComponent &Target, float &Period);

    bool bIndexed = false;

    UPROPERTY(Transient)
    TObjectPtr<UMythicStatusEffectLibrary> Library;

    UPROPERTY(Transient)
    TMap<FGameplayTag, TObjectPtr<UMythicStatusEffectDefinition>> StatusByType;

    UPROPERTY(Transient)
    TObjectPtr<UMythicStatusEffectDefinition> StatusByMeter[static_cast<int32>(EMythicStatusMeter::None)] = {};

    TSharedPtr<FStreamableHandle> StatusPresentation;
};
