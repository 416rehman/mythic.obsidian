#pragma once
#include "Stats/MythicStat.h"
#include "GAS/MythicEffectContext.h"
#include "GAS/Combat/MythicTriggerSpec.h"
#include "Misc/DataValidation.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "GameplayTagContainer.h"
#include "MassAbilityProfile.h"
#include "FragmentTypes.generated.h"

struct FRolledTagSpec;
namespace MythicFragmentSerialization {
inline constexpr int32 MaxIdentityStringBytes = 4096;

/** Serializes a bounded canonical UTF-8 field as a byte count followed by bytes without a terminator. */
MYTHIC_API bool SerializeBoundedUtf8(FArchive &Ar, FString &Value, int32 MaxBytes,
                                     bool bRequired);
}

USTRUCT(Blueprintable, BlueprintType)
struct MYTHIC_API FRollDefinition {
    GENERATED_BODY()

    // When rolling a value, this is the minimum value that can be rolled, before any level scaling is applied
    UPROPERTY(BlueprintReadOnly, EditDefaultsOnly, Category="Itemization")
    float Min = 0;

    // When rolling a value, this is the maximum value that can be rolled, before any level scaling is applied
    UPROPERTY(BlueprintReadOnly, EditDefaultsOnly, Category="Itemization")
    float Max = 0;

    /** How the rolled value changes its stat when this roll is not an affix, such as adding to it or multiplying it. */
    UPROPERTY(BlueprintReadOnly, EditAnywhere, Category="Itemization")
    EMassAbilityOperation Modifier = EMassAbilityOperation::AddBase;

    // Level scaling modifier. The item level will be multiplied by this and added to the Min and Max values.
    // For example, if Min is 10 and Max is 20, and LevelScaling is 0.5, at level 10, the Min will be 15 and the Max will be 25.
    UPROPERTY(BlueprintReadOnly, EditDefaultsOnly, Category="Itemization")
    float LevelScaling = 0.0f;

    // Lower is better? For example, for cooldowns, lower is better.
    UPROPERTY(BlueprintReadOnly, EditDefaultsOnly, Category="Presentation")
    bool bLowerIsBetter = false;

    // Forces a percent reading on an attribute whose StatDefinition asset declares Flat presentation. The
    // data-driven stat definitions decide units for every other format, so this stays off unless a roll genuinely
    // needs to override them.
    UPROPERTY(BlueprintReadOnly, EditDefaultsOnly, Category="Presentation")
    bool bIsPercentage = false;

    // Whole-number rolls: the rolled VALUE snaps to an integer at roll and reroll time, server-side.
    // For flat stats a player reads as counts (Power, Strength, Resolve, Armor) a +3.4 roll is noise
    // the UI would have to hide; authored here so itemization owns the rule, not the display layer.
    UPROPERTY(BlueprintReadOnly, EditDefaultsOnly, Category="Itemization")
    bool bWholeNumber = false;

    /** Fractional digits for the value and its range. Use zero for counts or two to show hundredths of a second. */
    UPROPERTY(BlueprintReadOnly, EditDefaultsOnly, Category="Presentation", meta=(ClampMin="0", ClampMax="3"))
    int32 DisplayDecimals = 0;

    /** Converts simulation units for presentation only. For a distance in centimetres, use 0.01 and a metre suffix. */
    UPROPERTY(BlueprintReadOnly, EditDefaultsOnly, Category="Presentation", meta=(ClampMin="0.00001"))
    float DisplayScale = 1.0f;

    // Unit printed after the value (" s", " m", "x"). bIsPercentage prints its % sign first.
    UPROPERTY(BlueprintReadOnly, EditDefaultsOnly, Category="Presentation")
    FText DisplaySuffix;

    // The number as the rich text prints it. At zero decimals the value truncates to an int, which is what talents
    // have always shown; the unit only follows the rolled value, never the range, matching the % convention.
    FString FormatForDisplay(float Value, bool bWithUnit) const {
        const float Shown = Value * DisplayScale * (bIsPercentage ? 100.0f : 1.0f);
        FString Number;
        if (DisplayDecimals > 0) {
            FNumberFormattingOptions Options;
            Options.UseGrouping = false;
            Options.MinimumFractionalDigits = DisplayScale == 1.0f ? DisplayDecimals : 0;
            Options.MaximumFractionalDigits = DisplayDecimals;
            Number = FText::AsNumber(Shown, &Options).ToString();
        }
        else {
            Number = FString::Printf(TEXT("%d"), static_cast<int>(Shown));
        }
        if (bWithUnit) {
            if (bIsPercentage) {
                Number += TEXT("%");
            }
            Number += DisplaySuffix.ToString();
        }
        return Number;
    }

    bool Serialize(FArchive &Ar) {
        if (!Ar.IsSaveGame()) {
            return false;
        }
        Ar << Min;
        Ar << Max;
        uint8 ModifierByte = Ar.IsSaving() ? static_cast<uint8>(Modifier) : 0;
        Ar << ModifierByte;
        if (ModifierByte > static_cast<uint8>(EMassAbilityOperation::Override)
            && ModifierByte != static_cast<uint8>(EMassAbilityOperation::MultiplyCompound)) {
            Ar.SetError();
            return true;
        }
        if (Ar.IsLoading()) {
            Modifier = static_cast<EMassAbilityOperation>(ModifierByte);
        }
        Ar << LevelScaling;
        Ar << bLowerIsBetter;
        Ar << bIsPercentage;
        Ar << bWholeNumber;
        if (Ar.IsLoading()
            && (!FMath::IsFinite(Min) || !FMath::IsFinite(Max)
                || !FMath::IsFinite(LevelScaling) || Min > Max)) {
            Ar.SetError();
        }
        return true;
    }

    bool operator==(const FRollDefinition &Other) const {
        return Min == Other.Min
            && Max == Other.Max
            && Modifier == Other.Modifier
            && bLowerIsBetter == Other.bLowerIsBetter
            && bIsPercentage == Other.bIsPercentage
            && bWholeNumber == Other.bWholeNumber;
    }

    static float ScaleValue(float Value, float Level, float LevelScaling) {
        return Value + (Level * LevelScaling);
    }

    float GetScaledMin(int ItemLvl) const {
        return ScaleValue(Min, ItemLvl, LevelScaling);
    }

    float GetScaledMax(int ItemLvl) const {
        return ScaleValue(Max, ItemLvl, LevelScaling);
    }

    bool IsValid(FText &OutErrorMessage) const {
        if (Min == 0 || Max == 0) {
            OutErrorMessage = FText::FromString("Invalid affix range. Min and Max must be greater than 0.");
            return false;
        }
        return true;
    }
};

template <>
struct TStructOpsTypeTraits<FRollDefinition> : TStructOpsTypeTraitsBase2<FRollDefinition> {
    enum {
        WithSerializer = true
    };
};

USTRUCT(BlueprintType)
struct FRolledTagSpec {
    GENERATED_BODY()

    FRolledTagSpec() : Value(0) {}

    // The gameplay tag
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Itemization", SaveGame)
    FGameplayTag Tag;

    // The rolled value
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Itemization", SaveGame)
    float Value;

    FRolledTagSpec(FGameplayTag Key, float Value) {
        this->Tag = Key;
        this->Value = Value;
    }

    bool operator==(const FRolledTagSpec &Other) const {
        return Tag == Other.Tag && Value == Other.Value;
    }
};

USTRUCT(Blueprintable, BlueprintType)
struct FAbilityDefinition {
    GENERATED_BODY()

    // Map of the attributes to roll.
    UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, SaveGame)
    TMap<FGameplayTag, FRollDefinition> ParameterRolls;

    // Rich text representation of the ability and its rolled stats. To calculate the rolled value, the following <> tags can be used:
    //
    // Example: "<#GAS.Damage> Damage dealt is returned as health" -> "<RichText>10%</RichText><Optional>[Min-Max]</Optional> Damage is returned as health"
    UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, SaveGame)
    FText RichText = FText::FromString("???");

    // False when the text is empty, mentions no placeholder for a rolled tag, or rolls a tag it has no range for.
    bool GetRichText(FText &OutRichText, const TArray<FRolledTagSpec> &RolledAttributes) const {
        if (RichText.IsEmpty()) {
            return false;
        }

        FString Source = RichText.ToString();

        for (const FRolledTagSpec &AttributeRoll : RolledAttributes) {
            const FString ToReplace = FString::Printf(TEXT("<#%s>"), *AttributeRoll.Tag.ToString());
            const FRollDefinition *RollDef = ParameterRolls.Find(AttributeRoll.Tag);
            if (!RollDef || !Source.Contains(ToReplace)) {
                return false;
            }

            const FString Replacement = FString::Printf(TEXT("<Roll>%s</><Context>[%s-%s]</>"),
                                                        *RollDef->FormatForDisplay(AttributeRoll.Value, true),
                                                        *RollDef->FormatForDisplay(RollDef->Min, false),
                                                        *RollDef->FormatForDisplay(RollDef->Max, false));
            Source = Source.Replace(*ToReplace, *Replacement);
        }

        OutRichText = FText::FromString(Source);
        return true;
    }

    bool operator==(const FAbilityDefinition &Other) const {
        if (ParameterRolls.Num() != Other.ParameterRolls.Num()) {
            return false;
        }

        for (auto &Roll : ParameterRolls) {
            if (!Other.ParameterRolls.Contains(Roll.Key) || Roll.Value != Other.ParameterRolls[Roll.Key]) {
                return false;
            }
        }

        return RichText.EqualTo(Other.RichText);
    }

    bool IsValid(FText &OutErrorMessage) const {
        for (auto &Roll : ParameterRolls) {
            if (!Roll.Key.IsValid()) {
                OutErrorMessage = FText::FromString("Invalid gameplay tag in roll definition");
                return false;
            }

            if (!Roll.Value.IsValid(OutErrorMessage)) {
                return false;
            }
        }

        if (RichText.IsEmptyOrWhitespace()) {
            OutErrorMessage = FText::FromString("Rich text is empty");
            return false;
        }

        return true;
    }
};

USTRUCT(BlueprintType)
struct FAbilityRollSpec {
    GENERATED_BODY()

    FAbilityRollSpec() = default;

    // Attributes used in the ability
    UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, SaveGame)
    TArray<FRolledTagSpec> RolledAttributes;

    FAbilityRollSpec(const FAbilityDefinition &AbilityRoll, FRandomStream &Random) {
        TArray<FGameplayTag, TInlineAllocator<4>> Parameters;
        AbilityRoll.ParameterRolls.GenerateKeyArray(Parameters);
        Parameters.Sort([](FGameplayTag A, FGameplayTag B) { return A.GetTagName().LexicalLess(B.GetTagName()); });
        RolledAttributes.Reserve(Parameters.Num());
        for (const FGameplayTag Parameter : Parameters) {
            const auto &Range = AbilityRoll.ParameterRolls.FindChecked(Parameter);
            const float Value = Random.FRandRange(Range.Min, Range.Max);
            RolledAttributes.Emplace(Parameter, Range.bWholeNumber ? FMath::RoundToFloat(Value) : Value);
        }
    }

    float Resolve(FGameplayTag Parameter, float Default) const {
        if (!Parameter.IsValid()) return Default;
        const auto *Roll = RolledAttributes.FindByPredicate([Parameter](const auto &Entry) { return Entry.Tag == Parameter; });
        return Roll ? Roll->Value : Default;
    }

    bool operator==(const FAbilityRollSpec &Other) const {
        if (RolledAttributes.Num() != Other.RolledAttributes.Num()) {
            return false;
        }

        for (int i = 0; i < RolledAttributes.Num(); i++) {
            if (RolledAttributes[i] != Other.RolledAttributes[i]) {
                return false;
            }
        }

        return true;
    }
};

class UTalentDefinition;

/** An alternative to ordinary triggered statuses. Each draw replaces the last granted talent. */
USTRUCT(BlueprintType)
struct FMythicTalentDraw {
    GENERATED_BODY()

    /** Replace the borrowed power after this many credited kills. Use a positive count for a draw, zero for an ordinary talent. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta=(ClampMin="0"))
    int32 KillsPerDraw = 0;

    /** Pick at least two distinct status talents. Their own host rules still apply and the last result cannot repeat. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    TArray<TObjectPtr<UTalentDefinition>> Choices;

    /** Suspend the host's first native talent until the last displacing socket is removed. Keep its roll and counters. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    bool bDisplacesFirst = false;
};

/** Store a fraction of damage that would reach health, then spend the full reservoir in a burst. */
USTRUCT(BlueprintType)
struct FMythicTalentReservoir {
    GENERATED_BODY()

    /** Share of an incoming wound to store after armour and shields, from zero to one. An item roll can override it. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta=(ClampMin="0", ClampMax="1"))
    float Fraction = 0.f;

    /** Optional fraction from the talent's parameter rolls. Its entire range must be above zero and at most one. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    FGameplayTag FractionParameter;

    /** Damage points that fill the reservoir and trigger a burst. Use a positive limit when this talent stores wounds. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta=(ClampMin="0"))
    float Capacity = 0.f;

    /** Burst radius in centimetres. Raising it reaches more distant visible enemies. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta=(ClampMin="0", Units="cm"))
    float Radius = 0.f;

    /** Multiply the stored damage by this positive factor before each target applies its own defences. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta=(ClampMin="0"))
    float Multiplier = 0.f;

    bool IsValid() const {
        return Fraction > 0.f && Fraction <= 1.f && Capacity > 0.f && Radius > 0.f && Multiplier > 0.f
            && FMath::IsFinite(Radius) && FMath::IsFinite(Capacity * Multiplier);
    }
};

UCLASS(Blueprintable, BlueprintType, EditInlineNew, meta=(ShowOnlyInnerProperties))
class MYTHIC_API UTalentDefinition : public UDataAsset {
    GENERATED_BODY()

public:
    // Icon for the talent - Provide Icon and Name for the talent
    UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
    TSoftObjectPtr<UTexture2D> Icon;

    // Name of the talent - Provide Icon and Name for the talent
    UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
    FText Name;

    /** Text and parameter ranges for one copy. Changing the ranges affects newly rolled items. */
    UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
    FAbilityDefinition AbilityDef;

    /** Rules that run while this item is worn. Each rule has its own event count and cooldown. */
    UPROPERTY(BlueprintReadOnly, EditDefaultsOnly, Category = "Talent")
    TArray<FMythicTriggerSpec> Triggers;

    /** Trade one active status talent for a fresh draw every few kills. Leave empty when using triggers or a reservoir. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Talent")
    FMythicTalentDraw Draw;

    /** Absorb damage and release it around the wearer. Leave zeroed when using triggers or a kill draw. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Talent")
    FMythicTalentReservoir Reservoir;

    bool HasSharedRules() const {
        const auto Plain = [](const UTalentDefinition &Power) {
            return !Power.Triggers.IsEmpty() && !Power.Triggers.ContainsByPredicate([](const auto &Rule) {
                return !Rule.CanApplyToMass();
            });
        };
        if (Reservoir.FractionParameter.IsValid()) {
            const auto *Roll = AbilityDef.ParameterRolls.Find(Reservoir.FractionParameter);
            if (!Roll || Roll->Min <= 0.f || Roll->Max > 1.f || !Reservoir.IsValid()) return false;
        }
        if (!Draw.Choices.IsEmpty() || Draw.KillsPerDraw || Draw.bDisplacesFirst) {
            if (!Triggers.IsEmpty() || Reservoir.Capacity || Reservoir.Multiplier || Reservoir.Radius || Reservoir.Fraction || Draw.KillsPerDraw <= 0 || Draw.Choices.Num() < 2) return false;
            TSet<const UTalentDefinition *> Seen;
            for (const UTalentDefinition *Choice : Draw.Choices) {
                if (!Choice || Choice == this || Seen.Contains(Choice) || !Plain(*Choice)
                    || !Choice->Draw.Choices.IsEmpty() || Choice->Reservoir.Capacity) return false;
                Seen.Add(Choice);
            }
            return true;
        }
        if (Reservoir.Capacity || Reservoir.Fraction || Reservoir.Radius || Reservoir.Multiplier) {
            return Triggers.IsEmpty() && Reservoir.IsValid();
        }
        return Plain(*this);
    }

    // Minimum item rarity this talent is eligible to roll on. UTalentFragment::RollTalents only considers defs whose
    // MinRarity <= the item's rarity, so a designer can reserve strong talents for higher tiers. Default Common (lowest
    // rarity) = eligible on every item, so this is additive / back-compat: existing pools behave exactly as before.
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
    TEnumAsByte<EItemRarity> MinRarity = Common;

    /** Which item TYPES this talent may roll on, matched over the item's GetTypeProbe tags — the same mechanism
     *  UMythicAspectDefinition::AllowedItemTypes uses. An EMPTY query
     *  is UNIVERSAL (rollable on anything), so every existing talent is unaffected. Use it to stop a family-specific
     *  talent landing on the wrong weapon; leave it empty for anything that should stay cross-build, since a wide
     *  talent space is the point. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
    FGameplayTagQuery AllowedItemTypes;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(class FDataValidationContext &Context) const override {
        EDataValidationResult Result = Super::IsDataValid(Context);
        FText Error;
        if (!AbilityDef.IsValid(Error)) {
            Context.AddError(Error);
            Result = EDataValidationResult::Invalid;
        }
        if (!HasSharedRules()) {
            Context.AddError(FText::FromString(Triggers.IsEmpty()
                ? TEXT("Add trigger rules, two or more distinct powers with a kill count, or a complete damage reservoir.")
                : TEXT("Use only one effect family. Triggered statuses cannot also draw powers or store wounds.")));
            Result = EDataValidationResult::Invalid;
        }
        for (int32 Index = 0; Index < Triggers.Num(); ++Index) {
            const auto &Rule = Triggers[Index];
            if (!Rule.CanApplyToMass()) {
                Context.AddError(FText::FromString(FString::Printf(
                    TEXT("Triggers[%d] needs a trigger event and a status that works for players and NPCs."), Index)));
                Result = EDataValidationResult::Invalid;
            }
            for (const auto Parameter : {Rule.ChanceParameter, Rule.DurationParameter, Rule.RadiusParameter}) {
                if (Parameter.IsValid() && !AbilityDef.ParameterRolls.Contains(Parameter)) {
                    Context.AddError(FText::FromString(FString::Printf(
                        TEXT("Triggers[%d] needs a roll for %s. Add its range or clear the parameter."), Index, *Parameter.ToString())));
                    Result = EDataValidationResult::Invalid;
                }
            }
        }

        if (Icon.IsNull()) {
            Context.AddError(FText::FromString("Icon is not set"));
            Result = EDataValidationResult::Invalid;
        }

        if (Name.IsEmpty()) {
            Context.AddError(FText::FromString("Name is not set"));
            Result = EDataValidationResult::Invalid;
        }
        return Result;
    };
#endif
};
