#include "AI/Cognition/MythicErrandPlan.h"

#include "Algo/AnyOf.h"
#include "Algo/Count.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Settings/MythicDecisionSettings.h"

FMythicErrandPlan::FMythicErrandPlan(TConstArrayView<FMythicOpportunity> InOpportunities, TConstArrayView<FMythicCarriedStack> Carried,
    float Bar, const FMythicErrandTuning& Tuning) : Opportunities(InOpportunities) {
    Ratings.SetNum(Opportunities.Num());
    TMap<const UItemDefinition*, FMythicCarriedStack> Samples;
    TArray<int32> Sources, Blocked;
    for (int32 I = 0; I < Opportunities.Num(); ++I) {
        const auto& Row = Opportunities[I];
        Ratings[I].bReachable = Row.Missing.IsEmpty();
        if (!Row.Goods.IsEmpty()) Sources.Add(I);
        if (!Row.Missing.IsEmpty()) Blocked.Add(I);
        for (const auto& Goods : Row.Goods) {
            if (!Samples.Contains(Goods.Definition)) Samples.Add(Goods.Definition, FMythicCarriedStack::Of(*Goods.Definition));
        }
    }

    const auto HasSource = [&](const FMythicNeededGoods& Need) {
        return Algo::AnyOf(Sources, [&](int32 Source) {
            return Ratings[Source].bReachable
                && Algo::AnyOf(Opportunities[Source].Goods, [&](const auto& Goods) { return Need.Fits(Samples[Goods.Definition]); });
        });
    };
    // A start can be made as soon as something within reach yields one of the missing goods.
    bool bGrew = !Blocked.IsEmpty();
    for (int32 Step = 1; bGrew && Step < Tuning.MaxSteps; ++Step) {
        bGrew = false;
        TArray<int32, TInlineAllocator<16>> Opened;
        for (const int32 I : Blocked) {
            if (!Ratings[I].bReachable && Algo::AnyOf(Opportunities[I].Missing, HasSource)) Opened.Add(I);
        }
        for (const int32 I : Opened) Ratings[I].bReachable = bGrew = true;
    }
    const auto FindHope = [&](int32 Index) { return FMath::Pow(Tuning.UnknownShare, static_cast<float>(Ratings[Index].Unknown)); };
    for (int32 I = 0; I < Ratings.Num(); ++I) {
        const auto& Row = Opportunities[I];
        Ratings[I].Unknown = Row.Missing.Num() - Algo::CountIf(Row.Missing, HasSource);
        Ratings[I].Utility = Row.Worth * FindHope(I) - Row.Cost;
    }

    bool bChanged = true;
    for (int32 Step = 1; bChanged && Step < Tuning.MaxSteps; ++Step) {
        bChanged = false;
        for (const int32 I : Blocked) {
            const float Goal = Ratings[I].Utility * Tuning.StepShare;
            if (!Ratings[I].bReachable || Goal <= Bar) continue;
            for (const auto& Need : Opportunities[I].Missing) {
                for (const int32 Source : Sources) {
                    auto& Rating = Ratings[Source];
                    if (!Rating.bReachable || Source == I) continue;
                    const auto& Row = Opportunities[Source];
                    const float Hope = Goal * FindHope(Source);
                    for (const auto& Goods : Row.Goods) {
                        const int32 Trips = FMath::DivideAndRoundUp(Need.Count, FMath::Max(1, Goods.Count));
                        const float Utility = Hope * Goods.Odds - Row.Cost * Trips;
                        if (Utility <= Rating.Utility || !Need.Fits(Samples[Goods.Definition])) continue;
                        Rating.Utility = Utility;
                        Rating.For = I;
                        Rating.bYieldsTool = Need.bStays;
                        bChanged = true;
                    }
                }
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
