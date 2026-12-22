#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicTags_GAS.h"
#include "Settings/MythicCombatSettings.h"

FMythicDamagePayment FMythicTargetDamageRules::ProjectPulse(TConstArrayView<FMythicStatusSpill> Statuses,
        const FMythicStatusSpill &Group, const UMythicCombatSettings &Settings, float Shield, double Start, double &Limit) const {
    if (Group.bInhibited) return {};
    bool bFortified = false;
    bool bInvincible = false;
    FMythicControlMagnitudes Fear{true, Settings.MaxControlReduction, Settings.MinControlMultiplier};
    // Temporary grants leave with the old body. Only a status retained in the handoff can affect later damage.
    for (const auto &Active : Statuses) {
        if (Active.bInhibited || Active.Remaining < Start
            || (Active.Remaining == Start && Active.PulseOrder < Group.PulseOrder)) continue;
        const bool bFear = Active.Grants(GAS_DEBUFF_TERRIFIED);
        const bool bFortify = Active.Grants(GAS_BUFF_FORTIFY);
        const bool bImmune = Active.Grants(GAS_BUFF_INVINCIBLE);
        if (!bFear && !bFortify && !bImmune) continue;
        if (bFear) Fear.Add(Active.Control.Get(-1.f));
        bFortified |= bFortify;
        bInvincible |= bImmune;
        Limit = FMath::Min(Limit, Active.Remaining);
    }
    if (Blocks(bInvincible)) return {};
    float Factor = Fear.Resolve(Settings.TerrifiedDamageBonus);
    if (bFortified) Factor *= FMath::Max(0.f, 1.f - Settings.FortifyDamageReduction);
    const float Amount = Scale(Group.Damage, Group.Incoming, Factor);
    return Settle(Amount, Group.ArmorMitigation, Settings.MinChipDamage, Shield);
}

FMythicStatusProjection::FMythicStatusProjection(const FMythicCondition &Saved, double Until)
    : FMythicStatusProjection(Saved, Saved.Statuses, Saved.Recovery, Until) {}

FMythicStatusProjection::FMythicStatusProjection(const FMythicConditionValues &Saved, TConstArrayView<FMythicStatusSpill> Statuses,
                                                const FMythicRecovery &Recovery, double Until, bool bNextPulse)
    : Health(Saved.Health.Value), Shield(Saved.Shield.Value) {
    if (Statuses.IsEmpty()) {
        Health = Recovery.Read(Saved.Health, Until, Saved.MaxHealth, &FMythicRecovery::FChange::Health);
        Shield = Saved.Shield.Read(Until, Saved.MaxShield);
        Elapsed = Until;
        return;
    }
    const auto &Settings = *GetDefault<UMythicCombatSettings>();
    const auto *Origin = Settings.DamageOrigins.Find(GAS_HIT_PERIODIC);
    Next.Reserve(Statuses.Num());
    for (const auto &Group : Statuses) Next.Add(Group.FirstPulse);

    double Regen = Saved.Health.PerSecond;
    int32 Boundary = 0;
    const auto &Changes = Recovery.Changes;
    const auto Recover = [&](double To) {
        Health = static_cast<float>(FMath::Min<double>(Saved.MaxHealth, Health + Regen * (To - Elapsed)));
        Shield = static_cast<float>(FMath::Min<double>(Saved.MaxShield, Shield + Saved.Shield.PerSecond * (To - Elapsed)));
        Elapsed = To;
    };
    for (;;) {
        int32 First = INDEX_NONE;
        const bool bChanging = Changes.IsValidIndex(Boundary) && Changes[Boundary].At <= Until;
        const double Edge = bChanging ? Changes[Boundary].At : Until;
        double Limit = Edge;
        for (int32 Index = 0; Index < Next.Num(); ++Index) {
            const auto &Group = Statuses[Index];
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
        const auto &Group = Statuses[First];
        const double Start = Next[First];
        Limit = FMath::Min(Limit, Group.Remaining);
        Recover(Start);
        const auto Cost = Origin
            ? FMythicTargetDamageRules{*Origin}.ProjectPulse(Statuses, Group, Settings, Shield, Start, Limit)
            : FMythicDamagePayment{};
        if (bNextPulse) {
            DueGroup = First;
            Payment = Cost;
            return;
        }
        const float Paid = Cost.Total;
        const float Absorbed = Cost.Shield;
        double Last = FMath::Max(0., FMath::CeilToDouble((Limit - Start) / Group.Period) - 1.);
        const double ShieldGain = Saved.Shield.PerSecond * Group.Period;
        if (Origin && Origin->bShield && Paid > 0.f && Last > 0.) {
            // Split only when the shield will stop paying in full or the first partial payment differs
            // from the amount that regenerates between later pulses.
            if (Absorbed == Paid && ShieldGain < Paid) {
                Last = FMath::Min(Last, FMath::FloorToDouble((Shield - Paid) / (Paid - ShieldGain)));
            } else if (Absorbed < Paid && Absorbed != static_cast<float>(FMath::Min<double>(Saved.MaxShield, ShieldGain))) {
                Last = 0.;
            }
        }
        const auto ShieldBefore = [&](double Offset) {
            if (Offset > 0. && Absorbed < Paid && Origin && Origin->bShield) return Absorbed;
            return static_cast<float>(FMath::Clamp(Shield + Offset * (ShieldGain - Absorbed), 0., static_cast<double>(Saved.MaxShield)));
        };
        const double Damage = Cost.Health();
        const double Loss = Damage - Regen * Group.Period;
        const double Before = Health;
        const double Fatal = Before <= Damage ? 0. : Loss > 0. ? FMath::CeilToDouble((Before - Damage) / Loss) : Last + 1.;
        if (Fatal <= Last) {
            DueGroup = LethalGroup = First;
            Elapsed = Start + Fatal * Group.Period;
            Next[First] = Elapsed;
            Health = static_cast<float>(Before - Fatal * Loss);
            Shield = ShieldBefore(Fatal);
            Payment = Cost;
            return;
        }
        Elapsed = Start + Last * Group.Period;
        Health = static_cast<float>(FMath::Min<double>(Saved.MaxHealth, Before - Last * Loss) - Damage);
        Shield = FMath::Max(0.f, ShieldBefore(Last) - Absorbed);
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
