#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicTags_GAS.h"

#include "AbilitySystemGlobals.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicGameplayEffectContext.h"

namespace {
bool IsCapturedStatus(const FGameplayEffectSpec &Spec) {
    const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
    const auto *Definition = Context ? Context->GetStatusDefinition() : nullptr;
    return Definition && Context->DamageOrigin == GAS_HIT_PERIODIC && Context->GetSourceObject() == Definition
        && Spec.Def && Definition->EffectToApply.GetDefaultObject() == Spec.Def;
}
}

void UMythicStatusRegistry::RefreshSource(const FGameplayEffectSpec &Spec, const UWorld &World) {
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
    if (!Context || !Context->StatusSource.IsValid()) return;
    auto *Current = Context->GetOriginalInstigator();
    if (IsValid(Current) && Current->GetWorld() == &World && !Current->IsActorBeingDestroyed()
        && MythicCombat::FIncidents::Identify(*Current) == Context->StatusSource) return;
    // A missing ASC cannot match another GAS source group. Keep the typed source for its next incarnation.
    auto *Resolved = MythicCombat::FIncidents::ResolveSource(World, Context->StatusSource);
    Context->AddInstigator(Resolved, Resolved);
}

bool UMythicStatusRegistry::RemoveMatching(UAbilitySystemComponent &System,
        TFunctionRef<bool(const FGameplayEffectSpec &)> Matches) {
    if (!System.IsOwnerActorAuthoritative()) return false;
    // Removal can grant another effect or change the avatar. Only claim the original set.
    const TWeakObjectPtr<AActor> Avatar = System.GetAvatarActor();
    const auto Current = [&] { return IsValid(&System) && Avatar.IsValid() && System.GetAvatarActor() == Avatar.Get(); };
    TArray<FActiveGameplayEffectHandle, TInlineAllocator<FMythicStatusMeters::Count>> Applied;
    for (const FActiveGameplayEffect &Effect : &System.GetActiveGameplayEffects()) {
        if (!Effect.IsPendingRemove && Effect.Spec.Def && Matches(Effect.Spec)) Applied.Add(Effect.Handle);
    }
    if (const auto Native = FMythicVitalSchedule::ForStatus(System)) {
        TArray<UE::MassAbilities::FEffectHandle, TInlineAllocator<FMythicStatusMeters::Count>> Groups;
        Native->VisitStatuses(System, [&](const FMythicTimedStatus &Status) {
            if (Matches(*Status.Spec.Data)) Groups.Add(Status.Handle);
        });
        for (const auto Handle : Groups) {
            Native->RemoveStatus(System, Handle);
            if (!Current()) return false;
        }
    }
    for (const auto Handle : Applied) {
        if (System.GetActiveGameplayEffect(Handle) && !System.RemoveActiveGameplayEffect(Handle)) return false;
        if (!Current()) return false;
    }
    return true;
}

void UMythicStatusRegistry::RemoveGrantedStatuses(UAbilitySystemComponent &System, FGameplayTag Tag) {
    RemoveMatching(System, [Tag](const FGameplayEffectSpec &Spec) {
        return Spec.Def->GetGrantedTags().HasTag(Tag) || Spec.DynamicGrantedTags.HasTag(Tag);
    });
}

bool UMythicStatusRegistry::ClearCapturedGroups(UMythicAbilitySystemComponent &ASC) {
    return RemoveMatching(ASC, IsCapturedStatus);
}

bool UMythicStatusRegistry::CaptureGroups(const UMythicAbilitySystemComponent &ASC, double Now, TArray<FMythicStatusSpill> &Groups) {
    Groups.Reset();
    if (!ASC.IsOwnerActorAuthoritative() || !ASC.GetWorld()) return false;
    const float ServerSeconds = ASC.GetWorld()->GetTimeSeconds();
    TArray<uint64, TInlineAllocator<FMythicStatusMeters::Count>> Order;
    const auto Capture = [&](const FGameplayEffectSpec &Spec, FMythicStatusSpill &Group, uint64 Applied, bool bInhibited) {
        if (Group.Remaining <= 0.) return true;
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
        const auto *Definition = Context->GetStatusDefinition();
        Group.PulseOrder = Order.Add(Applied);
        Group.Source = Context->StatusSource;
        if (!Group.Source.IsValid()) {
            auto *Actor = Context->GetOriginalInstigator();
            Group.bWorldSource = Actor && Actor->IsA<AGameStateBase>();
            if (Actor && !Group.bWorldSource) Group.LocalSource = FObjectKey(Actor);
        }
        Group.Status = Definition->StatusType;
        Group.GrantedState = Definition->GrantedStateTag;
        Group.GrantedTags = Spec.Def->GetGrantedTags().GetGameplayTagArray();
        Group.SourceTags = *Spec.CapturedSourceTags.GetAggregatedTags();
        Group.Rolls = Context->SourceRolls;
        Group.Branch = Context->RollBranch;
        Group.Reactions = Context->GetReactions();
        Group.Activation = Context->SourceActivationId;
        Group.Stacks = Spec.GetStackCount();
        Group.Level = Spec.GetLevel();
        Group.Damage = Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f);
        if (const auto *Control = Spec.SetByCallerTagMagnitudes.Find(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE)) Group.Control = *Control;
        Group.bInhibited = bInhibited;
        if (Group.Damage > 0.f && Group.Period > 0.
            && !UMythicDamageApplication::CaptureStatusDefense(Spec, ASC, Group)) return false;
        Groups.Add(MoveTemp(Group));
        return true;
    };
    if (const auto Native = FMythicVitalSchedule::ForStatus(ASC)) {
        const auto At = FTimespan::FromSeconds(Now);
        bool bValid = true;
        Native->VisitStatuses(ASC, [&](const FMythicTimedStatus &Active) {
            if (!bValid) return;
            const auto &Phase = Active.Phase;
            if (!Active.bInhibited && Phase.NextPulse <= Phase.Ends && Phase.NextPulse <= At) {
                bValid = false;
                return;
            }
            FMythicStatusSpill Group;
            Group.Remaining = Active.Remaining(At);
            Group.Period = Phase.Period.GetTotalSeconds();
            Group.FirstPulse = FMath::Clamp((Phase.NextPulse - At).GetTotalSeconds(), 0., Group.Period);
            bValid = Capture(*Active.Spec.Data, Group, Active.Handle.ApplicationOrder(), Active.bInhibited);
        });
        if (!bValid) return false;
    }
    for (const FActiveGameplayEffect &Effect : &ASC.GetActiveGameplayEffects()) {
        if (Effect.IsPendingRemove || !IsCapturedStatus(Effect.Spec)) continue;
        FMythicStatusSpill Group;
        Group.Remaining = Effect.GetTimeRemaining(ServerSeconds);
        uint64 Applied = 0;
        if (!ASC.CaptureStatusPhase(Effect.Handle, Now, Group, &Applied)
            || !Capture(Effect.Spec, Group, Applied, Effect.bIsInhibited)) return false;
    }
    // GAS can swap entries on removal. A simultaneous lethal pulse must still credit the original source.
    if (Groups.Num() > 1) {
        Groups.StableSort([&](const FMythicStatusSpill &A, const FMythicStatusSpill &B) {
            return Order[A.PulseOrder] < Order[B.PulseOrder];
        });
        for (int32 Index = 0; Index < Groups.Num(); ++Index) Groups[Index].PulseOrder = Index;
    }
    return true;
}

bool UMythicStatusRegistry::ResumeGroup(UMythicAbilitySystemComponent &ASC, const FMythicStatusSpill &Group,
                                       double Remaining, double Delay) const {
    const auto *Definition = FindStatus(Group.Status);
    const UGameplayEffect *Effect = Definition ? Definition->EffectToApply.GetDefaultObject() : nullptr;
    auto *World = ASC.GetWorld();
    // A pulse that coincides with expiry still runs once.
    const bool bExpiresNow = Remaining == 0. && Group.Period > 0. && Delay == 0.;
    if (bExpiresNow) Remaining = Group.Remaining;
    if (!Effect || !World || !ASC.IsOwnerActorAuthoritative() || !Group.Rolls.IsValid() || Group.Stacks <= 0
        || (Effect->StackLimitCount > 0 && Group.Stacks > Effect->StackLimitCount)
        || !FMath::IsFinite(Remaining) || Remaining <= 0. || !FMath::IsFinite(Delay) || Delay < 0.) return false;

    // The target can be its own source before its prepared body publishes a new presentation.
    AActor *Target = ASC.GetAvatarActor();
    const bool bSelf = Group.Source.IsValid() && Target && MythicCombat::FIncidents::Identify(*Target) == Group.Source;
    AActor *Source = bSelf ? Target : Group.Source.IsValid() ? MythicCombat::FIncidents::ResolveSource(*World, Group.Source)
        : Group.bWorldSource ? World->GetGameState() : Cast<AActor>(Group.LocalSource.ResolveObjectPtr());
    if (Source && Source->GetWorld() != World) Source = nullptr;
    auto *SourceASC = Source ? ResolveStatusEffectSourceASC(Source, &ASC) : nullptr;
    FGameplayEffectContextHandle Handle = SourceASC ? SourceASC->MakeEffectContext()
        : FGameplayEffectContextHandle(UAbilitySystemGlobals::Get().AllocGameplayEffectContext());
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context) return false;
    Handle.AddInstigator(Source, Group.bWorldSource ? nullptr : Source);
    Context->SetInstigatorAbilitySystemComponentForStacking(SourceASC);
    Handle.AddSourceObject(Definition);
    Context->SetStatusDefinition(Definition);
    Context->DamageOrigin = GAS_HIT_PERIODIC;
    Context->StatusSource = Group.Source;
    Context->SourceRolls = Group.Rolls;
    Context->RollBranch = Group.Branch;
    Context->SourceActivationId = Group.Activation;
    Context->SetReactions(Group.Reactions);

    FGameplayEffectSpec Spec(Effect, Handle, Group.Level);
    float Period = 0.f;
    if (!PrepareStatusPeriod(Spec, ASC, Period) || Period != Group.Period || Delay > Period) return false;
    Spec.CapturedSourceTags.GetActorTags() = Group.SourceTags;
    Spec.SetStackCount(Group.Stacks);
    Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DURATION, static_cast<float>(Remaining));
    Spec.SetDuration(static_cast<float>(Remaining), true);
    if (Group.Damage > 0.f) Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, Group.Damage);
    if (Group.Control.IsSet()) Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, Group.Control.GetValue());

    // A fresh application would reroll, consume reactions and reteach the status.
    if (Period > 0.f && !Group.bInhibited && !ObservesApplication(ASC, SourceASC)) {
        if (auto Native = StatusClock(ASC, Spec)) {
            Spec.CaptureAttributeDataFromTarget(&ASC);
            const FGameplayEffectSpecHandle Payload(new FGameplayEffectSpec(MoveTemp(Spec)));
            return Native->ApplyStatus(ASC, Payload, FTimespan::FromSeconds(bExpiresNow ? 0. : Remaining),
                FTimespan::FromSeconds(Period), FTimespan::FromSeconds(Delay));
        }
    }
    auto Applied = SourceASC && SourceASC != &ASC ? SourceASC->ApplyGameplayEffectSpecToTarget(Spec, &ASC)
                                                : ASC.ApplyGameplayEffectSpecToSelf(Spec);
    if (!Applied.IsValid()) return false;
    if (Group.bInhibited) Applied = ASC.SetActiveGameplayEffectInhibit(MoveTemp(Applied), true, false);
    if (!ASC.GetActiveGameplayEffect(Applied)) return false;
    ASC.TrackStatusPulse(Applied, Period, Delay, bExpiresNow);
    return true;
}
