#pragma once

#include "CoreMinimal.h"
#include "World/LivingWorld/LivingWorldTypes.h"

class UMythicLivingWorldSubsystem;
struct FMythicBelief;
struct FMythicEntityId;
struct FMythicVerdict;

/**
 * How much somebody wants a wrong to come out, and why. Nobody tells by default: it follows from what their side believes, whom
 * they serve, whom it hurt, what they think of the culprit, what they dare, and what they were paid.
 */
struct MYTHIC_API FMythicTestimony {
    /** How wrong they find it, from zero to one. */
    float Wrong = 0.f;
    /** How much they feel that telling is up to them, from zero to one. */
    float Duty = 0.f;
    /** What the side that was wronged means to the side they really serve, from -1 to 1. */
    float Loyalty = 0.f;
    /** How dear the victim is to them, from -1 to 1. */
    float Care = 0.f;
    /** What they think of the culprit, from -1 to 1. */
    float Regard = 0.f;
    /** How much they fear the culprit, from zero to one. */
    float Fear = 0.f;
    /** How well they were paid to forget it, from zero to one. */
    float Paid = 0.f;
    /** Everything above together. People tell when it reaches the least will of the Testimony settings. */
    float Will = 0.f;

    bool IsWilling() const;
    /** Every part on one line, for a debugging view. */
    FString Describe() const;

    /** Whether Witness wants others to hear of Fact. Unset when it is not about a crime by somebody they know of. */
    static TOptional<FMythicTestimony> Weigh(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Witness, const FMythicBelief& Fact);
    /** The same for a crime that the law has a case about. Offer is what somebody would pay for their silence on top, in coins. */
    static FMythicTestimony Weigh(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Witness, const FMythicVerdict& Case, int32 Offer = 0);
};
