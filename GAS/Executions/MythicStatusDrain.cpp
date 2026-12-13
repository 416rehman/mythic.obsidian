#include "GAS/Executions/MythicDamageApplication.h"

FMythicStatusProjection::FMythicStatusProjection(const FMythicCondition &Saved, double Until)
    : Health(Saved.Health.Value) {
    Next.Reserve(Saved.Statuses.Num());
    for (const auto &Group : Saved.Statuses) Next.Add(Group.FirstPulse);

    double Regen = Saved.Health.PerSecond;
    int32 Boundary = 0;
    const auto &Changes = Saved.Recovery.Changes;
    const auto Recover = [&](double To) {
        Health = static_cast<float>(FMath::Min<double>(Saved.MaxHealth, Health + Regen * (To - Elapsed)));
        Elapsed = To;
    };
    for (;;) {
        int32 First = INDEX_NONE;
        const bool bChanging = Changes.IsValidIndex(Boundary) && Changes[Boundary].At <= Until;
        const double Edge = bChanging ? Changes[Boundary].At : Until;
        double Limit = Edge;
        for (int32 Index = 0; Index < Next.Num(); ++Index) {
            const auto &Group = Saved.Statuses[Index];
            if (Group.Period <= 0. || Next[Index] > Group.Remaining || Next[Index] > Edge
                || (bChanging && Next[Index] == Edge)) continue;
            if (First == INDEX_NONE || Next[Index] < Next[First]) {
                if (First != INDEX_NONE) Limit = Next[First];
                First = Index;
            } else {
                Limit = FMath::Min(Limit, Next[Index]);
            }
        }
        if (First == INDEX_NONE) {
            if (!bChanging) break;
            Recover(Edge);
            Regen = Changes[Boundary++].Health;
            continue;
        }

        // Integrate the uninterrupted part of a source's drain in one step. Never cross another group's
        // first pulse: its ordering, the health cap, and the attribution of the final hit all matter.
        const auto &Group = Saved.Statuses[First];
        const double Start = Next[First];
        Limit = FMath::Min(Limit, Group.Remaining);
        const double Last = FMath::Max(0., FMath::CeilToDouble((Limit - Start) / Group.Period) - 1.);
        Recover(Start);
        const double Damage = Group.bInhibited ? 0. : Group.Damage;
        const double Loss = Damage - Regen * Group.Period;
        const double Before = Health;
        const double Fatal = Before <= Damage ? 0. : Loss > 0. ? FMath::CeilToDouble((Before - Damage) / Loss) : Last + 1.;
        if (Fatal <= Last) {
            LethalGroup = First;
            Elapsed = Start + Fatal * Group.Period;
            Next[First] = Elapsed;
            Health = static_cast<float>(Before - Fatal * Loss);
            return;
        }
        Elapsed = Start + Last * Group.Period;
        Health = static_cast<float>(FMath::Min<double>(Saved.MaxHealth, Before - Last * Loss) - Damage);
        Next[First] = Elapsed + Group.Period;
        if (Next[First] <= Elapsed) Next[First] = TNumericLimits<double>::Max();
    }
    Recover(Until);
}

TOptional<double> FMythicCondition::LethalDeadline() const {
    double End = 0.;
    for (const auto &Group : Statuses) {
        if (Group.Period > 0. && !Group.bInhibited && Group.Damage > 0.f) End = FMath::Max(End, Group.Remaining);
    }
    if (End > 0.) {
        const FMythicStatusProjection Projection(*this, End);
        if (Projection.LethalGroup != INDEX_NONE) return WrittenAt + Projection.Elapsed;
    }
    return {};
}
