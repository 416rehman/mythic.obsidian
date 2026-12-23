#pragma once

#include "GameModes/GameState/MythicGameState.h"
#include "MythicStatusDamagePresentationTestTypes.generated.h"

/** The production game state is abstract, so a test world needs a concrete one. */
UCLASS()
class AMythicStatusDamageTestGameState : public AMythicGameState {
    GENERATED_BODY()
};
