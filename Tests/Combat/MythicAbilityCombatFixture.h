#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"

struct FAbilityCombatFixture {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    UWorld *World = nullptr;

    FAbilityCombatFixture() {
        Game->InitializeStandalone();
        World = Game->GetWorld();
    }

    ~FAbilityCombatFixture() {
        DestroyOwnedAbilityTestWorld(Game);
    }

    UMythicAbilitySystemComponent *Combatant(bool bDefense = true) {
        auto *Actor = World->SpawnActor<AActor>();
        auto *ASC = NewObject<UMythicAbilitySystemComponent>(Actor);
        Actor->AddInstanceComponent(ASC);
        ASC->RegisterComponent();
        ASC->InitAbilityActorInfo(Actor, Actor);
        ASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Life>(Actor));
        ASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Offense>(Actor));
        if (bDefense) {
            ASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Defense>(Actor));
        }
        return ASC;
    }
};

#endif
