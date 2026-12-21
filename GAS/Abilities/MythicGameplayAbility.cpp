

#include "MythicGameplayAbility.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "MythicGA_Rune.h"
#include "Progression/Skills/MythicSkillComponent.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "AbilitySystemLog.h"
#include "Animation/AnimMontage.h"
#include "Mythic.h"
#include "MythicAbilityCost.h"
#include "MythicDamageContainer.h"
#include "GAS/MythicAbilitySourceInterface.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicAbilityTagRelationshipMapping.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "MassEntitySubsystem.h"
#include "Settings/MythicCombatSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "GAS/MythicTags_GAS.h"
#include "Physics/PhysicalMaterialWithTags.h"
#include "Player/MythicPlayerController.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/Inventory/Fragments/ItemFragment.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GameplayEffect.h"
#include "Engine/World.h"
#include "Engine/OverlapResult.h"
#include "MythicChargeState.h"
#include "TimerManager.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "Player/MythicPlayerState.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/GameStateBase.h"
#include "GenericTeamAgentInterface.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "GAS/Combat/MythicCombatDispatchTrace.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicGameplayAbility)

#define ENSURE_ABILITY_IS_INSTANTIATED_OR_RETURN(FunctionName, ReturnValue)																				\
{																																						\
    if (!ensure(IsInstantiated()))																														\
    {																																					\
        ABILITY_LOG(Error, TEXT("%s: " #FunctionName " cannot be called on a non-instanced ability. Check the instancing policy."), *GetPathName());	\
        return ReturnValue;																																\
    }																																					\
}
class UMythicTargetType;

UMythicGameplayAbility::UMythicGameplayAbility(const FObjectInitializer &ObjectInitializer) {
    ReplicationPolicy = EGameplayAbilityReplicationPolicy::ReplicateNo;
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
    NetSecurityPolicy = EGameplayAbilityNetSecurityPolicy::ClientOrServer;

    ActivationPolicy = EMythicAbilityActivationPolicy::OnInputTriggered;
    ActivationGroup = EMythicAbilityActivationGroup::Independent;
}

bool UMythicGameplayAbility::CanRemainGrantedWhilePooled() const {
    // Strike slots block event triggers while parked. Owned-tag triggers and charges carry occupant state.
    if (IsActive() || bIsAbilityEnding || ActiveHarmScope || AreChargesEnabled()
        || ActivationPolicy == EMythicAbilityActivationPolicy::OnSpawn) return false;
    if (!bHasGrantHooks.IsSet()) {
        const auto *Type = GetClass();
        bHasGrantHooks = AbilityTriggers.ContainsByPredicate([](const FAbilityTriggerData &Trigger) {
            return Trigger.TriggerSource != EGameplayAbilityTriggerSource::GameplayEvent;
        }) || Type->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UMythicGameplayAbility, K2_OnAbilityAdded))
            || Type->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UMythicGameplayAbility, K2_OnAbilityRemoved))
            || Type->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UMythicGameplayAbility, K2_OnAvatarSet));
    }
    return !bHasGrantHooks.GetValue();
}

void UMythicGameplayAbility::TryActivateAbilityOnSpawn(const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilitySpec &Spec) const {
    if (ActorInfo && !Spec.IsActive() && (ActivationPolicy == EMythicAbilityActivationPolicy::OnSpawn)) {
        UAbilitySystemComponent *ASC = ActorInfo->AbilitySystemComponent.Get();
        const AActor *AvatarActor = ActorInfo->AvatarActor.Get();

        if (ASC && AvatarActor && !AvatarActor->GetTearOff() && (AvatarActor->GetLifeSpan() <= 0.0f)) {
            const bool bIsLocalExecution = (NetExecutionPolicy == EGameplayAbilityNetExecutionPolicy::LocalPredicted) || (NetExecutionPolicy ==
                EGameplayAbilityNetExecutionPolicy::LocalOnly);
            const bool bIsServerExecution = (NetExecutionPolicy == EGameplayAbilityNetExecutionPolicy::ServerOnly) || (NetExecutionPolicy ==
                EGameplayAbilityNetExecutionPolicy::ServerInitiated);

            const bool bClientShouldActivate = ActorInfo->IsLocallyControlled() && bIsLocalExecution;
            const bool bServerShouldActivate = ActorInfo->IsNetAuthority() && bIsServerExecution;

            if (bClientShouldActivate || bServerShouldActivate) {
                ASC->TryActivateAbility(Spec.Handle);
            }
        }
    }
}

void UMythicGameplayAbility::OnAvatarSet(const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilitySpec &Spec) {
    Super::OnAvatarSet(ActorInfo, Spec);

    TryActivateAbilityOnSpawn(ActorInfo, Spec);

    K2_OnAvatarSet();
}

FMythicDamageContainerSpec UMythicGameplayAbility::MakeDamageContainerSpec(const FMythicDamageContainer &Container, int32 OverrideGameplayLevel) {
    return PrepareDamage(Container, OverrideGameplayLevel, EDamageDispatch::Stored);
}

FMythicDamageContainerSpec UMythicGameplayAbility::PrepareDamage(
        const FMythicDamageContainer &Container, int32 OverrideGameplayLevel, EDamageDispatch Dispatch) {
    FMythicDamageContainerSpec ReturnSpec;

    if (OverrideGameplayLevel == INDEX_NONE) {
        OverrideGameplayLevel = GetAbilityLevel();
    }
    UAbilitySystemComponent *OwningASC = GetAbilitySystemComponentFromActorInfo();
    const FGameplayAbilityActorInfo *ActorInfo = GetCurrentActorInfo();
    if (!OwningASC || !ActorInfo || !CurrentSpecHandle.IsValid()) {
        UE_LOG(Myth, Error,
               TEXT("UMythicGameplayAbility::MakeDamageContainerSpec: no active spec/actor info/owning ASC"));
        return ReturnSpec;
    }
    // Preserve the active ability, exact SourceObject (the live item fragment), ability-source metadata, and
    // effect causer. Building a generic ASC context here silently strips the provenance that weapon procs,
    // attribution, combat telemetry, and downstream execution calculations rely on.
    ReturnSpec.EffectContextHandle = MakeEffectContext(CurrentSpecHandle, ActorInfo);
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(ReturnSpec.EffectContextHandle);
    if (GetCurrentSourceObject() == ActorInfo->AvatarActor.Get() && (!Context || Context->DamageOrigin != GAS_HIT_NATURALATTACK)) {
        if (const auto *Weapon = FMythicNpcCombat::AttackWeapon(GetCurrentSourceObject(), GetClass())) {
            ReturnSpec.EffectContextHandle.AddSourceObject(Weapon);
        }
    }

    if (Container.DamageCalculationEffect) {
        if (Dispatch != EDamageDispatch::Stored
            && UMythicDamageCalculation::CanResolveSourceDirectly(*OwningASC, Container.DamageCalculationEffect.GetDefaultObject())) {
            ReturnSpec.DeferredCalculationEffect = Container.DamageCalculationEffect.GetDefaultObject();
            ReturnSpec.DeferredCalculationLevel = OverrideGameplayLevel;
        }
        else {
            ReturnSpec.DamageCalculationEffectSpec = OwningASC->MakeOutgoingSpec(
                Container.DamageCalculationEffect, OverrideGameplayLevel, ReturnSpec.EffectContextHandle);
        }
    }
    else {
        UE_LOG(Myth, Error, TEXT("UMythicGameplayAbility::MakeDamageContainerSpec: Container.DamageCalculationEffect is null"));
    }

    if (!Container.DamageApplicationEffect) {
        UE_LOG(Myth, Error, TEXT("UMythicGameplayAbility::MakeDamageContainerSpec: Container.DamageApplicationEffect is null"));
    } else if (Dispatch == EDamageDispatch::MassOnly) {
        ReturnSpec.MassApplication = Container.DamageApplicationEffect.GetDefaultObject();
    } else {
        ReturnSpec.DamageApplicationEffectSpec = OwningASC->MakeOutgoingSpec(
            Container.DamageApplicationEffect, OverrideGameplayLevel, ReturnSpec.EffectContextHandle);
    }

    if (Context && !Context->ActionSnapshot) {
        if (const auto *Attack = Cast<UAttackFragment>(Context->GetSourceObject())) {
            Attack->AppendActionFacets(Context->ActionFacets);
            if (const auto *Item = Attack->GetOwningItemInstance()) {
                Item->AppendTypeTags(Context->ActionFacets, ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
            }
        } else if (const auto *Skill = Cast<UMythicGA_Skill>(this)) {
            Context->ActionFacets.AppendTags(Skill->GetSkillClassification());
        }
    }

    if (!ReturnSpec.DamageCalculationEffectSpec.IsValid() && !ReturnSpec.DamageApplicationEffectSpec.IsValid()) return ReturnSpec;
    FGameplayTagContainer ScratchContextTags;
    const FGameplayTagContainer &ContextTags = GetCachedAbilityContextTags(ScratchContextTags);
    for (auto *Spec : {&ReturnSpec.DamageCalculationEffectSpec, &ReturnSpec.DamageApplicationEffectSpec}) {
        if (!Spec->IsValid()) continue;
        Spec->Data->AppendDynamicAssetTags(ContextTags);
        if (Context && !Context->ActionFacets.IsEmpty()) {
            Spec->Data->AppendDynamicAssetTags(Context->ActionFacets);
        }
    }
    return ReturnSpec;
}

namespace {
AActor *FirstDamageTarget(const FGameplayAbilityTargetDataHandle &TargetData) {
    const auto FirstActor = [](const auto &Actors) -> AActor * {
        for (const auto &Weak : Actors) {
            if (AActor *Actor = Weak.Get()) {
                return Actor;
            }
        }
        return nullptr;
    };
    for (const auto &Entry : TargetData.Data) {
        if (!Entry.IsValid()) {
            continue;
        }
        AActor *Target = nullptr;
        if (const auto *Hit = Entry->GetHitResult()) {
            Target = Hit->GetActor();
        } else if (Entry->GetScriptStruct() == FGameplayAbilityTargetData_ActorArray::StaticStruct()) {
            Target = FirstActor(static_cast<const FGameplayAbilityTargetData_ActorArray &>(*Entry).TargetActorArray);
        } else {
            Target = FirstActor(Entry->GetActors());
        }
        if (Target) {
            return Target;
        }
    }
    return nullptr;
}
}

int32 UMythicGameplayAbility::DispatchCombatEvent(UAbilitySystemComponent &Source, FGameplayEventData &Event,
        const FMythicStrikeTarget *Target) {
    const bool bPreHit = Event.EventTag == GAS_EVENT_DMG_PRE;
    const auto *Listeners = bPreHit && Target ? Source.GenericGameplayEventCallbacks.Find(Event.EventTag) : nullptr;
    if (Target && (!bPreHit || (Listeners && Listeners->IsBound()))) {
        auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event.ContextHandle);
        auto *World = Source.GetWorld();
        auto *Living = World ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
        auto *Mass = Living ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
        MythicMassCombat::FEventTarget Participant;
        if (Context && Mass && Living->MassCombat().Describe(Mass->GetMutableEntityManager(), *Target, Participant)) {
            TGuardValue<const MythicMassCombat::FEventTarget *> Scope(Context->MassParticipant, &Participant);
            Event.TargetTags = Participant.Tags;
            return Source.HandleGameplayEvent(Event.EventTag, &Event);
        }
    }
    return Source.HandleGameplayEvent(Event.EventTag, &Event);
}

void UMythicGameplayAbility::SendEvent(AActor *PrimaryTarget, const FGameplayAbilityTargetDataHandle &TargetData,
                                       FGameplayEffectContextHandle EffectContextHandle, FGameplayTag EventTag,
                                       const FGameplayTagContainer *PrebuiltContextTags, const FMythicStrikeTarget *MassTarget) {
    if (!EventTag.IsValid()) {
        UE_LOG(Myth, Warning, TEXT("UMythicGameplayAbility::SendEvent: EventTag is not valid"));
        return;
    }

    auto SourceASC = GetAbilitySystemComponentFromActorInfo();
    FGameplayEventData EventData;
    EventData.Instigator = SourceASC->GetAvatarActor();
    EventData.TargetData = TargetData;
    EventData.ContextHandle = EffectContextHandle;
    if (PrebuiltContextTags) {
        EventData.InstigatorTags = *PrebuiltContextTags;
    }
    else {
        FGameplayTagContainer ScratchContextTags;
        EventData.InstigatorTags = GetCachedAbilityContextTags(ScratchContextTags);
    }

    EventData.Target = PrimaryTarget;
    EventData.EventTag = EventTag;
    const int32 activations = DispatchCombatEvent(*SourceASC, EventData, MassTarget);
    UE_LOG(Myth, Verbose, TEXT("%s event sent to source %d abilities"), *EventTag.ToString(), activations);
}

TArray<FActiveGameplayEffectHandle> UMythicGameplayAbility::ApplyDamageContainerSpec(const FMythicDamageContainerSpec &ContainerSpec) {
    return ApplyConfirmedDamage(ContainerSpec, {});
}

namespace {
void WithMassSource(const FMythicEntityId &Attacker, UAbilitySystemComponent &ASC, const FMythicGameplayEffectContext &Context,
        const FMythicMassDamageSource *Damage, const FGameplayEffectAttributeCaptureSpecContainer *Captures,
        TFunctionRef<void(MythicMassCombat::FAttack &)> Apply) {
    auto *Avatar = ASC.GetAvatarActor();
    if (!IsValid(Avatar) || !Avatar->HasAuthority() || UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar) != Attacker) return;
    const auto *Snapshot = Context.ActionSnapshot.Get();
    const auto *Source = Snapshot ? Snapshot->Source.Get() : nullptr;
    if (Snapshot && !Source) return;
    FGameplayTagContainer Scratch;
    if (!Damage && !Source) {
        ASC.GetOwnedGameplayTags(Scratch);
        Scratch.AppendTags(Context.ActionFacets);
    }
    const auto &Tags = Source ? Source->GetEvaluationTags(Context.ActionFacets, Scratch)
        : Damage ? *Damage->Tags.GetAggregatedTags() : Scratch;
    const auto Read = [&](const FGameplayAttribute &Attribute, const FGameplayTagContainer &TargetTags) {
        float Value = 0.f;
        if (Source) return Source->EvaluateStat(Attribute, Tags, &TargetTags, Value) ? Value : 0.f;
        FAggregatorEvaluateParameters Evaluation;
        Evaluation.SourceTags = &Tags;
        Evaluation.TargetTags = &TargetTags;
        if (Captures) {
            const FGameplayEffectAttributeCaptureDefinition Key(Attribute, EGameplayEffectAttributeCaptureSource::Source, false);
            const auto *Capture = Captures->FindCaptureSpecByDefinition(Key, true);
            if (Capture && Context.Evaluate(*Capture, Evaluation, Value)) return Value;
        }
        return Context.ReadSource(ASC, Attribute, Evaluation, Value) ? Value : 0.f;
    };
    const auto &Weapon = Damage && !Source ? Damage->DynamicTags : FGameplayTagContainer::EmptyContainer;
    const auto &Facets = Damage && !Source ? Damage->Tags.GetSpecTags() : Context.ActionFacets;
    MythicMassCombat::FAttack Attack{Attacker, Avatar->GetActorLocation(), Tags, Weapon, Facets,
        Damage ? Context.DamageOrigin : GAS_HIT_SKILL.GetTag(), Read};
    Attack.Activation = Context.SourceActivationId;
    Attack.Branch = Context.RollBranch;
    Attack.Reactions = Context.GetReactions();
    if (Source) {
        const MythicMassCombat::FAction Action{Source->StateTags, Context.SourceRolls, Snapshot->RolledDamage,
            Context.ActionShare, Snapshot->bScaleWithPrimaryStats};
        Attack.Action = &Action;
        if (Source->StateTags.HasTag(GAS_DEBUFF_WEAKENED)) Attack.Control = Source->ControlDamageMultiplier;
        Apply(Attack);
    } else {
        if (Damage && Tags.HasTag(GAS_DEBUFF_WEAKENED)) {
            Attack.Control = UMythicStatusRegistry::GetControlReductionMultiplier(&ASC, GAS_DEBUFF_WEAKENED,
                GetDefault<UMythicCombatSettings>()->WeakenedDamagePenalty);
        }
        Apply(Attack);
    }
}
}

MythicCombat::FHitRollKey UMythicGameplayAbility::ApplyMassContact(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
        const FMythicMassContact &Contact, const FMythicEntityId &Attacker, const MythicCombat::FHitRollKey &Reserved,
        UAbilitySystemComponent &ASC, const FGameplayEffectContextHandle &Handle, FMythicMassDamageSource &Damage,
        const FGameplayEffectAttributeCaptureSpecContainer *Captures) {
    auto *Avatar = ASC.GetAvatarActor();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context || !IsValid(Avatar) || !FMythicHarmScope::Allows(Handle, Avatar->GetWorld(), Attacker, Contact.Target.Id)
        || (Context->DamageOrigin != GAS_HIT_DIRECTWEAPON && Context->DamageOrigin != GAS_HIT_SKILL)) return {};
    bool bSecondary = false;
    if (!Context->ActionSnapshot) {
        if (!UMythicDamageApplication::ValidateWeapon(Handle.GetSourceObject(), Damage.DynamicTags, bSecondary)) return {};
        // Earlier contacts can change the attacker's state. A committed cast keeps its original tags.
        Damage.Refresh(Handle);
    }
    MythicMassCombat::FReceipt Receipt;
    WithMassSource(Attacker, ASC, *Context, &Damage, Captures, [&](MythicMassCombat::FAttack &Attack) {
        Attack.bSecondary = bSecondary;
        Attack.Intents = &Context->HitIntents;
        Attack.Overrides = &Context->IntentOverrides;
        Attack.Bonus = Context->GetBonusDamageMultiplier();
        Combat.Receive(Manager, Attack, Contact, Reserved, Receipt);
    });
    if (Receipt.Key.IsValid() && IsValid(Avatar) && ASC.GetAvatarActor() == Avatar) {
        UMythicAttributeSet_Life::ReportMassHit(ASC, Handle, &Damage, Contact, Receipt);
    }
    return Receipt.Key;
}

void UMythicGameplayAbility::ApplyMassStatus(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
        const FMythicStrikeTarget &Target, const FMythicEntityId &Attacker, const MythicCombat::FHitRollKey &Key,
        UAbilitySystemComponent &ASC, const FMythicGameplayEffectContext &Context, FGameplayTag Status, float Duration, TOptional<float> Gain) {
    const auto Resistance = MythicCombat::FHitRolls(Key).Roll(MythicCombat::ERollLane::ResistSkillStatus);
    WithMassSource(Attacker, ASC, Context, nullptr, nullptr, [&](const MythicMassCombat::FAttack &Attack) {
        Combat.ApplyStatus(Manager, Attack, Target, Status, Duration, Key, Resistance, Gain);
    });
}

bool UMythicGameplayAbility::ResolveHitEquipment(FMythicGameplayEffectContext &Context, UAbilitySystemComponent *Source) const {
    if (Context.ActionSnapshot) return true;
    auto *Owner = Source ? Source->GetOwner() : nullptr;
    const auto *Affixes = Owner ? Owner->FindComponentByClass<UMythicAffixApplicationComponent>() : nullptr;
    if (!Affixes) {
        Context.HitBases.Reset();
        return true;
    }
    if (Affixes->ResolveHitBases(Context.ActionFacets, GetAssetTags(), Context.HitBases)) return true;
    UE_LOG(Myth, Error, TEXT("Unable to evaluate equipped rolls for %s"), *GetName());
    return false;
}

TArray<FActiveGameplayEffectHandle> UMythicGameplayAbility::ApplyConfirmedDamage(
        const FMythicDamageContainerSpec &ContainerSpec, TConstArrayView<FMythicMassContact> MassContacts) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ApplyDamageContainerSpec);
    TArray<FActiveGameplayEffectHandle> AllEffects;

    if (!CurrentActorInfo || !CurrentActorInfo->IsNetAuthority()) {
        return AllEffects;
    }

    AllEffects.Reserve(1 + ContainerSpec.TargetsHandle.Num());
    if (!ContainerSpec.DamageCalculationEffectSpec.IsValid() && !ContainerSpec.DeferredCalculationEffect) {
        UE_LOG(Myth, Error, TEXT("UMythicGameplayAbility::ApplyDamageContainerSpec: ContainerSpec.DamageCalculationEffectSpec is null"));
        return AllEffects;
    }
    FGameplayTagContainer ScratchContextTags;
    const FGameplayTagContainer &ContextTags = GetCachedAbilityContextTags(ScratchContextTags);
    const auto *Application = ContainerSpec.DamageApplicationEffectSpec.Data.Get();
    FMythicMassDamageSource Damage;
    FGameplayEffectAttributeCaptureSpecContainer LiveCaptures;
    if (!MassContacts.IsEmpty()) {
        const auto &Handle = ContainerSpec.EffectContextHandle;
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
        if (!Context) return AllEffects;
        if (Application) {
            if (!Damage.Capture(Application->Def, Handle, Application->GetDynamicAssetTags())) return AllEffects;
        } else {
            auto *Source = GetAbilitySystemComponentFromActorInfo();
            if (!Source || ContainerSpec.TargetsHandle.Num() != 0) return AllEffects;
            FGameplayTagContainer Tags = ContextTags;
            Tags.AppendTags(Context->ActionFacets);
            if (!Damage.Capture(ContainerSpec.MassApplication, Handle, MoveTemp(Tags))) return AllEffects;
            for (const auto &Def : GetDefault<UMythicDamageApplication>()->GetAttributeCaptureDefinitions()) {
                if (Def.AttributeSource == EGameplayEffectAttributeCaptureSource::Source) LiveCaptures.AddCaptureDefinition(Def);
            }
            LiveCaptures.CaptureAttributes(Source, EGameplayEffectAttributeCaptureSource::Source);
        }
    }

    bool bCalculated = false;
    MythicCombat::FHitRollKey Reserved;
    const auto Calculate = [&](AActor *Primary) {
        auto *Source = GetAbilitySystemComponentFromActorInfo();
        auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(ContainerSpec.EffectContextHandle);
        if (Context) {
            if (!ResolveHitEquipment(*Context, Source)) return false;
            Context->SourceRolls = Reserved.IsValid() ? Reserved : MythicCombat::ReserveHit(GetAvatarActorFromActorInfo(), Primary);
            Context->HitRolls = {};
        }
        const auto &Calculation = ContainerSpec.DamageCalculationEffectSpec;
        if (Calculation.IsValid()) {
            AllEffects.Push(Source && UMythicDamageCalculation::TryResolveSource(*Source, Calculation)
                                ? FActiveGameplayEffectHandle::GetInstantExecutedHandle()
                                : K2_ApplyGameplayEffectSpecToOwner(Calculation));
        }
        else {
            const auto &SpecTags = Application ? Application->CapturedSourceTags.GetSpecTags() : Damage.Tags.GetSpecTags();
            if (Source && Context
                && UMythicDamageCalculation::ResolveLiveSource(*Source, *Context, SpecTags, ContainerSpec.DeferredCalculationEffect)) {
                AllEffects.Push(FActiveGameplayEffectHandle::GetInstantExecutedHandle());
            }
            else if (Source && ContainerSpec.DeferredCalculationEffect) {
                const int32 Level = ContainerSpec.DeferredCalculationLevel == INDEX_NONE
                    ? GetAbilityLevel()
                    : ContainerSpec.DeferredCalculationLevel;
                const FGameplayEffectSpecHandle FallbackSpec = Source->MakeOutgoingSpec(
                    ContainerSpec.DeferredCalculationEffect->GetClass(), Level, ContainerSpec.EffectContextHandle);
                if (FallbackSpec.IsValid()) {
                    if (!SpecTags.IsEmpty()) {
                        FallbackSpec.Data->AppendDynamicAssetTags(SpecTags);
                    }
                    AllEffects.Push(K2_ApplyGameplayEffectSpecToOwner(FallbackSpec));
                }
                else {
                    AllEffects.Push(FActiveGameplayEffectHandle());
                }
            }
            else {
                AllEffects.Push(FActiveGameplayEffectHandle());
            }
        }
        return AllEffects.Last().WasSuccessfullyApplied();
    };

    if (ContainerSpec.TargetsHandle.Num() > 0 || !MassContacts.IsEmpty()) {
        TOptional<FMythicHarmScope> LocalHarm;
        const auto *Targets = &ContainerSpec.TargetsHandle;
        FGameplayAbilityTargetDataHandle Revalidated;
        if (!ActiveHarmScope || ActiveHarmScope->bApplying) {
            // Blueprint can hold a spec across a roster change. Filter before Dmg.Pre can trigger other effects.
            const AActor *Source = GetAvatarActorFromActorInfo();
            LocalHarm.Emplace(*this, Source);
            const auto Refused = [&](const TWeakObjectPtr<AActor> &Actor) {
                return !Actor.IsValid() || !FMythicHarmScope::Admit(*this, Source, Actor.Get());
            };
            for (const auto &Entry : Targets->Data) {
                if (!Entry.IsValid()) {
                    continue;
                }
                if (const auto *Hit = Entry->GetHitResult()) {
                    if (!Refused(Hit->GetActor())) {
                        Revalidated.Data.Add(Entry);
                    }
                    continue;
                }
                auto Actors = Entry->GetActors();
                const int32 Removed = Actors.RemoveAll(Refused);
                if (!Actors.IsEmpty()) {
                    if (!Removed) {
                        Revalidated.Data.Add(Entry);
                    } else if (Entry->GetScriptStruct() == FGameplayAbilityTargetData_ActorArray::StaticStruct()) {
                        auto *Group = new FGameplayAbilityTargetData_ActorArray();
                        Group->TargetActorArray = MoveTemp(Actors);
                        Revalidated.Add(Group);
                    }
                }
            }
            Targets = &Revalidated;
        }
        TGuardValue<bool> Applying(ActiveHarmScope->bApplying, true);
        FMythicHarmScope::Bind(*this, ContainerSpec.EffectContextHandle);
        auto *Primary = FirstDamageTarget(*Targets);
        auto *SourceASC = GetAbilitySystemComponentFromActorInfo();
        auto *World = GetWorld();
        auto *Living = !MassContacts.IsEmpty() && World ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
        auto *Mass = Living ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
        if (!Mass || !SourceASC) MassContacts = {};
        const auto Attacker = MassContacts.IsEmpty() ? FMythicEntityId{}
            : UMythicCombatRelationshipLibrary::ResolveEntityId(SourceASC->GetAvatarActor());
        while (!MassContacts.IsEmpty() && (!Primary || MassContacts[0].ActorsBefore == 0)) {
            Reserved = Living->MassCombat().Reserve(Mass->GetMutableEntityManager(), Attacker, MassContacts[0].Target);
            if (Reserved.IsValid()) {
                Primary = nullptr;
                break;
            }
            MassContacts = MassContacts.RightChop(1);
        }
        if (Primary || Reserved.IsValid()) {
            ActiveHarmScope->PendingTarget = Primary;
            if (!Calculate(Primary)) {
                return AllEffects;
            }
            bCalculated = true;
            auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(ContainerSpec.EffectContextHandle);
            if (Context) Context->bDamagePreDispatched = true;
            if (Context && Reserved.IsValid()) {
                TGuardValue<FMythicEntityId> TargetId(Context->MassTarget, MassContacts[0].Target.Id);
                SendEvent(nullptr, *Targets, ContainerSpec.EffectContextHandle, GAS_EVENT_DMG_PRE, &ContextTags, &MassContacts[0].Target);
            } else {
                SendEvent(Primary, *Targets, ContainerSpec.EffectContextHandle, GAS_EVENT_DMG_PRE, &ContextTags);
            }
        }

        if (!Application && !Damage.Effect) {
            UE_LOG(Myth, Error, TEXT("UMythicGameplayAbility::ApplyDamageContainerSpec: ContainerSpec.DamageApplicationEffectSpec is null"));
        }
        else if (Application && Targets->Data.Num() == 1 && MassContacts.IsEmpty()) {
            const auto &Target = Targets->Data[0];
            if (Target.IsValid() && CanApplyDamageContainerTarget(*Target)) {
                ContainerSpec.DamageApplicationEffectSpec.Data->RecaptureSourceActorTags();
                AllEffects.Append(ApplyGameplayEffectSpecToTarget(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo,
                                                                  ContainerSpec.DamageApplicationEffectSpec, *Targets));
            }
        }
        else {
            FGameplayAbilityTargetDataHandle SingleTarget;
            if (Targets->Num() > 0) SingleTarget.Data.Reserve(1);
            const auto ApplyActor = [&](int32 I) {
                const auto &Target = Targets->Data[I];
                if (!Target.IsValid() || !CanApplyDamageContainerTarget(*Target)) return;
                // Dmg.Pre and earlier hits can change source tags. GAS already copies the spec and context per target.
                ContainerSpec.DamageApplicationEffectSpec.Data->RecaptureSourceActorTags();
                SingleTarget.Data.Reset();
                SingleTarget.Data.Add(Target);
                AllEffects.Append(ApplyGameplayEffectSpecToTarget(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo,
                                                                  ContainerSpec.DamageApplicationEffectSpec, SingleTarget));
            };
            const auto ApplyMass = [&](const FMythicMassContact &Contact) {
                if (!bCalculated || !IsValid(SourceASC)) return;
                const auto Key = ApplyMassContact(Living->MassCombat(), Mass->GetMutableEntityManager(), Contact, Attacker,
                    Reserved, *SourceASC, ContainerSpec.EffectContextHandle, Damage,
                    Application ? &Application->CapturedRelevantAttributes : &LiveCaptures);
                Reserved = {};
                if (auto *Verdict = ActiveHarmScope->EntityVerdicts.Find(Contact.Target.Id)) Verdict->LastHit = Key;
            };
            FMythicMassContact::VisitInOrder(Targets->Num(), MassContacts, ApplyActor, ApplyMass);
        }
    }

    if (AActor *Primary = FirstDamageTarget(ContainerSpec.DestructibleTargetsHandle)) {
        if (!bCalculated && !Calculate(Primary)) {
            return AllEffects;
        }
        SendEvent(Primary, ContainerSpec.DestructibleTargetsHandle, ContainerSpec.EffectContextHandle,
                  GAS_EVENT_DMG_DESTRUCTIBLE, &ContextTags);
    }

    return AllEffects;
}

TArray<FActiveGameplayEffectHandle> UMythicGameplayAbility::ApplyDamageContainer(const FMythicDamageContainer &Container, const TArray<FHitResult> &HitResults,
                                                                                 const TArray<AActor *> &TargetActors,
                                                                                 int32 OverrideGameplayLevel) {
    return ApplyDamageContainerNative(Container, HitResults, TargetActors,
                                      OverrideGameplayLevel, true);
}

TArray<FActiveGameplayEffectHandle> UMythicGameplayAbility::ApplyDamageContainerNative(
    const FMythicDamageContainer &Container,
    const TArray<FHitResult> &HitResults,
    const TArray<AActor *> &TargetActors,
    const int32 OverrideGameplayLevel,
    const bool bApplySourceWear,
    TConstArrayView<FMythicMassContact> MassContacts) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ApplyDamageContainer);
#if WITH_DEV_AUTOMATION_TESTS && UE_MEMORY_TAGS_TRACE_ENABLED && UE_TRACE_ENABLED
    const auto Sample = FMythicCombatDispatchTrace::Begin();
#endif
    TArray<FActiveGameplayEffectHandle> AllEffects;

    if (!CurrentActorInfo || !CurrentActorInfo->IsNetAuthority()) {
        return AllEffects;
    }

    const bool bConnected = !TargetActors.IsEmpty() || !HitResults.IsEmpty() || !MassContacts.IsEmpty();
    if (!bConnected) return AllEffects;
    const int32 WeaponWear = GetDefault<UMythicCombatSettings>()->WeaponWearPerHit;
    if (bApplySourceWear && !TryApplySourceDurabilityWear(WeaponWear)) return AllEffects;

    TOptional<FMythicHarmScope> LocalHarm;
    if (!ActiveHarmScope || ActiveHarmScope->bApplying) {
        LocalHarm.Emplace(*this, GetAvatarActorFromActorInfo());
    }
    const auto Dispatch = HitResults.IsEmpty() && TargetActors.IsEmpty() ? EDamageDispatch::MassOnly : EDamageDispatch::Immediate;
    auto Spec = PrepareDamage(Container, OverrideGameplayLevel, Dispatch);
    AddTargetsToDamageContainerSpec(Spec, HitResults, TargetActors);
    return MassContacts.IsEmpty() ? ApplyDamageContainerSpec(Spec) : ApplyConfirmedDamage(Spec, MassContacts);
}

bool UMythicGameplayAbility::TryApplySourceDurabilityWear(const int32 Amount) {
    if (Amount < 0 || !CurrentActorInfo || !CurrentActorInfo->IsNetAuthority()) {
        return false;
    }
    UObject *Source = GetCurrentSourceObject();
    const UItemFragment *SourceFragment = Cast<UItemFragment>(Source);
    if (Source && Source == CurrentActorInfo->AvatarActor.Get()) {
        SourceFragment = FMythicNpcCombat::AttackWeapon(Source, GetClass());
    }
    UMythicItemInstance *Item = SourceFragment
        ? SourceFragment->GetOwningItemInstance()
        : nullptr;
    UDurabilityFragment *Durability = Item
        ? const_cast<UDurabilityFragment *>(
              Item->GetFragment<UDurabilityFragment>())
        : nullptr;
    // Durability remains opt-in for general ability sources. Harvest-tool composition is validated separately and
    // therefore always supplies one; an unrelated spell or innate ability must not lose damage just for lacking it.
    if (!Durability) {
        return true;
    }
    if (Durability->IsBroken()) {
        return false;
    }
    if (Amount > 0) {
        Durability->ServerApplyWear(Amount);
    }
    return true;
}

void UMythicGameplayAbility::AddTargetsToDamageContainerSpec(FMythicDamageContainerSpec &ContainerSpec, const TArray<FHitResult> &HitResults,
                                                             const TArray<AActor *> &TargetActors) {
    // Dmg.Pre names every target in the spec before the execution's own gate runs, so a refused player must
    // never enter it: a trigger clause riding that event would otherwise land its effect on someone the hit cannot touch.
    ContainerSpec.AddTargets(HitResults, TargetActors, this);
}

bool UMythicGameplayAbility::CanChangeActivationGroup(EMythicAbilityActivationGroup NewGroup) const {
    if (!IsInstantiated() || !IsActive()) {
        return false;
    }

    if (ActivationGroup == NewGroup) {
        return true;
    }

    auto ASC = GetMythicAbilitySystemComponentFromActorInfo();
    check(ASC);

    if ((ActivationGroup != EMythicAbilityActivationGroup::Exclusive_Blocking) && ASC->IsActivationGroupBlocked(NewGroup)) {
        return false;
    }

    if ((NewGroup == EMythicAbilityActivationGroup::Exclusive_Replaceable) && !CanBeCanceled()) {
        return false;
    }

    return true;
}

bool UMythicGameplayAbility::ChangeActivationGroup(EMythicAbilityActivationGroup NewGroup) {
    ENSURE_ABILITY_IS_INSTANTIATED_OR_RETURN(ChangeActivationGroup, false);

    if (!CanChangeActivationGroup(NewGroup)) {
        return false;
    }

    if (ActivationGroup != NewGroup) {
        auto MythicASC = GetMythicAbilitySystemComponentFromActorInfo();
        check(MythicASC);

        MythicASC->RemoveAbilityFromActivationGroup(ActivationGroup, this);
        MythicASC->AddAbilityToActivationGroup(NewGroup, this);

        ActivationGroup = NewGroup;
    }

    return true;
}

bool UMythicGameplayAbility::CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                                const FGameplayTagContainer *SourceTags, const FGameplayTagContainer *TargetTags,
                                                FGameplayTagContainer *OptionalRelevantTags) const {
    if (!ActorInfo || !ActorInfo->AbilitySystemComponent.IsValid()) {
        return false;
    }

    if (const auto *Husk = Cast<AMythicNpcHusk>(ActorInfo->AvatarActor.Get()); Husk && !Husk->AllowsAbility(Handle)) return false;
    if (!Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags, OptionalRelevantTags)) {
        return false;
    }

    auto MythicASC = CastChecked<UMythicAbilitySystemComponent>(ActorInfo->AbilitySystemComponent.Get());
    if (MythicASC->IsActivationGroupBlocked(ActivationGroup)) {
        return false;
    }

    if (AreChargesEnabled() && CurrentCharges <= 0) {
        if (OptionalRelevantTags) {
            OptionalRelevantTags->AddTag(UAbilitySystemGlobals::Get().ActivateFailCooldownTag);
        }
        return false;
    }

    return true;
}

void UMythicGameplayAbility::SetCanBeCanceled(bool bCanBeCanceled) {
    if (!bCanBeCanceled && (ActivationGroup == EMythicAbilityActivationGroup::Exclusive_Replaceable)) {
        UE_LOG(Myth, Error, TEXT("SetCanBeCanceled: Ability [%s] can not block canceling because its activation group is replaceable."), *GetName());
        return;
    }

    Super::SetCanBeCanceled(bCanBeCanceled);
}

void UMythicGameplayAbility::PreActivate(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                         const FGameplayAbilityActivationInfo ActivationInfo,
                                         FOnGameplayAbilityEnded::FDelegate *OnGameplayAbilityEndedDelegate,
                                         const FGameplayEventData *TriggerEventData) {
    InvalidateCachedContextTags();
    if (IsInstantiated()) StaminaPaid = 0.f;
    Super::PreActivate(Handle, ActorInfo, ActivationInfo, OnGameplayAbilityEndedDelegate, TriggerEventData);
}

void UMythicGameplayAbility::OnGiveAbility(const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilitySpec &Spec) {
    InvalidateCachedContextTags();
    Super::OnGiveAbility(ActorInfo, Spec);

    InitializeCharges();

    K2_OnAbilityAdded();

    TryActivateAbilityOnSpawn(ActorInfo, Spec);
}

void UMythicGameplayAbility::OnRemoveAbility(const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilitySpec &Spec) {
    InvalidateCachedContextTags();
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(ChargeRechargeTimer);
    }
    if (AreChargesEnabled()) {
        SetCategoryBlock(false);
    }

    K2_OnAbilityRemoved();

    Super::OnRemoveAbility(ActorInfo, Spec);
}


void UMythicGameplayAbility::InitializeCharges() {
    CurrentCharges = FMath::Max(1, MaxCharges);
}

void UMythicGameplayAbility::ConsumeChargeOnActivation() {
    if (!AreChargesEnabled()) {
        return;
    }
    if (CurrentCharges > 0) {
        --CurrentCharges;
    }
    if (CurrentCharges <= 0) {
        SetCategoryBlock(true);
    }
    EnsureRechargeTimer();
}

void UMythicGameplayAbility::EnsureRechargeTimer() {
    if (!AreChargesEnabled() || CurrentCharges >= MaxCharges || RechargeSeconds <= 0.0f) {
        return;
    }
    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    if (World->GetTimerManager().IsTimerActive(ChargeRechargeTimer)) {
        return;
    }
    World->GetTimerManager().SetTimer(ChargeRechargeTimer, this, &UMythicGameplayAbility::HandleChargeRecharge, RechargeSeconds, false);
}

void UMythicGameplayAbility::HandleChargeRecharge() {
    const bool bWasEmpty = (CurrentCharges <= 0);
    CurrentCharges = FMythicChargeState::ComputeChargesAfterElapsed(CurrentCharges, MaxCharges, RechargeSeconds, RechargeSeconds);
    ChargeRechargeTimer.Invalidate();

    if (bWasEmpty && CurrentCharges > 0) {
        SetCategoryBlock(false);
    }
    if (CurrentCharges < MaxCharges) {
        EnsureRechargeTimer();
    }
}

void UMythicGameplayAbility::SetCategoryBlock(bool bBlocked) {
    if (!CooldownCategoryTag.IsValid()) {
        return;
    }
    UAbilitySystemComponent *ASC = GetAbilitySystemComponentFromActorInfo();
    if (!ASC || !CurrentActorInfo || !CurrentActorInfo->IsNetAuthority()) {
        return;
    }
    if (bBlocked) {
        ASC->AddLooseGameplayTag(CooldownCategoryTag, 1, EGameplayTagReplicationState::CountToOwner);
    }
    else {
        ASC->RemoveLooseGameplayTag(CooldownCategoryTag, 1, EGameplayTagReplicationState::CountToOwner);
    }
}

bool UMythicGameplayAbility::QuoteCosts(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo &Info,
                                        FMythicAbilityPayment &Price, bool bIncludeHitCosts, FGameplayTagContainer *Failure) const {
    const auto *System = Info.AbilitySystemComponent.Get();
    const auto *Spec = System ? System->FindAbilitySpecFromHandle(Handle) : nullptr;
    if (!Spec) return false;
    Price.Life = UMythicLifeComponent::FindHealthComponent(Info.AvatarActor.Get());
    Price.Owner = Info.PlayerController.IsValid() ? static_cast<AActor *>(Info.PlayerController.Get()) : Info.OwnerActor.Get();
    Price.Ability = this;
    Price.Source = Spec->SourceObject.Get();
    Price.Level = Spec->Level;
    return Price.Collect(AdditionalCosts, bIncludeHitCosts, Failure);
}

bool UMythicGameplayAbility::CheckCost(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                       FGameplayTagContainer *OptionalRelevantTags) const {
    if (!ActorInfo || !Super::CheckCost(Handle, ActorInfo, OptionalRelevantTags)) return false;
    if (AdditionalCosts.IsEmpty()) return true;
    FMythicAbilityPayment Price;
    return QuoteCosts(Handle, *ActorInfo, Price, true, OptionalRelevantTags) && Price.CanPay(OptionalRelevantTags);
}

double UMythicGameplayAbility::SecondsUntilCostChanges(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo) const {
    FMythicAbilityPayment Price;
    return ActorInfo && !AdditionalCosts.IsEmpty() && QuoteCosts(Handle, *ActorInfo, Price, true) ? Price.SecondsUntilChange() : 0.;
}

void UMythicGameplayAbility::ApplyCost(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                       const FGameplayAbilityActivationInfo ActivationInfo) const {
    Super::ApplyCost(Handle, ActorInfo, ActivationInfo);
    TryPayCosts(Handle, ActorInfo, ActivationInfo);
}

bool UMythicGameplayAbility::TryPayCosts(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                         FGameplayAbilityActivationInfo ActivationInfo) const {
    if (!ActorInfo || !ActorInfo->IsNetAuthority() || (AreChargesEnabled() && CurrentCharges <= 0)) return false;

    if (!AdditionalCosts.IsEmpty()) {
        bool bHit = false;
        if (AdditionalCosts.ContainsByPredicate([](const auto &Part) { return Part && Part->ShouldOnlyApplyCostOnHit(); })) {
            if (auto *ASC = Cast<UMythicAbilitySystemComponent>(ActorInfo->AbilitySystemComponent.Get())) {
                FGameplayAbilityTargetDataHandle Targets;
                ASC->GetAbilityTargetData(Handle, ActivationInfo, Targets);
                for (int32 Index = 0; Index < Targets.Num(); ++Index) {
                    if (UAbilitySystemBlueprintLibrary::TargetDataHasHitResult(Targets, Index)) {
                        bHit = true;
                        break;
                    }
                }
            }
        }
        FMythicAbilityPayment Price;
        float Paid = 0.f;
        if (!QuoteCosts(Handle, *ActorInfo, Price, bHit) || !Price.Pay(IsInstantiated() ? StaminaPaid : Paid)) return false;
    }
    if (AreChargesEnabled()) const_cast<UMythicGameplayAbility *>(this)->ConsumeChargeOnActivation();
    return true;
}

void UMythicGameplayAbility::ApplyCooldown(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                           const FGameplayAbilityActivationInfo ActivationInfo) const {
    const float Mult = 1.f - UMythicLifeComponent::EffectiveCooldownReduction(ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr);

    if (Mult >= 1.0f) {
        Super::ApplyCooldown(Handle, ActorInfo, ActivationInfo);
        return;
    }

    UGameplayEffect *CooldownGE = GetCooldownGameplayEffect();
    if (!CooldownGE) {
        return;
    }
    if (!HasAuthorityOrPredictionKey(ActorInfo, &ActivationInfo)) {
        return;
    }
    FGameplayEffectSpecHandle SpecHandle = MakeOutgoingGameplayEffectSpec(Handle, ActorInfo, ActivationInfo, CooldownGE->GetClass(), GetAbilityLevel(Handle, ActorInfo));
    if (!SpecHandle.IsValid()) {
        return;
    }
    const float BaseDuration = SpecHandle.Data->GetDuration();
    if (BaseDuration > 0.0f) {
        SpecHandle.Data->SetDuration(BaseDuration * Mult, true);
    }
    ApplyGameplayEffectSpecToOwner(Handle, ActorInfo, ActivationInfo, SpecHandle);
}

FGameplayEffectContextHandle UMythicGameplayAbility::MakeEffectContext(const FGameplayAbilitySpecHandle Handle,
                                                                       const FGameplayAbilityActorInfo *ActorInfo) const {
    FGameplayEffectContextHandle ContextHandle = Super::MakeEffectContext(Handle, ActorInfo);

    FMythicGameplayEffectContext *EffectContext = FMythicGameplayEffectContext::ExtractEffectContext(ContextHandle);
    check(EffectContext);

    check(ActorInfo);

    AActor *EffectCauser = nullptr;
    const IMythicAbilitySourceInterface *AbilitySource = nullptr;
    float SourceLevel = 0.0f;
    GetAbilitySource(Handle, ActorInfo, SourceLevel, AbilitySource, EffectCauser);

    UObject *SourceObject = GetSourceObject(Handle, ActorInfo);

    AActor *Instigator = ActorInfo ? ActorInfo->OwnerActor.Get() : nullptr;

    EffectContext->SetAbilitySource(AbilitySource, SourceLevel);
    EffectContext->AddInstigator(Instigator, EffectCauser);
    EffectContext->AddSourceObject(SourceObject);
    EffectContext->DamageOrigin = MythicEffectOrigin::Classify(this, SourceObject);

    return ContextHandle;
}

void UMythicGameplayAbility::GetAbilitySource(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo, float &OutSourceLevel,
                                              const IMythicAbilitySourceInterface *&OutAbilitySource, AActor *&OutEffectCauser) const {
    OutSourceLevel = 0.0f;
    OutAbilitySource = nullptr;
    OutEffectCauser = nullptr;

    OutEffectCauser = ActorInfo->AvatarActor.Get();

    UObject *SourceObject = GetSourceObject(Handle, ActorInfo);

    OutAbilitySource = Cast<IMythicAbilitySourceInterface>(SourceObject);
}

void UMythicGameplayAbility::ApplyAbilityTagsToGameplayEffectSpec(FGameplayEffectSpec &Spec, FGameplayAbilitySpec *AbilitySpec) const {
    Super::ApplyAbilityTagsToGameplayEffectSpec(Spec, AbilitySpec);

    if (const FHitResult *HitResult = Spec.GetContext().GetHitResult()) {
        if (const auto PhysMatWithTags = Cast<const UPhysicalMaterialWithTags>(HitResult->PhysMaterial.Get())) {
            Spec.CapturedTargetTags.GetSpecTags().AppendTags(PhysMatWithTags->Tags);
        }
    }
}

void UMythicGameplayAbility::ResolveActivationTags(const UMythicAbilityTagRelationshipMapping *Mapping,
                                                    FGameplayTagContainer &Required, FGameplayTagContainer &Blocked) const {
    Required = ActivationRequiredTags;
    Blocked = ActivationBlockedTags;
    if (Mapping) Mapping->GetRequiredAndBlockedActivationTags(GetAssetTags(), &Required, &Blocked);
}

bool UMythicGameplayAbility::DoesAbilitySatisfyTagRequirements(const UAbilitySystemComponent &AbilitySystemComponent, const FGameplayTagContainer *SourceTags,
                                                               const FGameplayTagContainer *TargetTags, FGameplayTagContainer *OptionalRelevantTags) const {
    bool bBlocked = false;
    bool bMissing = false;

    UAbilitySystemGlobals &AbilitySystemGlobals = UAbilitySystemGlobals::Get();
    const FGameplayTag &BlockedTag = AbilitySystemGlobals.ActivateFailTagsBlockedTag;
    const FGameplayTag &MissingTag = AbilitySystemGlobals.ActivateFailTagsMissingTag;

    if (AbilitySystemComponent.AreAbilityTagsBlocked(GetAssetTags())) {
        bBlocked = true;
    }

    const auto *MythicASC = Cast<UMythicAbilitySystemComponent>(&AbilitySystemComponent);
    static FGameplayTagContainer AllRequiredTags;
    static FGameplayTagContainer AllBlockedTags;
    ResolveActivationTags(MythicASC ? MythicASC->AbilityTagRelationshipMapping.Get() : nullptr, AllRequiredTags, AllBlockedTags);

    if (AllBlockedTags.Num() || AllRequiredTags.Num()) {
        static FGameplayTagContainer AbilitySystemComponentTags;

        AbilitySystemComponentTags.Reset();
        AbilitySystemComponent.GetOwnedGameplayTags(AbilitySystemComponentTags);

        if (AbilitySystemComponentTags.HasAny(AllBlockedTags)) {
            if (OptionalRelevantTags && AbilitySystemComponentTags.HasTag(GAS_STATE_DEAD)) {
                OptionalRelevantTags->AddTag(NOTIFY_ABILITY_ACTIVATION_FAILED_ISDEAD);
            }

            bBlocked = true;
        }

        if (!AbilitySystemComponentTags.HasAll(AllRequiredTags)) {
            bMissing = true;
        }
    }

    if (SourceTags != nullptr) {
        if (SourceBlockedTags.Num() || SourceRequiredTags.Num()) {
            if (SourceTags->HasAny(SourceBlockedTags)) {
                bBlocked = true;
            }

            if (!SourceTags->HasAll(SourceRequiredTags)) {
                bMissing = true;
            }
        }
    }

    if (TargetTags != nullptr) {
        if (TargetBlockedTags.Num() || TargetRequiredTags.Num()) {
            if (TargetTags->HasAny(TargetBlockedTags)) {
                bBlocked = true;
            }

            if (!TargetTags->HasAll(TargetRequiredTags)) {
                bMissing = true;
            }
        }
    }

    if (bBlocked) {
        if (OptionalRelevantTags && BlockedTag.IsValid()) {
            OptionalRelevantTags->AddTag(BlockedTag);
        }
        UE_LOG(Myth, Verbose, TEXT("Ability %s blocked by tags."), *GetName());
        return false;
    }
    if (bMissing) {
        if (OptionalRelevantTags && MissingTag.IsValid()) {
            OptionalRelevantTags->AddTag(MissingTag);
        }
        UE_LOG(Myth, Verbose, TEXT("Ability %s missing required tags."), *GetName());
        return false;
    }

    return true;
}


UMythicAbilitySystemComponent *UMythicGameplayAbility::GetMythicAbilitySystemComponentFromActorInfo() const {
    return CurrentActorInfo ? Cast<UMythicAbilitySystemComponent>(CurrentActorInfo->AbilitySystemComponent.Get()) : nullptr;
}

bool UMythicGameplayAbility::AdjustOwnerStamina(float Delta) {
    if (!IsActive() || !CurrentActorInfo || !CurrentActorInfo->IsNetAuthority()) return false;
    auto *Life = UMythicLifeComponent::FindHealthComponent(CurrentActorInfo->AvatarActor.Get());
    return Life && Life->AdjustStamina(Delta);
}

AController *UMythicGameplayAbility::GetControllerFromActorInfo() const {
    return CurrentActorInfo ? Cast<AController>(CurrentActorInfo->PlayerController.Get()) : nullptr;
}

AMythicPlayerController *UMythicGameplayAbility::GetMythicPlayerControllerFromActorInfo() const {
    return CurrentActorInfo ? Cast<AMythicPlayerController>(CurrentActorInfo->PlayerController.Get()) : nullptr;
}

float UMythicGameplayAbility::GetClampedAttackSpeedPlayRate() const {
    const auto *System = GetAbilitySystemComponentFromActorInfo();
    const auto *Offense = System ? System->GetSet<UMythicAttributeSet_Offense>() : nullptr;
    return GetDefault<UMythicCombatSettings>()->AttackPlayRate(Offense ? Offense->GetAttackSpeed() : 0.f);
}

FName UMythicGameplayAbility::SelectAttackMontageSection(
    const UAttackFragment *AttackFragment) const {
    TArray<FName> SectionNames;
    if (!AttackFragment
        || !AttackFragment->GetRuntimeAttackSectionNames(SectionNames)
        || SectionNames.IsEmpty()) {
        return NAME_None;
    }

    const FPredictionKey &PredictionKey =
        GetCurrentActivationInfo().GetActivationPredictionKey();
    int32 SectionIndex = INDEX_NONE;
    if (PredictionKey.IsValidKey()) {
        FRandomStream PredictionStream(static_cast<int32>(GetTypeHash(PredictionKey)));
        SectionIndex = PredictionStream.RandRange(0, SectionNames.Num() - 1);
    }
    else {
        SectionIndex = FMath::RandHelper(SectionNames.Num());
    }
    return SectionNames.IsValidIndex(SectionIndex)
        ? SectionNames[SectionIndex]
        : NAME_None;
}

const FGameplayTagContainer &UMythicGameplayAbility::GetCachedAbilityContextTags(
    FGameplayTagContainer &FallbackScratch) const {
    if (!IsInstantiated()) {
        FallbackScratch = BuildAbilityContextTags();
        return FallbackScratch;
    }
    const FObjectKey CurrentSource(GetCurrentSourceObject());
    if (!bCachedContextTagsValid || CachedContextSpecHandle != CurrentSpecHandle || CachedContextSourceObject != CurrentSource) {
        CachedContextTags = BuildAbilityContextTags();
        CachedContextSpecHandle = CurrentSpecHandle;
        CachedContextSourceObject = CurrentSource;
        bCachedContextTagsValid = true;
    }
    return CachedContextTags;
}

FGameplayTagContainer UMythicGameplayAbility::BuildAbilityContextTags() const {
    FGameplayTagContainer Out = GetAssetTags();
    if (const auto *Skill = Cast<UMythicGA_Skill>(this)) {
        Out.AppendTags(Skill->GetSkillClassification());
        Out.AddTag(GAS_ABILITY_TYPE_SKILL);
    }

    if (UObject *Src = GetCurrentSourceObject()) {
        if (UItemFragment *SrcFragment = Cast<UItemFragment>(Src)) {
            if (UMythicItemInstance *WeaponInst = SrcFragment->GetOwningItemInstance()) {
                WeaponInst->AppendTypeTags(Out, ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
            }
        }
    }

    return Out;
}

float UMythicGameplayAbility::ResolveRolledValue(const FGameplayTag &Parameter, float Fallback) const {
    const auto *Spec = Parameter.IsValid() ? GetCurrentAbilitySpec() : nullptr;
    const auto *Value = Spec ? Spec->SetByCallerTagMagnitudes.Find(Parameter) : nullptr;
    return Value ? *Value : Fallback;
}
