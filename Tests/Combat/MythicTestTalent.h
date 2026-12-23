#pragma once

#include "GameplayTagContainer.h"

class UMythicCombatComponent;
class UTalentDefinition;

/** One talent worn without an item. It listens the way gear does until it leaves scope. */
struct FMythicTestTalent {
    FMythicTestTalent(UMythicCombatComponent &Wearer, const UTalentDefinition &Definition, TMap<FGameplayTag, float> Rolls = {});
    ~FMythicTestTalent();
    UE_NONCOPYABLE(FMythicTestTalent)

    bool IsWorn() const { return !Listeners.IsEmpty(); }
    float Resolve(FGameplayTag Parameter, float Default) const;

private:
    TWeakObjectPtr<UMythicCombatComponent> Wearer;
    TMap<FGameplayTag, float> Rolls;
    TMap<FGameplayTag, FDelegateHandle> Listeners;
};
