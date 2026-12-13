#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicTags_GAS.h"

#include "AbilitySystemGlobals.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"

namespace {
bool IsCapturedStatus(const FActiveGameplayEffect &Effect) {
    if (Effect.IsPendingRemove) return false;
    const auto &Spec = Effect.Spec;
    const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
    const auto *Definition = Context ? Context->GetStatusDefinition() : nullptr;
    return Definition && Context->DamageOrigin == GAS_HIT_PERIODIC && Context->GetSourceObject() == Definition
        && Spec.Def && Definition->EffectToApply.GetDefaultObject() == Spec.Def;
}

AActor *FindStatusSource(const UWorld &World, const FMythicEntityId &Id) {
    const auto *Registry = World.GetSubsystem<UMythicEntityPresentationRegistry>();
    FMythicEntityPresentationInstance Instance;
    if (!Registry || !Registry->FindAuthorityInstance(Id, Instance)) return nullptr;
    const auto *Component = Registry->ResolvePresentationComponent(Instance);
    return Component ? Component->GetOwner() : nullptr;
}
}

void UMythicStatusRegistry::RefreshSource(const FGameplayEffectSpec &Spec, const UWorld &World) {
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
    if (!Context || !Context->StatusSource.IsValid()) return;
    auto *Current = Context->GetOriginalInstigator();
    if (IsValid(Current) && Current->GetWorld() == &World && !Current->IsActorBeingDestroyed()) {
        if (const auto *NPC = Cast<AMythicNPCCharacter>(Current)) {
            const auto *Presentation = NPC->GetEntityPresentationComponent_Implementation();
            if (Presentation && !NPC->IsParkedInPool() && NPC->GetNPCDataRef().EntityId == Context->StatusSource
                && Presentation->GetAuthorityEntityId() == Context->StatusSource) return;
        } else if (MythicCombat::FIncidents::Identify(*Current) == Context->StatusSource) {
            return;
        }
    }
    // A missing ASC cannot match another GAS source group. Keep the typed source for its next incarnation.
    auto *Resolved = FindStatusSource(World, Context->StatusSource);
    Context->AddInstigator(Resolved, Resolved);
}

bool UMythicStatusRegistry::ClearCapturedGroups(UMythicAbilitySystemComponent &ASC) {
    if (!ASC.IsOwnerActorAuthoritative()) return false;
    // Removal can synchronously mutate the GAS container. Keep handles, and leave gear, perks and passive grants intact.
    TArray<FActiveGameplayEffectHandle, TInlineAllocator<static_cast<int32>(FMythicConditionValues::EBuildup::Count)>> Previous;
    for (const FActiveGameplayEffect &Effect : &ASC.GetActiveGameplayEffects()) {
        if (IsCapturedStatus(Effect)) Previous.Add(Effect.Handle);
    }
    const TWeakObjectPtr<AActor> Avatar = ASC.GetAvatarActor();
    for (const auto Handle : Previous) {
        if (ASC.GetActiveGameplayEffect(Handle) && !ASC.RemoveActiveGameplayEffect(Handle)) return false;
        if (!IsValid(&ASC) || !Avatar.IsValid() || ASC.GetAvatarActor() != Avatar.Get()) return false;
    }
    return true;
}

bool UMythicStatusRegistry::CaptureGroups(const UMythicAbilitySystemComponent &ASC, double Now, TArray<FMythicStatusSpill> &Groups) {
    Groups.Reset();
    if (!ASC.IsOwnerActorAuthoritative() || !ASC.GetWorld()) return false;
    const float ServerSeconds = ASC.GetWorld()->GetTimeSeconds();
    for (const FActiveGameplayEffect &Effect : &ASC.GetActiveGameplayEffects()) {
        if (!IsCapturedStatus(Effect)) continue;
        const auto &Spec = Effect.Spec;
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
        const auto *Definition = Context->GetStatusDefinition();
        FMythicStatusSpill Group;
        Group.Remaining = Effect.GetTimeRemaining(ServerSeconds);
        if (!ASC.CaptureStatusPhase(Effect.Handle, Now, Group)) return false;
        if (!(Group.Remaining > 0.)) continue;
        Group.Source = Context->StatusSource;
        if (!Group.Source.IsValid()) {
            auto *Actor = Context->GetOriginalInstigator();
            Group.bWorldSource = Actor && Actor->IsA<AGameStateBase>();
            if (Actor && !Group.bWorldSource) Group.LocalSource = FObjectKey(Actor);
        }
        Group.Status = Definition->StatusType;
        Group.GrantedState = Definition->GrantedStateTag;
        Group.SourceTags = *Spec.CapturedSourceTags.GetAggregatedTags();
        Group.Rolls = Context->SourceRolls;
        Group.Branch = Context->RollBranch;
        Group.Generation = Context->ReactionGeneration;
        Group.Activation = Context->SourceActivationId;
        Group.Stacks = Spec.GetStackCount();
        Group.Damage = Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f);
        if (const auto *Control = Spec.SetByCallerTagMagnitudes.Find(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE)) Group.Control = *Control;
        Group.bInhibited = Effect.bIsInhibited;
        if (Group.Damage > 0.f && Group.Period > 0.
            && !UMythicDamageApplication::CaptureStatusDefense(Spec, ASC, Group)) return false;
        Groups.Add(MoveTemp(Group));
    }
    // GAS can swap entries on removal. A simultaneous lethal pulse must still credit the original source.
    if (Groups.Num() > 1) {
        Groups.StableSort([](const FMythicStatusSpill &A, const FMythicStatusSpill &B) { return A.PulseOrder < B.PulseOrder; });
    }
    return true;
}

bool UMythicStatusRegistry::ResumeGroup(UMythicAbilitySystemComponent &ASC, const FMythicStatusSpill &Group,
                                       double Remaining, double Delay) const {
    const auto *Definition = FindStatus(Group.Status);
    const UGameplayEffect *Effect = Definition ? Definition->EffectToApply.GetDefaultObject() : nullptr;
    auto *World = ASC.GetWorld();
    // A pulse coincident with expiry still executes once before GAS removes its group.
    const bool bExpiresNow = Remaining == 0. && Group.Period > 0. && Delay == 0.;
    if (bExpiresNow) Remaining = Group.Remaining;
    if (!Effect || !World || !ASC.IsOwnerActorAuthoritative() || !Group.Rolls.IsValid() || Group.Stacks <= 0
        || (Effect->StackLimitCount > 0 && Group.Stacks > Effect->StackLimitCount)
        || !FMath::IsFinite(Remaining) || Remaining <= 0. || !FMath::IsFinite(Delay) || Delay < 0.) return false;

    // The target can be its own source before its prepared body publishes a new presentation.
    AActor *Target = ASC.GetAvatarActor();
    const bool bSelf = Group.Source.IsValid() && Target && MythicCombat::FIncidents::Identify(*Target) == Group.Source;
    AActor *Source = bSelf ? Target : Group.Source.IsValid() ? FindStatusSource(*World, Group.Source)
        : Group.bWorldSource ? World->GetGameState() : Cast<AActor>(Group.LocalSource.ResolveObjectPtr());
    if (Source && Source->GetWorld() != World) Source = nullptr;
    auto *SourceASC = Source ? ResolveStatusEffectSourceASC(Source, &ASC) : nullptr;
    FGameplayEffectContextHandle Handle = SourceASC ? SourceASC->MakeEffectContext()
        : FGameplayEffectContextHandle(UAbilitySystemGlobals::Get().AllocGameplayEffectContext());
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context) return false;
    Handle.AddInstigator(Source, Source);
    Context->SetInstigatorAbilitySystemComponentForStacking(SourceASC);
    Handle.AddSourceObject(Definition);
    Context->SetStatusDefinition(Definition);
    Context->DamageOrigin = GAS_HIT_PERIODIC;
    Context->StatusSource = Group.Source;
    Context->SourceRolls = Group.Rolls;
    Context->RollBranch = Group.Branch;
    Context->SourceActivationId = Group.Activation;
    Context->ReactionGeneration = Group.Generation;

    FGameplayEffectSpec Spec(Effect, Handle, 1.f);
    float Period = 0.f;
    if (!PrepareStatusPeriod(Spec, ASC, Period) || Period != Group.Period || Delay > Period) return false;
    Spec.CapturedSourceTags.GetActorTags() = Group.SourceTags;
    Spec.SetStackCount(Group.Stacks);
    Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DURATION, static_cast<float>(Remaining));
    Spec.SetDuration(static_cast<float>(Remaining), true);
    if (Group.Damage > 0.f) Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, Group.Damage);
    if (Group.Control.IsSet()) Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, Group.Control.GetValue());

    // Resume an existing group directly in GAS. A fresh application would reroll, consume reactions and reteach it.
    auto Applied = SourceASC && SourceASC != &ASC ? SourceASC->ApplyGameplayEffectSpecToTarget(Spec, &ASC)
                                                : ASC.ApplyGameplayEffectSpecToSelf(Spec);
    if (!Applied.IsValid()) return false;
    if (Group.bInhibited) Applied = ASC.SetActiveGameplayEffectInhibit(MoveTemp(Applied), true, false);
    if (!ASC.GetActiveGameplayEffect(Applied)) return false;
    ASC.TrackStatusPulse(Applied, Period, Delay, bExpiresNow);
    return true;
}
