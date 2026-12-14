#pragma once

#include "CoreMinimal.h"
#include "GameplayEffect.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Player/MythicCharacter.h"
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
    auto *ASC = State->GetAbilitySystemComponent();
    if (!ASC) return false;
    ASC->InitAbilityActorInfo(State, nullptr);
    return true;
}

/** Records the amount presented to the Blueprint landing hook. */
UCLASS(NotBlueprintable, Hidden)
class AMythicFallDamageTestCharacter : public AMythicCharacter {
    GENERATED_BODY()

public:
    AMythicFallDamageTestCharacter() {
        AbilitySystem = CreateDefaultSubobject<UMythicAbilitySystemComponent>(TEXT("AbilitySystem"));
        LifeAttributes = CreateDefaultSubobject<UMythicAttributeSet_Life>(TEXT("LifeAttributes"));
        DefenseAttributes = CreateDefaultSubobject<UMythicAttributeSet_Defense>(TEXT("DefenseAttributes"));
        Life = CreateDefaultSubobject<UMythicLifeComponent>(TEXT("Life"));
        // PostInitializeComponents fills these in a live world; the standalone test world never runs it.
        CachedASC = AbilitySystem;
        CachedLife = Life;
    }

    virtual UAbilitySystemComponent *GetAbilitySystemComponent() const override { return AbilitySystem; }

    int32 ComputedHookCalls = 0;
    float LastHookDamage = 0.0f;

    UPROPERTY()
    TObjectPtr<UMythicAbilitySystemComponent> AbilitySystem;

    UPROPERTY()
    TObjectPtr<UMythicAttributeSet_Life> LifeAttributes;

    UPROPERTY()
    TObjectPtr<UMythicAttributeSet_Defense> DefenseAttributes;

    UPROPERTY()
    TObjectPtr<UMythicLifeComponent> Life;

protected:
    virtual float OnFallDamageComputed_Implementation(float ImpactSpeed, float Damage) override {
        ComputedHookCalls++;
        LastHookDamage = Damage;
        return Damage;
    }
};
