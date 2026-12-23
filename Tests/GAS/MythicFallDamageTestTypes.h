#pragma once

#include "CoreMinimal.h"
#include "GameplayEffect.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicStatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Player/MythicCharacter_Player.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Engine/World.h"
#include "MythicFallDamageTestTypes.generated.h"

UCLASS(NotBlueprintable, Hidden)
class AMythicFallDamageTestGameState final : public AMythicGameState {
    GENERATED_BODY()
};

inline bool InitializeLandingWorld(UWorld *World) {
    if (!World) return false;
    auto *State = World->GetGameState<AMythicGameState>();
    if (!State) {
        State = World->SpawnActor<AMythicFallDamageTestGameState>();
        if (!State) return false;
        World->SetGameState(State);
    }
    return true;
}

/** A standalone player records the same landing hook in the rune and fall tests. */
UCLASS(NotBlueprintable, Hidden, Transient)
class AMythicDamageTestPlayer final : public AMythicCharacter_Player {
    GENERATED_BODY()

public:
    AMythicDamageTestPlayer() {
        AbilitySystem = CreateDefaultSubobject<UMythicCombatComponent>(TEXT("AbilitySystem"));
        LifeAttributes = CreateDefaultSubobject<UMythicAttributeSet_Life>(TEXT("LifeAttributes"));
        DefenseAttributes = CreateDefaultSubobject<UMythicAttributeSet_Defense>(TEXT("DefenseAttributes"));
        UtilityAttributes = CreateDefaultSubobject<UMythicAttributeSet_Utility>(TEXT("UtilityAttributes"));
        CreateDefaultSubobject<UMythicTagComponent>(TEXT("Tags"));
        CreateDefaultSubobject<UMythicEventComponent>(TEXT("Events"));
        CreateDefaultSubobject<UMythicStatComponent>(TEXT("Stats"));
        Ledger = CreateDefaultSubobject<UMythicStatLedgerComponent>(TEXT("Ledger"));
    }

    static AMythicDamageTestPlayer *Spawn(UWorld *World, float MaxHealth) {
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto *Pawn = World->SpawnActor<AMythicDamageTestPlayer>(StaticClass(), FTransform::Identity, Params);
        if (!Pawn) return nullptr;
        // The standalone world can skip PostInitializeComponents.
        Pawn->CachedLife = Pawn->FindComponentByClass<UMythicLifeComponent>();
        auto *ASC = Pawn->AbilitySystem.Get();
        if (!ASC->HasBeenInitialized()) ASC->InitializeComponent();
        ASC->SetAvatar(Pawn);
        ASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), MaxHealth);
        UMythicAttributeSet_Life::SeedHealth(*ASC, MaxHealth);
        Pawn->LifeAttributes->RefreshOutOfHealthLatch();
        Pawn->NotifyAvatarSet(ASC);
        return Pawn;
    }

    int32 ComputedHookCalls = 0;
    float LastHookDamage = 0.0f;

    UPROPERTY()
    TObjectPtr<UMythicCombatComponent> AbilitySystem;

    UPROPERTY()
    TObjectPtr<UMythicAttributeSet_Life> LifeAttributes;

    UPROPERTY()
    TObjectPtr<UMythicAttributeSet_Defense> DefenseAttributes;

    UPROPERTY()
    TObjectPtr<UMythicAttributeSet_Utility> UtilityAttributes;

    UPROPERTY()
    TObjectPtr<UMythicStatLedgerComponent> Ledger;

protected:
    virtual float OnFallDamageComputed_Implementation(float ImpactSpeed, float Damage) override {
        ComputedHookCalls++;
        LastHookDamage = Damage;
        return Damage;
    }
};
