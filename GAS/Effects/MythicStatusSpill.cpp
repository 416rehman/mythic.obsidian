#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicTags_GAS.h"

#include "GAS/MythicCombatComponent.h"
#include "Engine/World.h"
#include "GAS/Effects/MythicEffect.h"
#include "GameFramework/GameStateBase.h"
#include "GAS/Life/MythicCondition.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicEffectContext.h"

namespace {
bool IsCapturedStatus(const FMythicEffectSpec &Spec) {
    const auto *Context = Spec.Context.Get();
    const auto *Definition = Context ? Context->GetStatusDefinition() : nullptr;
    return Definition && Context->DamageOrigin == GAS_HIT_PERIODIC && Context->GetSourceObject() == Definition
        && Spec.Def && Definition->EffectToApply.GetDefaultObject() == Spec.Def;
}
}

void UMythicStatusRegistry::RefreshSource(const FMythicEffectSpec &Spec, const UWorld &World) {
    auto *Context = Spec.Context.Get();
    if (!Context || !Context->StatusSource.IsValid()) return;
    auto *Current = Context->GetInstigator();
    if (IsValid(Current) && Current->GetWorld() == &World && !Current->IsActorBeingDestroyed()
        && MythicCombat::FIncidents::Identify(*Current) == Context->StatusSource) return;
    // The source may have no body right now. Its id stays, so its next body gets the credit.
    auto *Resolved = MythicCombat::FIncidents::ResolveSource(World, Context->StatusSource);
    Context->AddInstigator(Resolved, Resolved);
}

bool UMythicStatusRegistry::RemoveMatching(UMythicCombatComponent &System,
        TFunctionRef<bool(const FMythicEffectSpec &)> Matches) {
    if (!System.IsOwnerActorAuthoritative()) return false;
    // Removal can grant another effect or change the avatar. Only claim the original set.
    const TWeakObjectPtr<AActor> Avatar = System.GetAvatarActor();
    const auto Current = [&] { return IsValid(&System) && Avatar.IsValid() && System.GetAvatarActor() == Avatar.Get(); };
    const auto Clock = FMythicVitalSchedule::ForStatus(System);
    if (!Clock) return true;
    TArray<UE::MassAbilities::FEffectHandle, TInlineAllocator<FMythicStatusMeters::Count>> Groups;
    Clock->VisitStatuses(System, [&](const FMythicTimedStatus &Status) {
        if (Matches(*Status.Spec)) Groups.Add(Status.Handle);
    });
    for (const auto Handle : Groups) {
        Clock->RemoveStatus(System, Handle);
        if (!Current()) return false;
    }
    return true;
}

void UMythicStatusRegistry::RemoveGrantedStatuses(UMythicCombatComponent &System, FGameplayTag Tag) {
    RemoveMatching(System, [Tag](const FMythicEffectSpec &Spec) {
        return Spec.Def->GrantedTags.HasTag(Tag);
    });
}

bool UMythicStatusRegistry::ClearCapturedGroups(UMythicCombatComponent &ASC) {
    return RemoveMatching(ASC, IsCapturedStatus);
}

bool UMythicStatusRegistry::CaptureGroups(UMythicCombatComponent &ASC, double Now, TArray<FMythicStatusSpill> &Groups) {
    Groups.Reset();
    if (!ASC.IsOwnerActorAuthoritative() || !ASC.GetWorld()) return false;
    const auto Clock = FMythicVitalSchedule::ForStatus(ASC);
    if (!Clock) return true;
    const auto At = FTimespan::FromSeconds(Now);
    bool bValid = true;
    // The oldest comes first, so a simultaneous lethal pulse still credits the original source.
    Clock->VisitStatuses(ASC, [&](const FMythicTimedStatus &Active) {
        const auto &Phase = Active.Phase;
        const double Remaining = Active.Remaining(At);
        bValid &= Phase.NextPulse > FMath::Min(Phase.Ends, At);
        if (!bValid || Remaining <= 0.) return;
        const auto &Spec = *Active.Spec;
        const auto *Context = Spec.Context.Get();
        const auto *Definition = Context->GetStatusDefinition();
        FMythicStatusSpill Group;
        Group.Remaining = Remaining;
        Group.Period = Phase.Period.GetTotalSeconds();
        Group.FirstPulse = FMath::Clamp((Phase.NextPulse - At).GetTotalSeconds(), 0., Group.Period);
        Group.PulseOrder = Groups.Num();
        Group.Source = Context->StatusSource;
        if (!Group.Source.IsValid()) {
            auto *Actor = Context->GetInstigator();
            Group.bWorldSource = Actor && Actor->IsA<AGameStateBase>();
            if (Actor && !Group.bWorldSource) Group.LocalSource = FObjectKey(Actor);
        }
        Group.Status = Definition->StatusType;
        Group.GrantedState = Definition->GrantedStateTag;
        Group.GrantedTags = Spec.Def->GrantedTags.GetGameplayTagArray();
        Group.SourceTags = Spec.SourceTags;
        Group.Rolls = Context->SourceRolls;
        Group.Branch = Context->RollBranch;
        Group.Reactions = Context->GetReactions();
        Group.Activation = Context->SourceActivationId;
        Group.Stacks = Spec.Stacks;
        Group.Level = Spec.Level;
        Group.Damage = Spec.Read(GAS_SETBYCALLER_STATUS_DAMAGE);
        if (const auto *Control = Spec.Supplied.Find(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE)) Group.Control = *Control;
        bValid = Group.Damage <= 0.f || Group.Period <= 0. || FMythicDamageApplication::CaptureStatusDefense(Spec, ASC, Group);
        Groups.Add(MoveTemp(Group));
    });
    return bValid;
}

bool UMythicStatusRegistry::ResumeGroup(UMythicCombatComponent &ASC, const FMythicStatusSpill &Group,
                                       double Remaining, double Delay) const {
    const auto *Definition = FindStatus(Group.Status);
    const UMythicEffect *Effect = Definition ? Definition->EffectToApply.GetDefaultObject() : nullptr;
    const auto Clock = Recipients.Contains(Effect) ? FMythicVitalSchedule::ForStatus(ASC, true) : nullptr;
    auto *World = ASC.GetWorld();
    // A pulse that coincides with expiry still runs once.
    const bool bExpiresNow = Remaining == 0. && Group.Period > 0. && Delay == 0.;
    if (bExpiresNow) Remaining = Group.Remaining;
    if (!Clock || !World || !ASC.IsOwnerActorAuthoritative() || !Group.Rolls.IsValid() || Group.Stacks <= 0
        || (Effect->StackLimit > 0 && Group.Stacks > Effect->StackLimit)
        || !FMath::IsFinite(Remaining) || Remaining <= 0. || !FMath::IsFinite(Delay) || Delay < 0.) return false;

    // The target can be its own source before its prepared body publishes a new presentation.
    AActor *Target = ASC.GetAvatarActor();
    const bool bSelf = Group.Source.IsValid() && Target && MythicCombat::FIncidents::Identify(*Target) == Group.Source;
    AActor *Source = bSelf ? Target : Group.Source.IsValid() ? MythicCombat::FIncidents::ResolveSource(*World, Group.Source)
        : Group.bWorldSource ? World->GetGameState() : Cast<AActor>(Group.LocalSource.ResolveObjectPtr());
    if (Source && Source->GetWorld() != World) Source = nullptr;
    auto *SourceASC = UMythicCombatComponent::Find(Source);
    const auto Handle = SourceASC ? SourceASC->MakeEffectContext() : FMythicEffectContextHandle::Make();
    auto *Context = Handle.Get();
    Handle.AddInstigator(Source, Group.bWorldSource ? nullptr : Source);
    Handle.AddSourceObject(Definition);
    Context->SetStatusDefinition(Definition);
    Context->DamageOrigin = GAS_HIT_PERIODIC;
    Context->StatusSource = Group.Source;
    Context->SourceRolls = Group.Rolls;
    Context->RollBranch = Group.Branch;
    Context->SourceActivationId = Group.Activation;
    Context->SetReactions(Group.Reactions);

    const float Period = Effect->Period;
    if (Period != Group.Period || Delay > Period) return false;
    const auto Payload = MakeShared<FMythicEffectSpec>(*Effect, Handle, Group.Level);
    auto &Spec = *Payload;
    Spec.SourceTags = Group.SourceTags;
    Spec.Stacks = Group.Stacks;
    Spec.Supplied.Add(GAS_SETBYCALLER_STATUS_DURATION, static_cast<float>(Remaining));
    Spec.Duration = static_cast<float>(Remaining);
    if (Group.Damage > 0.f) Spec.Supplied.Add(GAS_SETBYCALLER_STATUS_DAMAGE, Group.Damage);
    if (Group.Control.IsSet()) Spec.Supplied.Add(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, Group.Control.GetValue());

    // A fresh application would reroll, consume reactions and reteach the status.
    return Clock->ApplyStatus(ASC, Payload, FTimespan::FromSeconds(bExpiresNow ? 0. : Remaining),
        FTimespan::FromSeconds(Period), FTimespan::FromSeconds(Delay));
}
