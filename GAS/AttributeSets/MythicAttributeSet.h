#pragma once

#include "CoreMinimal.h"
#include "AttributeSet.h"
#include "MythicAttributeSet.generated.h"

// Constructing a GAS descriptor copies the field name into a string, even for an equality check.
#define MYTHIC_ATTRIBUTE_MUTATORS(ClassName, PropertyName) \
static const FGameplayAttribute &Get##PropertyName##Attribute() { \
    static const FGameplayAttribute Descriptor(FindFieldChecked<FProperty>( \
        ClassName::StaticClass(), GET_MEMBER_NAME_CHECKED(ClassName, PropertyName))); \
    return Descriptor; \
} \
GAMEPLAYATTRIBUTE_VALUE_SETTER(PropertyName) \
GAMEPLAYATTRIBUTE_VALUE_INITTER(PropertyName)

#define ATTRIBUTE_ACCESSORS(ClassName, PropertyName) \
MYTHIC_ATTRIBUTE_MUTATORS(ClassName, PropertyName) \
GAMEPLAYATTRIBUTE_VALUE_GETTER(PropertyName)

enum class EMythicVital : uint8 { Health, Shield, Stamina, Nourishment, Hydration, Count };

struct FGameplayEffectSpec;
class UDataTable;
namespace UE::MassAbilities { class FStatSnapshot; }

/** Determines whether an over-cap base value remains stored behind an evaluated maximum. */
enum class EMythicAttributeBaseOverflowPolicy : uint8 {
    /** Consumable, gauge, and progression overflow is discarded when its maximum shrinks. */
    Discard,

    /** Derived-stat investment remains stored while only the evaluated value is capped. */
    Preserve
};

/**
 * Native, strongly typed Current/Maximum contract used by GAS before any presentation or data registry is ready.
 * The attributes are explicit property references: runtime enforcement never infers a pair from a name, tag, or ID.
 */
struct MYTHIC_API FMythicBoundedAttributePair {
    FGameplayAttribute CurrentAttribute;
    FGameplayAttribute MaximumAttribute;
    float CurrentFloor = 0.0f;
    float MaximumFloor = 0.0f;
    EMythicAttributeBaseOverflowPolicy BaseOverflowPolicy =
        EMythicAttributeBaseOverflowPolicy::Discard;
};

/** Limits independent of other attributes. A null reason leaves the attribute unbounded. */
struct FMythicAttributeLimits {
    const TCHAR *Reason = nullptr;
    float Minimum = 0.f;
    float Maximum = MAX_flt;
    bool bClampBase = false;
    TOptional<float> NonFiniteFallback;

    float Clamp(float Value) const {
        if (NonFiniteFallback.IsSet() && !FMath::IsFinite(Value)) return NonFiniteFallback.GetValue();
        return Maximum == MAX_flt ? FMath::Max(Minimum, Value) : FMath::Clamp(Value, Minimum, Maximum);
    }
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FMythicAttributeUpdateEvent, const FGameplayAttribute&, Attribute, float, OldValue, float, NewValue);

UCLASS(Abstract)
class MYTHIC_API UMythicAttributeSet : public UAttributeSet {
    GENERATED_BODY()

public:
    /** Broadcast after native invariants have produced a valid final attribute value. */
    UPROPERTY(BlueprintAssignable, Category = "AttributeSet")
    FMythicAttributeUpdateEvent OnAttributeChanged;

    /** Returns every Gameplay Attribute declared by this Attribute Set class. */
    UFUNCTION(BlueprintCallable, Category = "AttributeSet")
    void GetAttributes(TArray<FGameplayAttribute> &OutAttributes) const;

    /** Reconciles every explicit Current/Maximum pair after initialization, restore, or runtime set registration. */
    void ReconcileAllBoundedAttributes();

    /** Keep the returned rules for a cast. Read them again for each live contact. */
    static TSharedPtr<const UE::MassAbilities::FStatSnapshot> CaptureCombatStat(
        UAbilitySystemComponent &System, const FGameplayAttribute &Attribute);
    static bool ReadCombatStat(UAbilitySystemComponent &System, const FGameplayAttribute &Attribute,
        const FGameplayTagContainer &Source, const FGameplayTagContainer &Target, float &Out, const float *Base = nullptr);

    virtual void InitFromMetaDataTable(const UDataTable *DataTable) override;

    virtual void PreAttributeChange(const FGameplayAttribute &Attribute, float &NewValue) override;

    /**
     * The value GAS stores for an evaluated attribute. PreAttributeChange stores exactly this, so a reader can
     * reproduce the stored value without writing it. OutReason, when given, names the rule that changed the value,
     * such as "probability" or "max MaxHealth", and is NAME_None when the value is unchanged. PreAttributeChange
     * passes none, so a clamp on that hot path builds no name.
     */
    float ClampCurrentValue(const FGameplayAttribute &Attribute, float Evaluated, FName *OutReason) const;
    /** The base this stat can hold. */
    float ClampBase(const FGameplayAttribute &Attribute, float Value) const;

    virtual FMythicAttributeLimits GetFixedLimits(const FGameplayAttribute &Attribute) const { return {}; }
    const FMythicBoundedAttributePair *FindBoundedPairByMaximum(const FGameplayAttribute &Attribute) const;
    const FMythicBoundedAttributePair *FindBoundedPairByCurrent(const FGameplayAttribute &Attribute) const;
    static float ClampBaseValue(const FMythicBoundedAttributePair &Pair, float Value, float EffectiveMaximum);

    /** True when the base is runtime state the game writes (a gauge, a buildup, progress), not a stat. */
    bool IsStateAttribute(const FGameplayAttribute &Attribute) const;

    virtual void PreAttributeBaseChange(const FGameplayAttribute &Attribute, float &NewValue) const override;

    virtual void PostAttributeChange(const FGameplayAttribute &Attribute, float OldValue, float NewValue) override;

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

protected:
    void VitalChanged(EMythicVital Vital, bool bSample, TOptional<float> PreviousMaximum = {});
    friend class UMythicAbilitySystemComponent;
    TWeakObjectPtr<class UMythicAbilitySystemComponent> VitalOwner;
    /** Holds the character's stat record. These attributes only show what it works out. */
    TWeakObjectPtr<class UMythicAbilitySystemComponent> StatOwner;

    /** Returns this concrete set's bounded pairs. Derived sets must use generated typed attribute accessors. */
    virtual TConstArrayView<FMythicBoundedAttributePair> GetBoundedAttributePairs() const;

    /** State attributes beyond the Current side of each bounded pair, which is always state. */
    virtual TConstArrayView<FGameplayAttribute> GetStateAttributes() const;

    /** A client shows the server's number. Call from each stat's replication callback. */
    void PublishReplicated(const FGameplayAttribute &Attribute, const FGameplayAttributeData &New, const FGameplayAttributeData &Old);

    /** Returns Clamped. Writes Reason to OutReason, if given, when Clamped differs from Value. */
    static float ApplyClampRule(float Value, float Clamped, const TCHAR *Reason, FName *OutReason);

private:
    friend class FMythicArchAttributeMetadataTest;
    static TSharedPtr<const UE::MassAbilities::FStatSnapshot> ImportCombatStat(
        UAbilitySystemComponent &System, const FGameplayAttribute &Attribute);
    mutable TMap<FGameplayAttribute, TSharedPtr<const UE::MassAbilities::FStatSnapshot>> CombatStats;

    static float SanitizeFloor(float Floor);
    static float SanitizeMaximum(
        const FMythicBoundedAttributePair &Pair, float Value);
    float ReadEffectiveMaximum(
        const FMythicBoundedAttributePair &Pair) const;
    void ReconcileBoundedAttribute(
        const FMythicBoundedAttributePair &Pair,
        bool bMaximumChanged);

    bool bReconcilingBoundedAttributes = false;
};
