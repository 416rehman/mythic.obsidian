#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "World/Entity/MythicEntityId.h"

struct FMythicCarriedStack;
struct FMythicErrandTuning;

/** One thing that an NPC could go and do, with what it is worth in itself and what it costs. */
struct FMythicOpportunity {
    FMythicEntityId Subject;
    FVector Anchor = FVector::ZeroVector;
    FGameplayTag Action;
    FMythicActionChoice Choice;
    uint32 Revision = 0;
    float Reach = 0.f;
    float Seconds = 0.f;
    float Waits = 0.f;
    int32 Rounds = 1;
    TArray<FMythicOfferedGoods, TInlineAllocator<2>> Goods;
    /** Empty for something that can be done at once. */
    TArray<FMythicNeededGoods, TInlineAllocator<1>> Missing;
    /** Everything it asks for, including what the NPC already carries. */
    TArray<FMythicNeededGoods, TInlineAllocator<1>> Needs;
    float Worth = 0.f;
    /** Worth lost on the way, by the time it takes, by danger and by wronging somebody. */
    float Cost = 0.f;
    /** Centimeters per second, for a mount. It has no worth of its own, but it shortens the way to something that has. */
    float Carries = 0.f;
    /** True when nobody has to wait until somebody else is done with it. */
    bool bForMany = false;
    /** True for prey that has to be killed first. */
    bool bPrey = false;
    /** True for something out of sight, as the NPC remembers it or was told. It can have changed since. */
    bool bRemembered = false;
};

/** Goods that an NPC wants because of what it means to do with them. */
struct FMythicWant {
    FMythicNeededGoods Goods;
    float Worth = 0.f;
};

/**
 * Finds what an NPC should do first. Something valuable that needs goods passes its worth on to whatever yields those goods, step
 * by step, until it reaches things that can be done at once. The links come only from what the offers say they need and yield.
 * A goal does not have to be complete: whatever part of it can be had is collected and kept while the rest is unknown.
 */
class MYTHIC_API FMythicErrandPlan {
public:
    struct FStep {
        int32 Index = INDEX_NONE;
        float Utility = 0.f;
    };

    /** The opportunities have to outlive the plan. Nothing worth less than Bar counts. */
    FMythicErrandPlan(TConstArrayView<FMythicOpportunity> InOpportunities, TConstArrayView<FMythicCarriedStack> Carried, float Bar,
        const FMythicErrandTuning& Tuning);

    /** Everything worth doing now, the best first. */
    TConstArrayView<FStep> GetSteps() const { return Steps; }
    /** What an opportunity is worth with everything it leads to, after its costs. */
    float GetUtility(int32 Index) const { return Ratings[Index].Utility; }
    /** False when nothing around yields any of what an opportunity lacks. */
    bool IsReachable(int32 Index) const { return Ratings[Index].bReachable; }
    /** How many of the goods that an opportunity lacks nothing around yields. */
    int32 CountUnknown(int32 Index) const { return Ratings[Index].Unknown; }
    /** The opportunities that a step leads to, from the next one to the goal. Empty when it is worth doing for itself. */
    TArray<int32> FindPurpose(int32 Index) const;
    /** What the NPC should take along for the rest of the plan. */
    TArray<FMythicWant> FindWants(int32 Index) const;
    /** What the NPC should hold on to, because something worth doing needs it once the rest turns up. */
    TArray<FMythicWant> FindKept() const;

private:
    struct FRating {
        float Utility = 0.f;
        /** What this one yields goods for. */
        int32 For = INDEX_NONE;
        int32 Unknown = 0;
        bool bReachable = false;
        /** True when what it yields for that is a tool, which is still there afterwards. */
        bool bYieldsTool = false;
    };

    /** True when a step uses up what something better still needs. */
    bool Wastes(int32 Index, TConstArrayView<FMythicCarriedStack> Carried) const;

    TConstArrayView<FMythicOpportunity> Opportunities;
    TArray<FRating> Ratings;
    TArray<FStep> Steps;
    /** What cannot be done yet and is worth it all the same. */
    TArray<int32> Goals;
};
