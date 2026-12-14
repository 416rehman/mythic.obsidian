#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Entity/MythicEntityId.h"

namespace {
AMythicPlayerState *SpawnAscTestPlayerState(UWorld *World) {
    AMythicPlayerState *State = World->SpawnActor<AMythicPlayerState>();
    if (!State) {
        return nullptr;
    }
    State->AuthoritySetPersistentEntityId(
        FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid()));
    if (UAbilitySystemComponent *ASC = State->GetAbilitySystemComponent(); ASC && !ASC->IsRegistered()) {
        ASC->RegisterComponent();
    }
    return State;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPlayerAscInitReplicationOrderTest,
    "Mythic.Player.AscInit.ReplicationOrder",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPlayerAscInitReplicationOrderTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    if (!TestNotNull(TEXT("standalone test world exists"), World)) {
        return false;
    }
    if (!World->AreActorsInitialized()) {
        World->InitializeActorsForPlay(FURL());
    }

    // Case 1: Controller present without PlayerState during possess, then Pawn::OnRep_PlayerState arrives.
    {
        AMythicPlayerController *PC = World->SpawnActor<AMythicPlayerController>();
        AMythicPlayerState *State = SpawnAscTestPlayerState(World);
        AMythicCharacter_Player *Pawn = World->SpawnActor<AMythicCharacter_Player>();
        if (!TestNotNull(TEXT("case 1 controller spawned"), PC)
            || !TestNotNull(TEXT("case 1 player state spawned"), State)
            || !TestNotNull(TEXT("case 1 player pawn spawned"), Pawn)) {
            return false;
        }
        PC->PlayerState = nullptr;
        PC->Possess(Pawn);
        UMythicLifeComponent *Life = UMythicLifeComponent::FindHealthComponent(Pawn);
        if (!TestNotNull(TEXT("case 1 life component found"), Life)) {
            return false;
        }
        TestFalse(TEXT("case 1 life stays uninitialized before player state arrives"), Life->IsInitialized());

        Pawn->SetPlayerState(State);
        Pawn->OnRep_PlayerState();

        UAbilitySystemComponent *StateASC = State->GetAbilitySystemComponent();
        TestTrue(TEXT("case 1 pawn ASC matches player state ASC"), Pawn->GetAbilitySystemComponent() == StateASC);
        TestTrue(TEXT("case 1 ASC avatar points to pawn"), StateASC && StateASC->GetAvatarActor() == Pawn);
        TestTrue(TEXT("case 1 life initializes after pawn OnRep_PlayerState"), Life->IsInitialized());
        TestTrue(TEXT("case 1 life reports positive health"), Life->GetHealth() > 0.f);
    }

    // Case 2: Possess completes without PlayerState, then PlayerController::OnRep_PlayerState arrives.
    {
        AMythicPlayerController *PC = World->SpawnActor<AMythicPlayerController>();
        AMythicPlayerState *State = SpawnAscTestPlayerState(World);
        AMythicCharacter_Player *Pawn = World->SpawnActor<AMythicCharacter_Player>();
        if (!TestNotNull(TEXT("case 2 controller spawned"), PC)
            || !TestNotNull(TEXT("case 2 player state spawned"), State)
            || !TestNotNull(TEXT("case 2 player pawn spawned"), Pawn)) {
            return false;
        }
        PC->PlayerState = nullptr;
        PC->Possess(Pawn);
        UMythicLifeComponent *Life = UMythicLifeComponent::FindHealthComponent(Pawn);
        if (!TestNotNull(TEXT("case 2 life component found"), Life)) {
            return false;
        }
        TestFalse(TEXT("case 2 life stays uninitialized before controller player state arrives"), Life->IsInitialized());

        PC->PlayerState = State;
        State->SetOwner(PC);
        PC->OnRep_PlayerState();

        UAbilitySystemComponent *StateASC = State->GetAbilitySystemComponent();
        TestTrue(TEXT("case 2 pawn ASC matches player state ASC"), Pawn->GetAbilitySystemComponent() == StateASC);
        TestTrue(TEXT("case 2 ASC avatar points to pawn"), StateASC && StateASC->GetAvatarActor() == Pawn);
        TestTrue(TEXT("case 2 life initializes after controller OnRep_PlayerState"), Life->IsInitialized());
        TestTrue(TEXT("case 2 life reports positive health"), Life->GetHealth() > 0.f);
    }

    // Case 3: Neither Pawn nor Controller has PlayerState yet when ASC::InitAbilityActorInfo arrives via OnRep_OwningActor.
    {
        AMythicPlayerController *PC = World->SpawnActor<AMythicPlayerController>();
        AMythicPlayerState *State = SpawnAscTestPlayerState(World);
        AMythicCharacter_Player *Pawn = World->SpawnActor<AMythicCharacter_Player>();
        if (!TestNotNull(TEXT("case 3 controller spawned"), PC)
            || !TestNotNull(TEXT("case 3 player state spawned"), State)
            || !TestNotNull(TEXT("case 3 player pawn spawned"), Pawn)) {
            return false;
        }
        PC->PlayerState = nullptr;
        PC->Possess(Pawn);
        UMythicLifeComponent *Life = UMythicLifeComponent::FindHealthComponent(Pawn);
        if (!TestNotNull(TEXT("case 3 life component found"), Life)) {
            return false;
        }
        TestFalse(TEXT("case 3 life stays uninitialized before actor info arrives"), Life->IsInitialized());

        UAbilitySystemComponent *StateASC = State->GetAbilitySystemComponent();
        if (!TestNotNull(TEXT("case 3 state ASC exists"), StateASC)) {
            return false;
        }
        StateASC->InitAbilityActorInfo(State, Pawn);
        Pawn->NotifyAbilitySystemActorInfo(StateASC);

        TestTrue(TEXT("case 3 pawn ASC matches player state ASC"), Pawn->GetAbilitySystemComponent() == StateASC);
        TestTrue(TEXT("case 3 ASC avatar points to pawn"), StateASC->GetAvatarActor() == Pawn);
        TestTrue(TEXT("case 3 life initializes after NotifyAbilitySystemActorInfo"), Life->IsInitialized());
        TestTrue(TEXT("case 3 life reports positive health"), Life->GetHealth() > 0.f);
    }

    return true;
}

#endif
