#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/Abilities/MythicAbilityActionTypes.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusRoll.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"
#include "Tests/Combat/MythicTestBody.h"
#include "Tests/GAS/MythicEffectStudy.h"

namespace MythicStatusStudy {
using namespace MythicEffectStudy;
using FLife = UMythicAttributeSet_Life;
using FDefense = UMythicAttributeSet_Defense;
using FOffense = UMythicAttributeSet_Offense;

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
    const auto Read = [&](const FGameplayAttribute &Attribute) {
        Data->Stats.Add(Attribute, Sender ? Sender->GetNumericAttribute(Attribute)
            : Attribute.GetNumericValue(Attribute.GetAttributeSetClass()->GetDefaultObject<UAttributeSet>()));
    };
    Read(FOffense::GetPowerAttribute());
    for (const auto &Attribute : UMythicStatusRegistry::ScalingAttributes()) Read(Attribute);
    return Data;
}

inline FGameplayEffectContextHandle Origin(const TSharedRef<FMythicAbilityActionSource> &Data,
                                            const MythicCombat::FHitRollKey &Key, uint32 Branch) {
    auto Snapshot = MakeShared<FMythicAbilityActionSnapshot>();
    Snapshot->Source = Data;
    auto *Cause = new FMythicGameplayEffectContext();
    FGameplayEffectContextHandle Parent(Cause);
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
          GrantedTags(Status.EffectToApply.GetDefaultObject()->GetGrantedTags().GetGameplayTagArray()),
          Period(Status.EffectToApply.GetDefaultObject()->Period.GetValueAtLevel(1.f)),
          Limit(Status.EffectToApply.GetDefaultObject()->GetStackLimitCount()) {}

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

inline bool Compose(FMythicStatusSpill &Row, FGameplayEffectSpec &Spec, const UMythicStatusEffectDefinition &Status,
                    float Duration, double Elapsed, const MythicCombat::FHitRollKey &Key,
                    const TSharedRef<FMythicAbilityActionSource> &Data, uint32 Branch) {
    const auto *Effect = Status.EffectToApply.GetDefaultObject();
    const auto Parent = Origin(Data, Key, Branch);
    auto *Child = new FMythicGameplayEffectContext();
    FGameplayEffectContextHandle Context(Child);
    Child->SetStatusDefinition(&Status);
    Context.AddSourceObject(&Status);
    Child->SourceRolls = Key;
    Child->SourceActivationId = Key.IncidentId;
    Child->DamageOrigin = GAS_HIT_PERIODIC;
    Child->StatusSource = Row.Source;
    FGameplayEffectSpec Next(Effect, Context, 1.f);
    if (!UMythicStatusRegistry::ComposeMagnitudes(Next, Row.Stacks ? &Spec : nullptr, Parent, Duration, nullptr)) return false;
    FMythicStatusAmounts Values;
    Values.Branch = Child->RollBranch;
    Values.Damage = Next.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f);
    Values.Duration = Next.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DURATION, false, 0.f);
    if (const auto *Control = Next.SetByCallerTagMagnitudes.Find(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE)) Values.Control = *Control;
    if (!FPeriodicStatus(Status).Record(Row, Key, Elapsed, Values)) return false;
    Next.SetStackCount(Row.Stacks);
    Spec = MoveTemp(Next);
    return true;
}
}

#endif
