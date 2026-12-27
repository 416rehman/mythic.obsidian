#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "GAS/MythicCombatComponent.h"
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

    UMythicCombatComponent *Combatant() {
        return FMythicTestBody::Give(*World->SpawnActor<AActor>());
    }
};

#endif
