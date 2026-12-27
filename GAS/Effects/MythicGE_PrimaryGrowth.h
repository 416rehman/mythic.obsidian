// Copyright Stellar Games. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "GAS/Effects/MythicEffect.h"
#include "MythicGE_PrimaryGrowth.generated.h"

/**
 * Makes the primary stats rise with character level. It is one of the player state's default effects, and both
 * modifiers read the authored player growth curves, so a level-up moves Power, Strength and everything they feed.
 */
UCLASS()
class MYTHIC_API UMythicGE_PrimaryGrowth : public UMythicEffect {
    GENERATED_BODY()

public:
    UMythicGE_PrimaryGrowth();
};
