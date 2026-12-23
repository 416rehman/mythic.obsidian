#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicStatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GameFramework/Actor.h"
#include "GameplayEffect.h"
#include "Tests/Combat/MythicTestBody.h"
#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"

namespace MythicStatTest {
inline TArray<TSubclassOf<UGameplayEffect>> ReadEffectClasses(const UObject *Owner, const FName PropertyName) {
    TArray<TSubclassOf<UGameplayEffect>> Effects;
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

/** A bare actor with the attribute sets OwnerClass builds, so its shipped effects land as in game. */
inline UMythicCombatComponent *MakeAbilitySystemLike(UWorld &World, const UClass &OwnerClass) {
    AActor &Actor = *World.SpawnActor<AActor>();
    auto *Combat = FMythicTestBody::Give(Actor);
    TArray<UObject *> Subobjects;
    OwnerClass.GetDefaultObject()->GetDefaultSubobjects(Subobjects);
    for (UObject *Subobject : Subobjects) {
        if (Subobject->IsA<UMythicAttributeSet>()) {
            Combat->AddSet(*NewObject<UMythicAttributeSet>(&Actor, Subobject->GetClass(), NAME_None, RF_NoFlags, Subobject));
        }
    }
    return Combat;
}
}

#endif
