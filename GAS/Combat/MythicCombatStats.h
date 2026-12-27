#pragma once

#include "Stats/MythicStat.h"
#include "GAS/MythicEffectContext.h"
#include "GAS/Combat/MythicStartingStats.h"
#include "MassAbilities/Timeline.h"
#include "MassAbilityProfile.h"
#include "MassAbilityStatSnapshot.h"

/** Rewards and progress change a stat before the gear the character wears. */
enum class EMythicPermanentStatLayer : uint8 { Progression, Equipment };

/** One reward or worn roll that changes a stat for as long as the character has it. */
struct MYTHIC_API FMythicPermanentStat {
    /** The affix roll or the reward it came from. */
    FGuid SourceGuid;
    FMythicStat Attribute;
    EMassAbilityOperation ModifierOp = EMassAbilityOperation::AddBase;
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
        FMythicStat Stat;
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
    bool SetModifiers(UE::MassAbilities::FEffectHandle Source, const UMythicEffect &Effect, TConstArrayView<float> Amounts, int32 Stacks);
    /** Changes from one effect are together and in its authored order. */
    TConstArrayView<FModifier> GetModifiers() const { return Modifiers; }
    TConstArrayView<FDerived> GetDerived() const { return Derived; }

    bool ResolveEquipment(const FGameplayTagContainer &Action, const FGameplayTagContainer &Ability,
                          const FGameplayTagContainer &State, TMap<FMythicStat, float> &Out) const;

    const FRule *Find(const FMythicStat &Attribute) const {
        const auto *Entry = Values.Find(Attribute);
        return Entry ? &Entry->Rule : nullptr;
    }

    const FBase *FindBase(const FMythicStat &Attribute) const { return Values.Find(Attribute); }
    bool HasPermanent(const FMythicStat &Attribute) const {
        return Permanent.ContainsByPredicate([&](const auto &Row) { return Row.Attribute == Attribute; });
    }

    bool Read(const FMythicStat &Attribute, const FGameplayTagContainer &Source, const FGameplayTagContainer &Target,
              float &Out, const TMap<FMythicStat, float> *Bases = nullptr) const {
        const auto *Rule = Find(Attribute);
        return Rule && *Rule && (*Rule)->Evaluate(Source, Target, Out, Bases ? Bases->Find(Attribute) : nullptr);
    }

private:
    friend class UMythicCombatComponent;
    friend struct FMythicAbilityActionSource;
    using FLimit = TFunctionRef<float(const FMythicStat &, float)>;
    struct FEntry : FBase {
        FRule Rule;
        /** What everyone reads: the rule's result inside the stat's limits. */
        float Current = 0.f;
        /** An ability keeps this stat from the moment it starts. */
        bool bSource = false;
    };

    bool Compose(const FMythicStat &Attribute, TConstArrayView<FMythicPermanentStat> Rows, FLimit Limit, FBase &Base) const;
    /** Replace every reward and worn roll at once. An error leaves the record as it was. */
    bool SetPermanent(TArray<FMythicPermanentStat> &&Rows, FLimit Limit, TArray<FMythicStat> &Changed, FString &Error);
    /** Move a stat's starting value and keep the rewards and gear on top of it. */
    bool SetStart(const FMythicStat &Attribute, float Value, FLimit Limit);
    /** The base to store when something writes one directly. Rewards and gear keep control of the stats they change. */
    float AcceptBase(const FMythicStat &Attribute, float Value);
    /** Work out the stat's rule from its base, the derived stats and the live effects. Null when they add up to an invalid number. */
    const FRule &Compile(const FMythicStat &Attribute);

    TArray<FMythicPermanentStat> Permanent;
    /** Slots in Derived point at these stats. */
    TArray<FMythicStat> DerivedKeys;
    TArray<FDerived> Derived;
    TArray<FModifier> Modifiers;
    TMap<FMythicStat, FEntry> Values;
};
