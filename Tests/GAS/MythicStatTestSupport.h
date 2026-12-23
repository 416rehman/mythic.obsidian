#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicStatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GameFramework/Actor.h"
#include "GameplayEffect.h"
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

/** A bare actor with the attribute sets, stat, tag and event components OwnerClass builds, so its shipped effects land as in game. */
inline UMythicAbilitySystemComponent *MakeAbilitySystemLike(UWorld &World, const UClass &OwnerClass) {
    AActor *Actor = World.SpawnActor<AActor>();
    if (!Actor) {
        return nullptr;
    }
    UMythicAbilitySystemComponent *AbilitySystem = NewObject<UMythicAbilitySystemComponent>(Actor);
    AbilitySystem->RegisterComponent();
    TArray<UObject *> Subobjects;
    OwnerClass.GetDefaultObject()->GetDefaultSubobjects(Subobjects);
    for (UObject *Subobject : Subobjects) {
        if (Subobject->IsA<UAttributeSet>()) {
            AbilitySystem->AddAttributeSetSubobject(
                NewObject<UAttributeSet>(Actor, Subobject->GetClass(), NAME_None, RF_NoFlags, Subobject));
        } else if (Subobject->IsA<UMythicStatComponent>()) {
            NewObject<UMythicStatComponent>(Actor)->RegisterComponent();
        } else if (Subobject->IsA<UMythicTagComponent>()) {
            NewObject<UMythicTagComponent>(Actor)->RegisterComponent();
        } else if (Subobject->IsA<UMythicEventComponent>()) {
            NewObject<UMythicEventComponent>(Actor)->RegisterComponent();
        }
    }
    AbilitySystem->InitAbilityActorInfo(Actor, Actor);
    return AbilitySystem;
}

/** Applies an owner's default effects in the given order at level 1, as every owner of default effects does. */
inline bool ApplyDefaultEffects(FAutomationTestBase &Test, const FString &Owner, UAbilitySystemComponent &AbilitySystem,
                         TConstArrayView<TSubclassOf<UGameplayEffect>> Effects) {
    for (const TSubclassOf<UGameplayEffect> &Effect : Effects) {
        const UGameplayEffect *Definition = Effect.GetDefaultObject();
        if (!Definition) {
            Test.AddError(FString::Printf(TEXT("%s lists a default effect that does not load"), *Owner));
            return false;
        }
        const FGameplayEffectSpecHandle Spec =
            AbilitySystem.MakeOutgoingSpec(Effect, 1.0f, AbilitySystem.MakeEffectContext());
        const FActiveGameplayEffectHandle Applied =
            Spec.IsValid() ? AbilitySystem.ApplyGameplayEffectSpecToSelf(*Spec.Data.Get()) : FActiveGameplayEffectHandle();
        if (!Spec.IsValid()
            || (Definition->DurationPolicy != EGameplayEffectDurationType::Instant && !Applied.IsValid())) {
            Test.AddError(FString::Printf(TEXT("%s could not apply its default effect %s"), *Owner, *Effect->GetName()));
            return false;
        }
    }
    return true;
}
}

#endif
