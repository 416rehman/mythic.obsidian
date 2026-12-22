#pragma once

#include "AttributeSet.h"
#include "MassAbilityStatSnapshot.h"

/** The player's Mass record owns the live rules. An action can keep a rule after the next stat change. */
struct MYTHIC_API FMythicCombatStats {
    using FRule = TSharedPtr<const UE::MassAbilities::FStatSnapshot>;
    TSharedPtr<const struct FMythicEquippedAffixes> Equipment;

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
        bool bSource;
    };
    TMap<FGameplayAttribute, FEntry> Values;
};
