#include "GAS/Effects/MythicConditionCheckpoint.h"

#include "GAS/Effects/MythicEffect.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "Mythic.h"

namespace {
enum EConditionFlags : uint8 {
    Revivable = 1 << 0,
    HasControlHistory = 1 << 1,
    HasControlImmunity = 1 << 2
};

bool SerializeConditionId(FArchive &Ar, FMythicEntityId &Id) {
    bool bValid = false;
    return Id.NetSerialize(Ar, nullptr, bValid) && bValid && !Ar.IsError();
}

bool ConditionCountFits(FArchive &Ar, int32 Count, int64 MinimumBytes) {
    return !Ar.IsError() && Count >= 0 && (!Ar.IsLoading()
        || (Ar.Tell() <= Ar.TotalSize() && Count <= (Ar.TotalSize() - Ar.Tell()) / MinimumBytes));
}

enum EStatusFlags : uint8 {
    HasReactionPath = 1 << 7
};

bool SerializeReactionPath(FArchive &Ar, FMythicReactionPath &Path) {
    int32 Count = Path.Num();
    Ar << Count;
    if (Count == 0 || !ConditionCountFits(Ar, Count, sizeof(FGuid) + sizeof(int32))) return false;

    auto SerializeStep = [&](FMythicReactionStep &Step) {
        if (!SerializeConditionId(Ar, Step.Owner) || !SerializeConditionId(Ar, Step.Other)) return false;
        Ar << Step.Id.Source << Step.Id.Definition << Step.Id.Clause << Step.Tag;
        return !Ar.IsError() && !Step.Id.Definition.IsNone() && Step.Id.Clause >= INDEX_NONE && !Step.Tag.IsNone();
    };
    if (Ar.IsSaving()) {
        bool bValid = true;
        Path.VisitNewestFirst([&](FMythicReactionStep Step) { bValid = bValid && SerializeStep(Step); });
        return bValid;
    }

    TArray<FMythicReactionStep> Steps;
    for (int32 Index = 0; Index < Count; ++Index) {
        if (!SerializeStep(Steps.AddDefaulted_GetRef())) return false;
    }
    for (int32 Index = Count - 1; Index >= 0; --Index) {
        if (!Path.TryAppend(Steps[Index])) return false;
    }
    return true;
}

bool SerializeSourceTags(FArchive &Ar, FGameplayTagContainer &Tags) {
    int32 Count = Tags.Num();
    Ar << Count;
    if (!ConditionCountFits(Ar, Count, sizeof(int32))) return false;
    if (Ar.IsLoading()) {
        for (int32 Index = 0; Index < Count; ++Index) {
            FGameplayTag Tag;
            Ar << Tag;
            if (Ar.IsError() || !Tag.IsValid() || Tags.HasTagExact(Tag)) return false;
            Tags.AddTag(Tag);
        }
    } else {
        for (auto Tag : Tags) Ar << Tag;
    }
    return !Ar.IsError();
}

bool SerializeStatusGroup(FArchive &Ar, FMythicStatusSpill &Group) {
    Ar << Group.Status << Group.GrantedState << Group.Incoming << Group.ArmorMitigation;
    if (!SerializeConditionId(Ar, Group.Source)) return false;
    uint8 Flags = Group.Reactions.Num() ? HasReactionPath : 0;
    Ar << Group.Rolls.IncidentId << Group.Rolls.HitIndex << Group.Activation << Group.Branch << Flags
       << Group.Stacks << Group.PulseOrder << Group.Level << Group.Damage << Group.Control << Group.Remaining << Group.Period
       << Group.FirstPulse << Group.bWorldSource << Group.bInhibited;

    if ((Flags & HasReactionPath) && !SerializeReactionPath(Ar, Group.Reactions)) return false;
    return SerializeSourceTags(Ar, Group.SourceTags);
}

bool SerializeRunningEffect(FArchive &Ar, FMythicRunningEffect &Effect) {
    uint8 Flags = Effect.Reactions.Num() ? HasReactionPath : 0;
    int32 Count = Effect.Amounts.Num();
    Effect.Definition.SerializePath(Ar);
    Effect.Origin.SerializePath(Ar);
    Ar << Effect.DamageOrigin << Effect.Level << Effect.Stacks << Effect.Duration
       << Effect.Remaining << Effect.Period << Effect.UntilPulse << Flags << Count;
    if (!ConditionCountFits(Ar, Count, sizeof(float))) return false;
    if (Ar.IsLoading()) Effect.Amounts.SetNumUninitialized(Count);
    for (float &Amount : Effect.Amounts) Ar << Amount;
    if ((Flags & HasReactionPath) && !SerializeReactionPath(Ar, Effect.Reactions)) return false;
    return SerializeSourceTags(Ar, Effect.SourceTags);
}

bool SerializeCondition(FArchive &Ar, FMythicCondition &Row) {
    if (!SerializeConditionId(Ar, Row.Subject) || !Row.Subject.IsValid()) return false;
    auto Gauge = [&Ar](FMythicRateAttribute &Rate) { Ar << Rate.Value << Rate.PerSecond; };
    Ar << Row.WrittenAt << Row.MaxHealth << Row.MaxShield << Row.MaxStamina << Row.Strain << Row.StrikesTaken
       << Row.EffectivePressure << Row.MovementMultiplier << Row.Concealment << Row.Noise;
    Gauge(Row.Health);
    Gauge(Row.Shield);
    Gauge(Row.Stamina);
    Gauge(Row.Needs.Nourishment);
    Gauge(Row.Needs.Hydration);
    Ar << Row.Needs.MaxNourishment << Row.Needs.MaxHydration << Row.Needs.Warmth << Row.Needs.Wetness << Row.Needs.StatusMask;
    for (float &Value : Row.Buildups) Ar << Value;

    uint8 PhaseRaw = static_cast<uint8>(Row.Life.Phase);
    uint8 bHasDownedBy = Row.Life.DownedBy.IsValid() ? 1u : 0u;
    uint8 Flags = Row.Life.bRevivable ? Revivable : 0;
    if (!Row.Recovery.Controls.IsEmpty()) Flags |= HasControlHistory;
    if (Row.Recovery.ImmuneUntil > 0.) Flags |= HasControlImmunity;
    Ar << PhaseRaw << bHasDownedBy << Flags << Row.Life.BleedOutAt << Row.Life.InCombatUntil;
    if (Ar.IsLoading()) {
        if (Ar.IsError() || PhaseRaw > static_cast<uint8>(EMythicLifePhase::Dead) || bHasDownedBy > 1
            || (Flags & ~(Revivable | HasControlHistory | HasControlImmunity)) != 0) {
            return false;
        }
        Row.Life.Phase = static_cast<EMythicLifePhase>(PhaseRaw);
        Row.Life.bRevivable = (Flags & Revivable) != 0;
        Row.Life.DownedBy.Reset();
    }
    if (bHasDownedBy && !SerializeConditionId(Ar, Row.Life.DownedBy)) {
        return false;
    }

    if (Flags & HasControlImmunity) Ar << Row.Recovery.ImmuneUntil;
    if (Flags & HasControlHistory) {
        auto &Controls = Row.Recovery.Controls;
        int32 Count = Controls.Num();
        Ar << Count;
        if (!ConditionCountFits(Ar, Count, sizeof(int32) + sizeof(double)) || Count == 0) return false;
        for (int32 Index = 0; Index < Count; ++Index) {
            auto &Control = Ar.IsLoading() ? Controls.AddDefaulted_GetRef() : Controls[Index];
            Ar << Control.Status << Control.Track.TriggersInWindow << Control.Track.WindowStartTime;
            if (Ar.IsError()) return false;
        }
    }
    int32 Changes = Row.Recovery.Changes.Num();
    Ar << Changes;
    if (!ConditionCountFits(Ar, Changes, sizeof(double) + 2 * sizeof(float))) return false;
    for (int32 Index = 0; Index < Changes; ++Index) {
        auto &Change = Ar.IsLoading() ? Row.Recovery.Changes.AddDefaulted_GetRef() : Row.Recovery.Changes[Index];
        Ar << Change.At << Change.Health << Change.Stamina;
        if (Ar.IsError()) return false;
    }
    int32 Groups = Row.Statuses.Num();
    Ar << Groups;
    if (!ConditionCountFits(Ar, Groups, 2 * sizeof(FGuid))) return false;
    for (int32 Index = 0; Index < Groups; ++Index) {
        auto &Group = Ar.IsLoading() ? Row.Statuses.AddDefaulted_GetRef() : Row.Statuses[Index];
        if (!SerializeStatusGroup(Ar, Group)) return false;
    }
    int32 Running = Row.Running.Num();
    Ar << Running;
    if (!ConditionCountFits(Ar, Running, 4 * sizeof(FTimespan))) return false;
    for (int32 Index = 0; Index < Running; ++Index) {
        auto &Effect = Ar.IsLoading() ? Row.Running.AddDefaulted_GetRef() : Row.Running[Index];
        if (!SerializeRunningEffect(Ar, Effect)) return false;
    }
    return true;
}
}

FMythicCondition &FMythicConditionCheckpoint::Add(const FMythicEntityId &Id) {
    check(Id.IsValid() && !BySubject.Contains(Id));
    BySubject.Add(Id, Rows.Num());
    auto &Row = Rows.AddDefaulted_GetRef();
    Row.Subject = Id;
    return Row;
}

bool FMythicConditionCheckpoint::Take(const FMythicEntityId &Id, FMythicCondition &Out) {
    int32 Slot;
    if (!BySubject.RemoveAndCopyValue(Id, Slot)) return false;
    Out = MoveTemp(Rows[Slot]);
    Rows.RemoveAtSwap(Slot, 1, EAllowShrinking::No);
    if (Rows.IsValidIndex(Slot)) BySubject.FindChecked(Rows[Slot].Subject) = Slot;
    return true;
}

void FMythicConditionCheckpoint::Serialize(FArchive &Ar) {
    int32 Version = SaveVersion;
    int32 Count = Rows.Num();
    Ar << Version << Count;
    if (Version != SaveVersion || !ConditionCountFits(Ar, Count, sizeof(FGuid))) {
        Ar.SetError();
        return;
    }
    if (Ar.IsSaving()) {
        for (auto &Row : Rows) {
            if (!SerializeCondition(Ar, Row)) {
                Ar.SetError();
                return;
            }
        }
        return;
    }
    Rows.Reset();
    BySubject.Reset();
    for (int32 Index = 0; Index < Count; ++Index) {
        auto &Row = Rows.AddDefaulted_GetRef();
        if (!SerializeCondition(Ar, Row) || BySubject.Contains(Row.Subject)) {
            Ar.SetError();
            return;
        }
        BySubject.Add(Row.Subject, Index);
    }
}

bool FMythicConditionCheckpoint::Prepare(FMythicCondition &Row, const UMythicStatusRegistry *Statuses, double Epoch) {
    const auto ValidRate = [](const FMythicRateAttribute &Rate) {
        return FMath::IsFinite(Rate.Value) && Rate.Value >= 0.f && FMath::IsFinite(Rate.PerSecond);
    };
    if (!Row.Subject.IsValid() || Row.StrikesTaken < 0 || !FMath::IsWithinInclusive(Row.WrittenAt, 0., Epoch)
        || !FMath::IsFinite(Row.EffectivePressure) || Row.EffectivePressure < 0.f
        || !FMath::IsFinite(Row.MovementMultiplier) || Row.MovementMultiplier < 0.f
        || !FMath::IsFinite(Row.Concealment) || !FMath::IsFinite(Row.Noise)
        || !ValidRate(Row.Health) || !ValidRate(Row.Shield) || !ValidRate(Row.Stamina)
        || !ValidRate(Row.Needs.Nourishment) || !ValidRate(Row.Needs.Hydration)
        || !FMath::IsFinite(Row.MaxHealth) || Row.MaxHealth < Row.Health.Value
        || !FMath::IsFinite(Row.MaxShield) || Row.MaxShield < Row.Shield.Value || Row.Shield.PerSecond < 0.f
        || !FMath::IsFinite(Row.MaxStamina) || Row.MaxStamina < Row.Stamina.Value || Row.Stamina.PerSecond < 0.f
        || !FMath::IsFinite(Row.Needs.MaxNourishment) || Row.Needs.MaxNourishment < Row.Needs.Nourishment.Value
        || !FMath::IsFinite(Row.Needs.MaxHydration) || Row.Needs.MaxHydration < Row.Needs.Hydration.Value
        || !FMath::IsFinite(Row.Needs.Warmth) || !FMath::IsFinite(Row.Needs.Wetness) || !FMath::IsFinite(Row.Strain)
        || (!Row.IsSet() && (!Row.Statuses.IsEmpty() || !Row.Running.IsEmpty() || !Row.Recovery.IsEmpty()))) return false;
    const auto &History = Row.Recovery;
    if (!FMath::IsFinite(History.ImmuneUntil) || (History.ImmuneUntil != 0. && History.ImmuneUntil <= Row.WrittenAt)) return false;
    TSet<FGameplayTag> Seen;
    for (const auto &Control : History.Controls) {
        const auto *Definition = Statuses ? Statuses->FindStatus(Control.Status) : nullptr;
        if (!Definition || !Definition->bHardCrowdControl || Control.Track.TriggersInWindow <= 0
            || !FMath::IsWithinInclusive(Control.Track.WindowStartTime, 0., Row.WrittenAt)) return false;
        bool bDuplicate;
        Seen.Add(Control.Status, &bDuplicate);
        if (bDuplicate) return false;
    }
    for (const float Value : Row.Buildups) if (!FMath::IsFinite(Value) || Value < 0.f) return false;
    if (static_cast<uint8>(Row.Life.Phase) > static_cast<uint8>(EMythicLifePhase::Dead)
        || !FMath::IsFinite(Row.Life.BleedOutAt) || Row.Life.BleedOutAt < 0.0
        || !FMath::IsFinite(Row.Life.InCombatUntil) || Row.Life.InCombatUntil < 0.0) {
        return false;
    }
    double Last = 0.;
    for (const auto &Change : Row.Recovery.Changes) {
        if (!FMath::IsFinite(Change.At) || Change.At < Last || !FMath::IsFinite(Change.Health)
            || !FMath::IsFinite(Change.Stamina)) return false;
        Last = Change.At;
    }
    for (auto &Group : Row.Statuses) {
        const auto *Definition = Statuses ? Statuses->FindStatus(Group.Status) : nullptr;
        const auto *Effect = Definition ? Definition->EffectToApply.GetDefaultObject() : nullptr;
        if (!Effect || !Group.Rolls.IsValid() || Group.Stacks <= 0
            || (Effect->StackLimit > 0 && Group.Stacks > Effect->StackLimit)
            || (Group.bWorldSource && Group.Source.IsValid())
            || !FMath::IsFinite(Group.Level) || Group.Level <= 0.f
            || (Definition->bWorldExposure && !Group.bWorldSource)
            || !FMath::IsFinite(Group.Damage) || Group.Damage < 0.f
            || Group.GrantedState != Definition->GrantedStateTag || !FMath::IsFinite(Group.Incoming) || Group.Incoming < 0.f
            || !FMath::IsWithinInclusive(Group.ArmorMitigation, 0.f, 1.f)
            || (Group.Control.IsSet() && !FMath::IsFinite(Group.Control.GetValue()))
            || !FMath::IsFinite(Group.Remaining) || Group.Remaining <= 0.
            || !FMath::IsFinite(Group.Period) || Group.Period != Effect->Period
            || !FMath::IsWithinInclusive(Group.FirstPulse, 0., Group.Period)) return false;
        Group.GrantedTags = Effect->GrantedTags.GetGameplayTagArray();
    }
    for (const auto &Effect : Row.Running) {
        if (!FMath::IsFinite(Effect.Level) || Effect.Level <= 0.f || Effect.Stacks <= 0
            || Effect.Duration <= FTimespan::Zero() || Effect.Remaining <= FTimespan::Zero() || Effect.Period < FTimespan::Zero()
            || Effect.UntilPulse < FTimespan::Zero() || Effect.UntilPulse > Effect.Period
            || Effect.Amounts.ContainsByPredicate([](float Amount) { return !FMath::IsFinite(Amount); })) return false;
    }
    // A patch can remove a potion or change what it does. That must not cost anyone the world.
    Row.Running.RemoveAll([&Row](FMythicRunningEffect &Effect) {
        if (Effect.Load()) return false;
        UE_LOG(Myth, Warning, TEXT("%s loses %s. The effect is gone or has changed since the save."),
            *Row.Subject.ToDebugString(), *Effect.Definition.ToString());
        return true;
    });
    return true;
}
