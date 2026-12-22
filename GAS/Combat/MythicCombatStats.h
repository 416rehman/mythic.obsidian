#pragma once

#include "AttributeSet.h"
#include "GameplayEffectTypes.h"
#include "GAS/Combat/MythicStartingStats.h"
#include "MassAbilities/Timeline.h"
#include "MassAbilityStatSnapshot.h"

/** Rewards and progress change a stat before the gear the character wears. */
enum class EMythicPermanentStatLayer : uint8 { Progression, Equipment };

/** One reward or worn roll that changes a stat for as long as the character has it. */
struct MYTHIC_API FMythicPermanentStat {
    /** The affix roll or the reward it came from. */
    FGuid SourceGuid;
    FGameplayAttribute Attribute;
    TEnumAsByte<EGameplayModOp::Type> ModifierOp = EGameplayModOp::AddBase;
    float Magnitude = 0.f;
    EMythicPermanentStatLayer Layer = EMythicPermanentStatLayer::Equipment;

    /** Apply every row to one stat. The order of the rows cannot change the result. */
    static bool Compose(float Start, TConstArrayView<FMythicPermanentStat> Rows, float &Out);
};

/** The server's record of a character's stats. It outlives each body, and the body on Mass shares it.
 *  An action can keep a rule after the next stat change. */
struct MYTHIC_API FMythicCombatStats {
    using FRule = TSharedPtr<const UE::MassAbilities::FStatSnapshot>;
    TSharedPtr<const struct FMythicEquippedAffixes> Equipment;

    /** One stat change held by a live effect on this player. */
    struct FModifier {
        UE::MassAbilities::FEffectHandle Effect;
        FGameplayAttribute Attribute;
        UE::MassAbilities::EModifierOp Op;
        float Magnitude;

        bool operator==(const FModifier &) const = default;
    };

    /** A stat before derived stats and temporary effects. */
    struct FBase {
        float Start = 0.f;
        float BeforeGear = 0.f;
        float WithGear = 0.f;
    };

    /** A stat that follows from others. Amount is unset until it is first worked out. */
    struct FDerived : FMythicDerivedStat {
        TOptional<float> Amount;
    };

    /** Replace every change from one effect. Amounts hold one stack of each modifier. Zero stacks removes them.
     *  Returns false when nothing changed. */
    bool SetModifiers(UE::MassAbilities::FEffectHandle Source, const UGameplayEffect &Effect, TConstArrayView<float> Amounts, int32 Stacks);
    /** Changes from one effect are together and in its authored order. */
    TConstArrayView<FModifier> GetModifiers() const { return Modifiers; }
    TConstArrayView<FDerived> GetDerived() const { return Derived; }

    bool ResolveEquipment(const FGameplayTagContainer &Action, const FGameplayTagContainer &Ability,
                          const FGameplayTagContainer &State, TMap<FGameplayAttribute, float> &Out) const;

    const FRule *Find(const FGameplayAttribute &Attribute) const {
        const auto *Entry = Values.Find(Attribute);
        return Entry ? &Entry->Rule : nullptr;
    }

    const FBase *FindBase(const FGameplayAttribute &Attribute) const { return Values.Find(Attribute); }
    bool HasPermanent(const FGameplayAttribute &Attribute) const {
        return Permanent.ContainsByPredicate([&](const auto &Row) { return Row.Attribute == Attribute; });
    }
    /** Stats changed by rewards or gear, in an order that does not depend on which gear is worn. */
    void VisitPermanent(TFunctionRef<void(const FGameplayAttribute &, const FBase &)> Visit) const;

    bool Read(const FGameplayAttribute &Attribute, const FGameplayTagContainer &Source, const FGameplayTagContainer &Target,
              float &Out, const TMap<FGameplayAttribute, float> *Bases = nullptr) const {
        const auto *Rule = Find(Attribute);
        return Rule && *Rule && (*Rule)->Evaluate(Source, Target, Out, Bases ? Bases->Find(Attribute) : nullptr);
    }

private:
    friend class UMythicAttributeSet;
    friend class UMythicAbilitySystemComponent;
    friend struct FMythicAbilityActionSource;
    using FLimit = TFunctionRef<float(const FGameplayAttribute &, float)>;
    struct FEntry : FBase {
        FRule Rule;
        /** An ability keeps this stat from the moment it starts. */
        bool bSource = false;
    };

    bool Compose(const FGameplayAttribute &Attribute, TConstArrayView<FMythicPermanentStat> Rows, FLimit Limit, FBase &Base) const;
    /** Replace every reward and worn roll at once. An error leaves the record as it was. */
    bool SetPermanent(TArray<FMythicPermanentStat> &&Rows, FLimit Limit, TArray<FGameplayAttribute> &Changed, FString &Error);
    /** Move a stat's starting value and keep the rewards and gear on top of it. */
    bool SetStart(const FGameplayAttribute &Attribute, float Value, FLimit Limit);
    /** The base to store when something writes one directly. Rewards and gear keep control of the stats they change. */
    float AcceptBase(const FGameplayAttribute &Attribute, float Value);
    bool AddTerms(const FGameplayAttribute &Attribute, UE::MassAbilities::FStatSnapshot &Rule) const;

    TArray<FMythicPermanentStat> Permanent;
    /** Slots in Derived point at these stats. */
    TArray<FGameplayAttribute> DerivedKeys;
    TArray<FDerived> Derived;
    TArray<FModifier> Modifiers;
    TMap<FGameplayAttribute, FEntry> Values;
};
