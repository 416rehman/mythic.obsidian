
#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Senses/MythicSightLines.h"
#include "WitnessPerceptionProcessor.generated.h"

class UMythicLivingWorldSubsystem;
struct FMythicAir;
struct FMythicPendingActionEvent;
struct FMythicWitnessResult;

/** Finds out who saw or heard each act. It asks for the sight lines in one update and reads the answers in a later one. */
UCLASS()
class MYTHIC_API UMythicWitnessPerceptionProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicWitnessPerceptionProcessor();

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override {}
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

private:
    /** Somebody near an act. Only walls can still keep them from what is true here. */
    struct FOnlooker {
        FMassEntityHandle Entity;
        FMythicEyewitness Who;
        EMythicMoralSeverity Severity = EMythicMoralSeverity::Ignore;
        /** Sight lines to where it happened and to the face of whoever did it. */
        int32 Deed = INDEX_NONE;
        int32 Face = INDEX_NONE;
        /** The victim of an attack, who knows where the blow came from. */
        bool bStruck = false;
        bool bSees = false;
        bool bHears = false;
        bool bHearsThroughWalls = false;
    };

    struct FReview {
        uint32 Act = 0;
        TArray<FOnlooker> Onlookers;
        FMythicSightLines Lines;
    };

    /** Returns how many people were close enough to be checked. */
    int32 Ask(const FMassEntityManager &Manager, UMythicLivingWorldSubsystem &Living, const FMythicPendingActionEvent &Pending,
        const FMythicAir &Air, FReview &Review);
    static void Conclude(const FMassEntityManager &Manager, UMythicLivingWorldSubsystem &Living, const FReview &Review,
        const FMythicPendingActionEvent &Pending, TArray<FMythicWitnessResult> &Shocked);

    TArray<FReview> Reviews;
    uint32 LastReview = 0;
    TArray<FMythicCombatQueryHit> Nearby;
};
