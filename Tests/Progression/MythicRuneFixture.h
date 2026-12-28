// Copyright Stellar Games. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/MythicCombatComponent.h"
#include "Player/MythicPlayerState.h"
#include "Progression/Runes/MythicRuneComponent.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Entity/MythicEntityId.h"

struct FMythicRuneFixture : FMythicAbilityTestWorld {
    AMythicPlayerState *PlayerState = nullptr;
    UMythicRuneComponent *Runes = nullptr;
    UMythicCombatComponent *ASC = nullptr;

    bool Start(FAutomationTestBase &Test) {
        if (!FMythicAbilityTestWorld::Start(Test)) return false;
        PlayerState = World->SpawnActor<AMythicPlayerState>();
        if (!Test.TestNotNull(TEXT("the player state spawned"), PlayerState)) {
            return false;
        }
        if (!Test.TestTrue(TEXT("the owner holds authority"), PlayerState->HasAuthority())) {
            return false;
        }
        // The character save refuses a player with no canonical identity, which the game assigns on login.
        PlayerState->AuthoritySetPersistentEntityId(
            FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid()));
        Runes = PlayerState->GetRuneComponent();
        if (!Test.TestNotNull(TEXT("the player state owns a rune component"), Runes)) {
            return false;
        }
        ASC = PlayerState->GetCombatComponent();
        if (!Test.TestNotNull(TEXT("the player state owns an ability system"), ASC)) {
            return false;
        }
        if (!Runes->IsRegistered()) {
            Runes->RegisterComponent();
        }
        if (!ASC->IsRegistered()) {
            ASC->RegisterComponent();
        }
        ASC->SetAvatar(PlayerState);
        return Test.TestTrue(TEXT("the ability system answers as authority"), ASC->IsOwnerActorAuthoritative());
    }
};
#endif
