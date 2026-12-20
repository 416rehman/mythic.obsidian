#pragma once

#include "GAS/Combat/MythicImpactRules.h"
#include "GAS/Combat/MythicWornOutcomes.h"

class UAbilitySystemComponent;
class UItemDefinition;
class UMythicCombatSettings;
struct FMythicGameplayEffectContext;

struct FMythicImpactSide {
    FMythicEntityId Id;
    const FGameplayTagContainer &Tags;
};

class FMythicCombatOutcomes : public TSharedFromThis<FMythicCombatOutcomes> {
    using FParticipant = UE::MassAbilities::FParticipant;
    struct FWearer {
        FParticipant Participant;
        TArray<FGuid> Slots;
        TArray<UE::MassAbilities::FGrantHandle> Grants;
        bool bPreview = false;
    };

    TUniquePtr<UE::MassAbilities::FAbilityLoadout> Loadout;
    TMap<FSoftObjectPath, FGuid> Slots;
    TSet<FGuid> Preview;
    TMap<FMythicEntityId, FWearer> Wearers;
    FGuid Shared;
    FWearer Unarmed;
    FParticipant Next{0, 1};
    FMassAbilityWorkspace Work;
    FMassAbilityContext Event;
    FMythicImpactRules Contact;
    bool bUsesWorld = false;

    void Release(FWearer &Wearer);
    void Grant(FWearer &Wearer, bool bPreview);
    FParticipant Resolve(const FMythicEntityId &Id, bool bPreview);

public:
    static TSharedPtr<FMythicCombatOutcomes> Compile(const UMythicCombatSettings &Settings, FText &Error);
    static FMythicCombatOutcomes *Find(const UWorld *World);
    static void Apply(UAbilitySystemComponent &Attacker, UAbilitySystemComponent &Recipient, FMythicGameplayEffectContext &Hit);
    void Decide(const UWorld &World, FMythicImpactSide From, FMythicImpactSide To, const FVector &Start, const FTransform &End,
        const FHitResult *Trace, const FGameplayTagContainer &Facets, FGameplayTag Origin, FGameplayTagContainer &Intents,
        const FGameplayTagContainer *Fixed);

    const FGuid *Slot(const UItemDefinition &Item) const;
    void Equip(FMythicWornOutcomes &Binding, const FMythicEntityId &Id, const TMap<FGuid, FGuid> &Items, const TSet<FGuid> &Invalid);
    void Clear(FMythicWornOutcomes &Binding);
};
