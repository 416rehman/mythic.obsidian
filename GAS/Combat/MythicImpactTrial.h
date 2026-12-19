#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/Combat/MythicImpactRules.h"
#include "GAS/Combat/MythicWornOutcomes.h"

class UAbilitySystemComponent;
class UItemDefinition;
class UMythicCombatSettings;
struct FMythicGameplayEffectContext;

class FMythicImpactTrial {
    TUniquePtr<UE::MassAbilities::FAbilityLoadout> Loadout;
    TMap<FSoftObjectPath, FGuid> Slots;
    UE::MassAbilities::FParticipant Next{0, 1};
    FMassAbilityWorkspace Work;
    FMassAbilityContext Event;
    FMythicImpactRules Contact;

    UE::MassAbilities::FParticipant Identify(FMythicWornOutcomes &Outfit);

public:
    static TSharedPtr<FMythicImpactTrial> Compile(const UMythicCombatSettings &Settings, FText &Error);
    static FMythicImpactTrial *Find(const UWorld *World);
    static void Apply(UAbilitySystemComponent &Attacker, UAbilitySystemComponent &Recipient,
        FMythicGameplayEffectContext &Hit);

    const FGuid *Slot(const UItemDefinition &Item) const;
    void Equip(FMythicWornOutcomes &Outfit, const TMap<FGuid, FGuid> &Items, const TSet<FGuid> &Invalid);
    void Clear(FMythicWornOutcomes &Outfit);
};

#endif
