#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicStatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GameFramework/Actor.h"
#include "GAS/Effects/MythicEffect.h"
#include "Tests/Combat/MythicTestBody.h"
#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"

namespace MythicStatTest {
inline TArray<TSubclassOf<UMythicEffect>> ReadEffectClasses(const UObject *Owner, const FName PropertyName) {
    TArray<TSubclassOf<UMythicEffect>> Effects;
    const FProperty *Property = Owner ? Owner->GetClass()->FindPropertyByName(PropertyName) : nullptr;
    if (const FArrayProperty *List = CastField<FArrayProperty>(Property)) {
        if (const FClassProperty *Entry = CastField<FClassProperty>(List->Inner)) {
            FScriptArrayHelper_InContainer Array(List, Owner);
            for (int32 Index = 0; Index < Array.Num(); ++Index) {
                Effects.Add(Cast<UClass>(Entry->GetObjectPropertyValue(Array.GetRawPtr(Index))));
            }
        }
    }
    else if (const FClassProperty *Single = CastField<FClassProperty>(Property)) {
        Effects.Add(Cast<UClass>(Single->GetObjectPropertyValue_InContainer(Owner)));
    }
    return Effects;
}
}

#endif
