#pragma once

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "GameplayTagContainer.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Settings/MythicSessionSettings.h"
#include "MythicSessionRulesTestGameState.generated.h"

/** Concrete fixture for the abstract production GameState, so every resolver in a test world reads a live rule table. */
UCLASS()
class AMythicSessionRulesTestGameState : public AMythicGameState {
    GENERATED_BODY()

public:
    /** Spawns the fixture and installs it as the world's GameState; a standalone test world never does this itself. */
    static AMythicSessionRulesTestGameState *Install(UWorld *World) {
        AMythicSessionRulesTestGameState *GameState =
            World ? World->SpawnActor<AMythicSessionRulesTestGameState>() : nullptr;
        if (GameState) {
            World->SetGameState(GameState);
        }
        return GameState;
    }

    /** Authority write through the production setter. True when the installed table now reads the clamped value. */
    static bool SetRule(UWorld *World, const FGameplayTag &Rule, float Value) {
        AMythicSessionRulesTestGameState *GameState =
            World ? World->GetGameState<AMythicSessionRulesTestGameState>() : nullptr;
        const FMythicSessionRuleDefinition *Def =
            FMythicSessionRules::FindDefinition(GetDefault<UMythicSessionSettings>()->Rules, Rule);
        if (!GameState || !Def) {
            return false;
        }
        GameState->AuthoritySetSessionRule(Rule, Value, nullptr);
        return FMath::IsNearlyEqual(GameState->GetSessionRule(Rule),
                                    FMythicSessionRules::ClampToDefinition(*Def, Value));
    }
};
