#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "Tests/Combat/MythicTestBody.h"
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

    UMythicCombatComponent *Combatant(bool bDefense = true) {
        auto &Actor = *World->SpawnActor<AActor>();
        auto *Combat = FMythicTestBody::Give<UMythicAttributeSet_Life, UMythicAttributeSet_Offense>(Actor);
        if (bDefense) Combat->AddSet(*NewObject<UMythicAttributeSet_Defense>(&Actor));
        return Combat;
    }
};

#endif
