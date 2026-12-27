#pragma once

#include "Engine/CurveTable.h"
#include "GAS/MythicEffectContext.h"
#include "MassAbilityEffect.h"
#include "Stats/MythicStat.h"
#include "MythicEffect.generated.h"

struct FMythicEffectModifier;
namespace UE::MassAbilities { struct FModifierCalculation; }

/** A number that can grow with level. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicScaledValue {
    GENERATED_BODY()

    FMythicScaledValue() = default;
    FMythicScaledValue(float Number) : Value(Number) {}

    /** The amount at every level, or the factor for the curve when one is chosen. Raising it raises every level alike. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Value")
    float Value = 0.f;

    /** Optional row that multiplies Value by its height at the level. Leave it empty to use the same number at every level. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Value")
    FCurveTableRowHandle Curve;

    float GetValueAtLevel(float Level) const;
    bool operator==(const FMythicScaledValue &) const = default;
};

/** Works out an amount from the stats of the character who carries the effect. */
UCLASS(Abstract, Blueprintable)
class MYTHIC_API UMythicStatCalculation : public UObject {
    GENERATED_BODY()

public:
    /** Turns the calculation for this modifier into plain numbers and adds the stats it reads to Keys. False when it cannot serve it. */
    virtual bool Bind(const FMythicEffectModifier &Mod, TArray<FMythicStat> &Keys, UE::MassAbilities::FModifierCalculation &Out) const {
        return false;
    }
};

UENUM(BlueprintType)
enum class EMythicEffectAmountSource : uint8 {
    Number UMETA(ToolTip = "The number written here"),
    Supplied UMETA(DisplayName = "Supplied by the Source", ToolTip = "Whoever applies the effect gives the amount under a tag"),
    Calculated UMETA(DisplayName = "From Other Stats", ToolTip = "A calculation reads it from the character's other stats")
};

/** One amount in an effect and where it comes from. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEffectAmount {
    GENERATED_BODY()

    FMythicEffectAmount() = default;
    FMythicEffectAmount(float Number) : Number(Number) {}
    static FMythicEffectAmount SuppliedBy(FGameplayTag Tag);
    static FMythicEffectAmount CalculatedBy(TSubclassOf<UMythicStatCalculation> Class);

    /** Where the amount comes from: a number here, the skill or item applying the effect, or the character's other stats. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Amount")
    EMythicEffectAmountSource Source = EMythicEffectAmountSource::Number;

    /** The amount, in the units of the stat it changes or in seconds for a duration. A curve can make it grow with level. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Amount",
        meta = (EditCondition = "Source == EMythicEffectAmountSource::Number", EditConditionHides))
    FMythicScaledValue Number;

    /** The tag under which the applying skill, rune, item or status gives this amount. Without it the effect is refused. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Amount",
        meta = (Categories = "SetByCaller", EditCondition = "Source == EMythicEffectAmountSource::Supplied", EditConditionHides))
    FGameplayTag Tag;

    /** Reads other stats of the same character and works out the amount again whenever one of them changes. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Amount",
        meta = (EditCondition = "Source == EMythicEffectAmountSource::Calculated", EditConditionHides))
    TSubclassOf<UMythicStatCalculation> Calculation;

    /** The tag it needs from the source. Empty when it needs none. */
    FGameplayTag GetSuppliedTag() const { return Source == EMythicEffectAmountSource::Supplied ? Tag : FGameplayTag{}; }
    /** False unless the number is written here. */
    bool ReadNumber(float Level, float &Out) const;
    bool operator==(const FMythicEffectAmount &) const = default;
};

/** One stat an effect changes. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEffectModifier {
    GENERATED_BODY()

    /** The stat to change. Healing and Nourishment Change restore health and food instead of changing a number that stays. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Modifier")
    FMythicStat Stat;

    /** How the amount joins the stat. Additions come before multipliers, and a replacement ignores every other change. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Modifier")
    EMassAbilityOperation Operation = EMassAbilityOperation::AddBase;

    /** How much to change it by, per stack. Multipliers are neutral at 1 and additions at 0. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Modifier")
    FMythicEffectAmount Amount;
};

UENUM(BlueprintType)
enum class EMythicEffectDamage : uint8 {
    None UMETA(ToolTip = "Deals no damage"),
    Fixed UMETA(ToolTip = "Deals the amount its source gives, such as a fall. Only the target's own reductions change it"),
    Status UMETA(DisplayName = "Status Tick", ToolTip = "Every pulse deals the damage the status rolled when it was applied")
};

/**
 * What happens to a character for a moment, for a while, or until its source takes it back: stat changes, tags, healing,
 * food and damage over time. Skills, runes, statuses, items and hazards all point at these.
 */
UCLASS(Blueprintable, BlueprintType)
class MYTHIC_API UMythicEffect : public UObject {
    GENERATED_BODY()

public:
    /** Instant changes happen once. Timed ones end by themselves. Infinite ones stay until their source removes them. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Time")
    EMassEffectLifetime Lifetime = EMassEffectLifetime::Instant;

    /** Seconds until it ends. Longer keeps its stats and tags on the character for more of a fight. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Time",
        meta = (EditCondition = "Lifetime == EMassEffectLifetime::Timed", EditConditionHides))
    FMythicEffectAmount Duration;

    /** Seconds between pulses of healing, food or damage. Lower pulses more often for more in total. Zero never pulses. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Time",
        meta = (ClampMin = "0", Units = "s", EditCondition = "Lifetime != EMassEffectLifetime::Instant", EditConditionHides))
    float Period = 0.f;

    /** On, the first pulse comes at once. Off, it comes one full period after the effect starts. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Time", meta = (EditCondition = "Period > 0", EditConditionHides))
    bool bPulseOnStart = false;

    /** After a pause, keep the old rhythm, wait one full period, or pulse at once and start the rhythm again. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Time", meta = (EditCondition = "Period > 0", EditConditionHides))
    EMassEffectResume Resume = EMassEffectResume::KeepPhase;

    /** Independent keeps every application apart. Target shares one stack between everyone, Source keeps one per attacker. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stacking")
    EMassEffectGrouping Stacking = EMassEffectGrouping::Independent;

    /** The most stacks one group can reach. Raising it lets repeated hits build a stronger effect. Zero has no limit. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stacking",
        meta = (ClampMin = "0", EditCondition = "Stacking != EMassEffectGrouping::Independent", EditConditionHides))
    int32 StackLimit = 0;

    /** What another application does at the limit: refresh the full stack, change nothing, or remove the whole stack. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stacking",
        meta = (EditCondition = "Stacking != EMassEffectGrouping::Independent", EditConditionHides))
    EMassEffectOverflow Overflow = EMassEffectOverflow::Clamp;

    /** What another application does to the time left: start it again, leave it, or add the new duration to it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stacking",
        meta = (EditCondition = "Stacking != EMassEffectGrouping::Independent", EditConditionHides))
    EMassEffectReapply Reapply = EMassEffectReapply::Restart;

    /** On, another application starts the wait for the next pulse again. Off, pulses keep their rhythm. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stacking",
        meta = (EditCondition = "Stacking != EMassEffectGrouping::Independent", EditConditionHides))
    bool bRestartPeriod = true;

    /** When the time is up, lose every stack, lose one and start the time again, or keep them all and start it again. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stacking",
        meta = (EditCondition = "Stacking != EMassEffectGrouping::Independent", EditConditionHides))
    EMassEffectExpiry Expiry = EMassEffectExpiry::Clear;

    /** On, each stack adds the stat changes once more. Off, any number of stacks changes the stats once. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stacking",
        meta = (EditCondition = "Stacking != EMassEffectGrouping::Independent", EditConditionHides))
    bool bScaleWithStacks = true;

    /** Stats this changes while it is active, or once when it is instant. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Changes", meta = (TitleProperty = "{Stat} {Operation}"))
    TArray<FMythicEffectModifier> Modifiers;

    /** Damage this deals by itself. Weapon hits and skills deal theirs without an effect. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Changes")
    EMythicEffectDamage Damage = EMythicEffectDamage::None;

    /** Tags the character has while this is active, such as a stun that stops them from acting. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tags")
    FGameplayTagContainer GrantedTags;

    /** The character needs all of these to receive it. Leave it empty to accept everyone. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tags")
    FGameplayTagContainer RequiredTags;

    /** A character with any of these does not receive it, such as someone immune to hard control. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tags")
    FGameplayTagContainer RefusedTags;

    /** Cues that play on the character each time this heals or feeds them. Leave it empty for no picture or sound. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (Categories = "GameplayCue"))
    FGameplayTagContainer Cues;

    /** Who can receive it, as one query. Empty when anyone can. */
    FGameplayTagQuery GetRecipients() const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(class FDataValidationContext &Context) const override;
#endif
};

/** One application of an effect: its level, who caused it and the amounts they gave. */
struct MYTHIC_API FMythicEffectSpec {
    const UMythicEffect *Def = nullptr;
    FMythicEffectContextHandle Context;
    float Level = 1.f;
    int32 Stacks = 1;
    /** Seconds from the start until it ends. */
    float Duration = 0.f;
    TMap<FGameplayTag, float> Supplied;
    FGameplayTagContainer SourceTags;
    FGameplayTagContainer TargetTags;

    FMythicEffectSpec() = default;
    FMythicEffectSpec(const UMythicEffect &Effect, const FMythicEffectContextHandle &From, float AtLevel);

    /** An amount the source gave, or zero. */
    float Read(FGameplayTag Tag) const { return Supplied.FindRef(Tag); }
};
