// Copyright Stellar Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "GameFramework/CharacterMovementComponent.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicEffect.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicCharacter_Player.h"
#include "Settings/MythicValuesSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/GarbageCollection.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAgentRotationSourceTest,
                                 "Mythic.AI.AgentTick.RotationSource",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicAgentRotationSourceTest::RunTest(const FString &Parameters) {
    const AMythicCharacter_Player *Player = GetDefault<AMythicCharacter_Player>();
    if (TestNotNull(TEXT("Player character CDO resolves"), Player)) {
        TestFalse(TEXT("Player yaw is still not a controller transform write"), Player->bUseControllerRotationYaw);
        const UCharacterMovementComponent *PlayerMovement = Player->GetCharacterMovement();
        if (TestNotNull(TEXT("Player movement component defaults resolve"), PlayerMovement)) {
            TestTrue(TEXT("Player still orients to its own movement"), PlayerMovement->bOrientRotationToMovement);
            TestFalse(TEXT("Player does not take desired rotation from an AI controller"),
                      PlayerMovement->bUseControllerDesiredRotation);
            TestTrue(TEXT("Player still checks its floor every frame"), PlayerMovement->bAlwaysCheckFloor);
            TestFalse(TEXT("Player is never put into nav walking"),
                      PlayerMovement->DefaultLandMovementMode == MOVE_NavWalking);
        }
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSurvivalStatusRootingTest,
                                 "Mythic.World.Survival.StatusEffectsAreRooted",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicSurvivalStatusRootingTest::RunTest(const FString &Parameters) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    const auto* Registry = Game->GetSubsystem<UMythicStatusRegistry>();
    if (!TestNotNull(TEXT("the Values registry initialized"), Registry)) return false;

    const auto& Values = UMythicValuesSettings::Get();
    const TSoftClassPtr<UMythicEffect> Authored[] = {
        Values.SurvivalStarvingEffect, Values.SurvivalWellFedEffect,
        Values.SurvivalDehydratedEffect, Values.SurvivalColdEffect
    };
    const auto Rows = Registry->GetSurvivalEffects();
    if (!TestTrue(TEXT("the shipped survival effects are indexed"),
                  Values.bSurvivalNeedsEnabled && Rows.Num() == static_cast<int32>(UE_ARRAY_COUNT(Authored)))) return false;

    // An editor asset can have unrelated hard references. Check the exact array exposed to Survival as well.
    const auto* RowType = FMythicMappedSurvivalStatus::StaticStruct();
    bool bRootedRows = false;
    for (TFieldIterator<FArrayProperty> It(Registry->GetClass()); It; ++It) {
        const auto* Inner = CastField<FStructProperty>(It->Inner);
        if (Inner && Inner->Struct == RowType) {
            const auto* Storage = It->ContainerPtrToValuePtr<TArray<FMythicMappedSurvivalStatus>>(Registry);
            if (Storage->GetData() == Rows.GetData()) bRootedRows = true;
        }
    }
    TestTrue(TEXT("the Values registry reflects the array consumed by Survival"), bRootedRows);
    TestNotNull(TEXT("each row reflects a strong gameplay effect class reference"),
                FindFProperty<FClassProperty>(RowType, GET_MEMBER_NAME_CHECKED(FMythicMappedSurvivalStatus, Effect)));

    TArray<TWeakObjectPtr<UClass>> Loaded;
    for (const auto& Soft : Authored) {
        UClass* Effect = Soft.Get();
        if (!TestNotNull(TEXT("the registry loaded the authored class"), Effect)) return false;
        Loaded.Emplace(Effect);
    }
    CollectGarbage(RF_NoFlags);
    for (const auto& Effect : Loaded) {
        TestTrue(TEXT("the same loaded class is still mapped after collection"),
                 Effect.IsValid() && Registry->GetSurvivalEffects().ContainsByPredicate(
                     [&](const FMythicMappedSurvivalStatus& Row) { return Row.Effect.Get() == Effect.Get(); }));
    }
    return true;
}

#endif
