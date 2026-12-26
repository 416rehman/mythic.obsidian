#include "AI/Cognition/MythicErrandPlan.h"

#include "Algo/AnyOf.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Settings/MythicDecisionSettings.h"

namespace {
/** Which goods around an NPC would do for what it lacks. Testing goods takes a while, so every answer is kept. */
class FMatches {
public:
    struct FYield {
        int32 Source;
        int32 Kind;
        const FMythicOfferedGoods& Goods;
    };
    struct FLack {
        int32 Row;
        const FMythicNeededGoods& Need;
    };

    explicit FMatches(TConstArrayView<FMythicOpportunity> Opportunities) {
        for (int32 I = 0; I < Opportunities.Num(); ++I) {
            for (const auto& Need : Opportunities[I].Missing) Lacks.Add({I, Need});
            for (const auto& Goods : Opportunities[I].Goods) Yields.Add({I, Kinds.AddUnique(Goods.Definition), Goods});
        }
        Samples.SetNum(Kinds.Num());
        Answers.SetNum(Kinds.Num() * Lacks.Num());
    }

    bool Fits(int32 Lack, const FYield& Yield) {
        auto& Answer = Answers[Lack * Kinds.Num() + Yield.Kind];
        if (!Answer) {
            auto& Sample = Samples[Yield.Kind];
            if (!Sample) Sample = FMythicCarriedStack::Of(*Kinds[Yield.Kind]);
            Answer = Lacks[Lack].Need.Fits(*Sample);
        }
        return *Answer;
    }

    TArray<FYield> Yields;
    TArray<FLack> Lacks;

private:
    TArray<const UItemDefinition*> Kinds;
    TArray<TOptional<FMythicCarriedStack>> Samples;
    TArray<TOptional<bool>> Answers;
};
}

FMythicErrandPlan::FMythicErrandPlan(TConstArrayView<FMythicOpportunity> InOpportunities, TConstArrayView<FMythicCarriedStack> Carried,
    float Bar, const FMythicErrandTuning& Tuning) : Opportunities(InOpportunities) {
    Ratings.SetNum(Opportunities.Num());
    for (int32 I = 0; I < Ratings.Num(); ++I) Ratings[I].bReachable = Opportunities[I].Missing.IsEmpty();
    FMatches Matches(Opportunities);
    const auto& Lacks = Matches.Lacks;
    const auto HasSource = [&](int32 Lack) {
        return Algo::AnyOf(Matches.Yields, [&](const auto& Yield) { return Ratings[Yield.Source].bReachable && Matches.Fits(Lack, Yield); });
    };
    // A start can be made as soon as something within reach yields one of the missing goods.
    bool bGrew = !Lacks.IsEmpty();
    for (int32 Step = 1; bGrew && Step < Tuning.MaxSteps; ++Step) {
        TArray<int32, TInlineAllocator<16>> Opened;
        for (int32 Lack = 0; Lack < Lacks.Num(); ++Lack) {
            const int32 I = Lacks[Lack].Row;
            if (!Ratings[I].bReachable && !Opened.Contains(I) && HasSource(Lack)) Opened.Add(I);
        }
        for (const int32 I : Opened) Ratings[I].bReachable = true;
        bGrew = !Opened.IsEmpty();
    }
    for (int32 Lack = 0; Lack < Lacks.Num(); ++Lack) {
        if (!HasSource(Lack)) ++Ratings[Lacks[Lack].Row].Unknown;
    }
    TArray<float> Hopes;
    for (int32 I = 0; I < Ratings.Num(); ++I) {
        Hopes.Add(FMath::Pow(Tuning.UnknownShare, static_cast<float>(Ratings[I].Unknown)));
        Ratings[I].Utility = Opportunities[I].Worth * Hopes[I] - Opportunities[I].Cost;
    }

    bool bChanged = true;
    for (int32 Step = 1; bChanged && Step < Tuning.MaxSteps; ++Step) {
        bChanged = false;
        for (int32 Lack = 0; Lack < Lacks.Num(); ++Lack) {
            const auto& [I, Need] = Lacks[Lack];
            const float Goal = Ratings[I].Utility * Tuning.StepShare;
            if (!Ratings[I].bReachable || Goal <= Bar) continue;
            for (const auto& Yield : Matches.Yields) {
                auto& Rating = Ratings[Yield.Source];
                if (!Rating.bReachable || Yield.Source == I) continue;
                const int32 Trips = FMath::DivideAndRoundUp(Need.Count, FMath::Max(1, Yield.Goods.Count));
                const float Utility = Goal * Hopes[Yield.Source] * Yield.Goods.Odds - Opportunities[Yield.Source].Cost * Trips;
                if (Utility <= Rating.Utility || !Matches.Fits(Lack, Yield)) continue;
                Rating.Utility = Utility;
                Rating.For = I;
                Rating.bYieldsTool = Need.bStays;
                bChanged = true;
            }
        }
    }

    for (int32 I = 0; I < Ratings.Num(); ++I) {
        if (Ratings[I].Utility <= Bar) continue;
        if (!Opportunities[I].Missing.IsEmpty()) Goals.Add(I);
        else if (!Wastes(I, Carried)) Steps.Add({I, Ratings[I].Utility});
    }
    Steps.Sort([](const FStep& A, const FStep& B) { return A.Utility > B.Utility; });
}

bool FMythicErrandPlan::Wastes(int32 Index, TConstArrayView<FMythicCarriedStack> Carried) const {
    // A new tool earns back what went into it, so what comes after the tool does not lose by it.
    TArray<int32> Repaid;
    bool bTool = Ratings[Index].bYieldsTool;
    for (const int32 Next : FindPurpose(Index)) {
        if (bTool) Repaid.Add(Next);
        bTool |= Ratings[Next].bYieldsTool;
    }
    const auto Clashes = [Carried](const FMythicNeededGoods& Mine, const FMythicNeededGoods& Theirs) {
        int32 Both = 0;
        for (const auto& Stack : Carried) {
            if (Mine.Fits(Stack) && Theirs.Fits(Stack)) Both += Stack.Quantity;
        }
        return Both > 0 && Both < Mine.Count + Theirs.Count;
    };
    for (const auto& Need : Opportunities[Index].Needs) {
        if (Need.bStays) continue;
        for (int32 I = 0; I < Ratings.Num(); ++I) {
            if (Ratings[I].bReachable && Ratings[I].Utility > Ratings[Index].Utility && !Repaid.Contains(I)
                && Algo::AnyOf(Opportunities[I].Needs, [&](const auto& Theirs) { return Clashes(Need, Theirs); })) return true;
        }
    }
    return false;
}

TArray<int32> FMythicErrandPlan::FindPurpose(int32 Index) const {
    TArray<int32> Purpose;
    for (int32 Next = Ratings[Index].For; Next != INDEX_NONE && !Purpose.Contains(Next); Next = Ratings[Next].For) Purpose.Add(Next);
    return Purpose;
}

TArray<FMythicWant> FMythicErrandPlan::FindWants(int32 Index) const {
    TArray<FMythicWant> Wants;
    for (const int32 Goal : FindPurpose(Index)) {
        for (const auto& Need : Opportunities[Goal].Missing) Wants.Add({Need, Ratings[Goal].Utility});
    }
    return Wants;
}

TArray<FMythicWant> FMythicErrandPlan::FindKept() const {
    TArray<FMythicWant> Kept;
    for (const int32 Goal : Goals) {
        for (const auto& Need : Opportunities[Goal].Needs) Kept.Add({Need, Ratings[Goal].Utility});
    }
    return Kept;
}
