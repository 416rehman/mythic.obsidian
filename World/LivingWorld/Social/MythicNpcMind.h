#pragma once

#include "AI/Cognition/CognitiveTypes.h"
#include "CoreMinimal.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"

/** Something useful that somebody saw, and that the people around may not know about. */
struct FMythicKnownPlace {
    FMythicEntityId Subject;
    FVector Spot = FVector::ZeroVector;
    FGameplayTag Action;
    FMythicActionChoice Choice;
    /** Centimeters from which it can be done. */
    float Reach = 0.f;
    /** What they expect of it. It can have changed since. */
    FMythicActionEffect Effect = FMythicActionEffect::ChangesNothing();
    double SeenAt = 0.;
    uint8 Retellings = 0;
};

/** Everything that is on somebody's mind. */
struct FMythicMind {
    TArray<FMythicBelief> Beliefs;
    TArray<FMythicKnownPlace> Places;
    FMythicFeelings Feelings;
    /** When the feelings were as strong as they are stored. */
    double FeltAt = 0.;
    /** True while they wait for a chance to pass something on. */
    bool bTells = false;

    bool IsEmpty() const { return Beliefs.IsEmpty() && Places.IsEmpty() && Feelings.IsZero(); }
};
