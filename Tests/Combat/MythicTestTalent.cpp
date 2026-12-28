#include "Tests/Combat/MythicTestTalent.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "GAS/MythicCombatComponent.h"
#include "GAS/Combat/MythicTriggerSpec.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "GAS/MythicEventComponent.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"

FMythicTestTalent::FMythicTestTalent(UMythicCombatComponent &InWearer, const UTalentDefinition &Definition, TMap<FGameplayTag, float> InRolls)
    : Wearer(&InWearer), Rolls(MoveTemp(InRolls)) {
    const auto State = MakeShared<FMythicTriggerState>();
    if (!State->Bind(Definition.Triggers, Definition.GetPathName(),
            [this](FGameplayTag Parameter, float Default) { return Resolve(Parameter, Default); })) return;
    for (const auto &Rule : Definition.Triggers) {
        const auto Tag = Rule.TriggerEvent;
        if (Listeners.Contains(Tag)) continue;
        Listeners.Add(Tag, UMythicEventComponent::On(InWearer, Tag).AddLambda(
            [State, Tag, &InWearer, &Definition](const FMythicEventData *Payload) {
                State->Dispatch(Definition, InWearer, Payload, Tag, [] { return true; },
                    [&Definition](const UTalentDefinition *Candidate) { return Candidate == &Definition; });
            }));
    }
}

FMythicTestTalent::~FMythicTestTalent() {
    auto *Character = Wearer.Get();
    if (!Character) return;
    for (const auto &[Tag, Listener] : Listeners) UMythicEventComponent::On(*Character, Tag).Remove(Listener);
}

float FMythicTestTalent::Resolve(FGameplayTag Parameter, float Default) const {
    const auto *Value = Rolls.Find(Parameter);
    return Value ? *Value : Default;
}

#endif
