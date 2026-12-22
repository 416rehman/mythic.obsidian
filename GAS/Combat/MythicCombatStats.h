#pragma once

#include "AttributeSet.h"
#include "MassAbilities/Timeline.h"
#include "MassAbilityStatSnapshot.h"

class UGameplayEffect;

/** The player's Mass record owns the live rules. An action can keep a rule after the next stat change. */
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

    /** Replace every change from one effect. Amounts hold one stack of each modifier. Zero stacks removes them.
     *  Returns false when nothing changed. */
    bool SetModifiers(UE::MassAbilities::FEffectHandle Source, const UGameplayEffect &Effect, TConstArrayView<float> Amounts, int32 Stacks);
    bool Modifies(const FGameplayAttribute &Attribute) const {
        return Modifiers.ContainsByPredicate([&](const auto &Mod) { return Mod.Attribute == Attribute; });
    }
    /** Changes from one effect are together and in its authored order. */
    TConstArrayView<FModifier> GetModifiers() const { return Modifiers; }

    bool ResolveEquipment(const FGameplayTagContainer &Action, const FGameplayTagContainer &Ability,
                          const FGameplayTagContainer &State, TMap<FGameplayAttribute, float> &Out) const;

    const FRule *Find(const FGameplayAttribute &Attribute) const {
        const auto *Entry = Values.Find(Attribute);
        return Entry ? &Entry->Rule : nullptr;
    }

    bool Read(const FGameplayAttribute &Attribute, const FGameplayTagContainer &Source, const FGameplayTagContainer &Target,
              float &Out, const TMap<FGameplayAttribute, float> *Bases = nullptr) const {
        const auto *Rule = Find(Attribute);
        return Rule && *Rule && (*Rule)->Evaluate(Source, Target, Out, Bases ? Bases->Find(Attribute) : nullptr);
    }

private:
    friend class UMythicAttributeSet;
    friend class UMythicAbilitySystemComponent;
    friend struct FMythicAbilityActionSource;
    struct FEntry {
        FRule Rule;
        bool bSource = false;
    };
    TArray<FModifier> Modifiers;
    TMap<FGameplayAttribute, FEntry> Values;
};
