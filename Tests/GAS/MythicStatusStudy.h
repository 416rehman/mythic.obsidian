#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/Abilities/MythicAbilityActionTypes.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusRoll.h"
#include "GAS/MythicEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Effects/MythicEffect.h"
#include "Stats/MythicStatRules.h"
#include "Tests/Combat/MythicTestBody.h"
#include "Tests/GAS/MythicEffectStudy.h"
#include "Stats/MythicTags_Stats.h"

namespace MythicStatusStudy {
using namespace MythicEffectStudy;

inline UMythicCombatComponent *Reference(FCohort &Group, int32 Subject) {
    auto *ASC = Group.Fixture.Combatant();
    auto *Actor = ASC->GetOwner();
    auto *Life = NewObject<UMythicLifeComponent>(Actor);
    Actor->AddInstanceComponent(Life);
    Life->RegisterComponent();
    Life->BindEntityIdentity(Group.Subjects[Subject].Id);
    Life->InitializeWithAbilitySystem(ASC);
    FMythicTestBody::Join(*ASC);
    return ASC;
}

inline TSharedRef<FMythicAbilityActionSource> Capture(const UMythicCombatComponent *Sender) {
    auto Data = MakeShared<FMythicAbilityActionSource>();
    const auto Read = [&](const FMythicStat &Attribute) {
        Data->Stats.Add(Attribute, Sender ? Sender->GetStat(Attribute) : FMythicStatRules::GetDefault(Attribute));
    };
    Read(STAT_POWER);
    for (const auto &Attribute : UMythicStatusRegistry::GetStats().Scaling) Read(Attribute);
    return Data;
}

inline FMythicEffectContextHandle Origin(const TSharedRef<FMythicAbilityActionSource> &Data,
                                            const MythicCombat::FHitRollKey &Key, uint32 Branch) {
    auto Snapshot = MakeShared<FMythicAbilityActionSnapshot>();
    Snapshot->Source = Data;
    const auto Parent = FMythicEffectContextHandle::Make();
    auto *Cause = Parent.Get();
    Cause->ActionSnapshot = Snapshot;
    Cause->SourceRolls = Key;
    Cause->SourceActivationId = Key.IncidentId;
    Cause->RollBranch = Branch;
    return Parent;
}

struct FPeriodicStatus {
    FGameplayTag Type;
    FGameplayTag State;
    FMythicStatusSpill::FStates GrantedTags;
    float Period;
    int32 Limit;

    explicit FPeriodicStatus(const UMythicStatusEffectDefinition &Status)
        : Type(Status.StatusType), State(Status.GrantedStateTag),
          GrantedTags(Status.EffectToApply.GetDefaultObject()->GrantedTags.GetGameplayTagArray()),
          Period(Status.EffectToApply.GetDefaultObject()->Period),
          Limit(Status.EffectToApply.GetDefaultObject()->StackLimit) {}

    bool Record(FMythicStatusSpill &Row, const MythicCombat::FHitRollKey &Key, double At, const FMythicStatusAmounts &Values) const {
        Row.Status = Type;
        Row.GrantedState = State;
        Row.GrantedTags = GrantedTags;
        Row.Activation = Key.IncidentId;
        Row.Rolls = Key;
        Row.Branch = Values.Branch;
        Row.Period = Period;
        if (!Row.Stacks) Row.FirstPulse = At + Period;
        if (!Limit || Row.Stacks < Limit) ++Row.Stacks;
        Row.Damage = Values.Damage;
        Row.Control = Values.Control;
        Row.Remaining = At + Values.Duration;
        return Row.Damage > 0.f && Row.Remaining >= Row.FirstPulse;
    }
};

inline bool Compose(FMythicStatusSpill &Row, FMythicEffectSpec &Spec, const UMythicStatusEffectDefinition &Status,
                    float Duration, double Elapsed, const MythicCombat::FHitRollKey &Key,
                    const TSharedRef<FMythicAbilityActionSource> &Data, uint32 Branch) {
    const auto *Effect = Status.EffectToApply.GetDefaultObject();
    const auto Parent = Origin(Data, Key, Branch);
    const auto Context = FMythicEffectContextHandle::Make();
    auto *Child = Context.Get();
    Child->SetStatusDefinition(&Status);
    Context.AddSourceObject(&Status);
    Child->SourceRolls = Key;
    Child->SourceActivationId = Key.IncidentId;
    Child->DamageOrigin = GAS_HIT_PERIODIC;
    Child->StatusSource = Row.Source;
    FMythicEffectSpec Next(*Effect, Context, 1.f);
    if (!UMythicStatusRegistry::ComposeMagnitudes(Next, Row.Stacks ? &Spec : nullptr, Parent, Duration, nullptr)) return false;
    FMythicStatusAmounts Values;
    Values.Branch = Child->RollBranch;
    Values.Damage = Next.Read(GAS_SETBYCALLER_STATUS_DAMAGE);
    Values.Duration = Next.Read(GAS_SETBYCALLER_STATUS_DURATION);
    if (const auto *Control = Next.Supplied.Find(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE)) Values.Control = *Control;
    if (!FPeriodicStatus(Status).Record(Row, Key, Elapsed, Values)) return false;
    Next.Stacks = Row.Stacks;
    Spec = MoveTemp(Next);
    return true;
}
}

#endif
