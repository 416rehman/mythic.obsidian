#include "MythicDamageContainer.h"

#include "AbilitySystemComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Destructible.h"
#include "GameFramework/Actor.h"
#include "Mythic.h"
#include "GameplayAbilitySpec.h"
#include "GameplayCue_Types.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicTags_Inventory.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "MassEntitySubsystem.h"
#include "Settings/MythicCombatSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

bool FMythicMassDamageSource::Capture(const UGameplayEffect *Application, const FGameplayEffectContextHandle &Context,
        FGameplayTagContainer ActionTags) {
    if (!MythicWeaponDamage::CanApplyToMass(Application)) return false;
    Effect = Application;
    DynamicTags = MoveTemp(ActionTags);
    auto &SpecTags = Tags.GetSpecTags();
    SpecTags = Effect->GetAssetTags();
    SpecTags.AppendTags(DynamicTags);
    Refresh(Context);
    return true;
}

void FMythicMassDamageSource::Refresh(const FGameplayEffectContextHandle &Context) {
    auto &ActorTags = Tags.GetActorTags();
    ActorTags.Reset();
    Context.GetOwnedGameplayTags(ActorTags, Tags.GetSpecTags());
}

int32 MythicCombat::DispatchCombatEvent(UAbilitySystemComponent &Source, FGameplayEventData &Event,
        const FMythicStrikeTarget *Target) {
    if (Target) {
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
        Context.DamageOrigin, Read};
    Attack.Activation = Context.SourceActivationId;
    Attack.Branch = Context.RollBranch;
    Attack.Reactions = Context.GetReactions();
    if (Source) {
        const MythicMassCombat::FAction Action{Source->StateTags, Context.SourceRolls, Snapshot->RolledDamage,
            Context.ActionShare, Snapshot->bScaleWithPrimaryStats,
            Damage && !Damage->SkillStatus.Definition.IsExplicitlyNull() ? &Damage->SkillStatus : nullptr};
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

MythicCombat::FHitRollKey MythicCombat::ApplyMassContact(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
        const FMythicMassContact &Contact, const FMythicEntityId &Attacker, const MythicCombat::FHitRollKey &Reserved,
        UAbilitySystemComponent &ASC, const FGameplayEffectContextHandle &Handle, FMythicMassDamageSource &Damage,
        const FGameplayEffectAttributeCaptureSpecContainer *Captures, FMythicAbilityDamageResult *Outcome) {
    auto *Avatar = ASC.GetAvatarActor();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context || !IsValid(Avatar) || !FMythicHarmScope::Allows(Handle, Avatar->GetWorld(), Attacker, Contact.Target.Id)
        || (Context->DamageOrigin != GAS_HIT_DIRECTWEAPON && Context->DamageOrigin != GAS_HIT_SKILL
            && Context->DamageOrigin != GAS_HIT_RUNE)) return {};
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
        const auto Result = UMythicAttributeSet_Life::ReportMassHit(ASC, Handle, &Damage, Contact, Receipt);
        if (Outcome) *Outcome = Result;
    }
    return Receipt.Key;
}

void MythicCombat::ApplySkillStatus(const UObject &Action, AActor *Instigator, AActor *Target, FGameplayTag Status,
        float Chance, float Duration, const FGameplayEffectContextHandle &Context) {
    if (!Target || !FMythicHarmScope::Admit(Action, Instigator, Target)) return;
    const auto Key = FMythicHarmScope::StatusHit(Action, Instigator, Target);
    const FHitRolls Rolls(Key);
    if (!RollSucceeds(Chance, Rolls.Roll(ERollLane::SkillStatus))) return;
    const float Survives = SurviveChanceFromResistance(UMythicStatusRegistry::GetStatusResistance(Target, Status));
    if (!RollSucceeds(Survives, Rolls.Roll(ERollLane::ResistSkillStatus))) return;
    FMythicHarmScope::Bind(Action, Context);
    UMythicStatusRegistry::ApplyStatusToActorWithContext(Target, Status, Instigator, Duration, Context, nullptr, Key);
}

void MythicCombat::ApplyMassStatus(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
        const FMythicStrikeTarget &Target, const FMythicEntityId &Attacker, const MythicCombat::FHitRollKey &Key,
        UAbilitySystemComponent &ASC, const FMythicGameplayEffectContext &Context, FGameplayTag Status, float Duration) {
    const auto Resistance = MythicCombat::FHitRolls(Key).Roll(MythicCombat::ERollLane::ResistSkillStatus);
    WithMassSource(Attacker, ASC, Context, nullptr, nullptr, [&](const MythicMassCombat::FAttack &Attack) {
        Combat.ApplyStatus(Manager, Attack, Target, Status, Duration, Key, Resistance);
    });
}

FMythicDestructibleTargetIdentity
FMythicDestructibleTargetIdentity::ResolveActor(const AActor *Actor) {
    if (!::IsValid(Actor)
        || !Actor->GetClass()->ImplementsInterface(
            UDestructible::StaticClass())) {
        return {};
    }
    return {Actor, INDEX_NONE, false};
}

FMythicDestructibleTargetIdentity
FMythicDestructibleTargetIdentity::Resolve(const FHitResult &Hit) {
    const AActor *HitActor = Hit.GetActor();
    if (!::IsValid(HitActor)) {
        return {};
    }

    const UPrimitiveComponent *HitComponent = Hit.GetComponent();
    if (::IsValid(HitComponent)
        && HitComponent->GetClass()->ImplementsInterface(
            UDestructible::StaticClass())) {
        return {HitComponent, Hit.Item, true};
    }
    return ResolveActor(HitActor);
}

void FMythicDamageContainerSpec::AddTargets(
    const TArray<FHitResult> &HitResults,
    const TArray<AActor *> &TargetActors, const UObject *Action, const AActor *Attacker) {
    const auto Admit = [&](const AActor *Target) {
        return IsValid(Target) && (!Action || FMythicHarmScope::Admit(*Action, Attacker, Target));
    };
    for (const FHitResult &HitResult : HitResults) {
        if (!Admit(HitResult.GetActor())) {
            continue;
        }

        FGameplayAbilityTargetData_SingleTargetHit *TargetHit =
            new FGameplayAbilityTargetData_SingleTargetHit();
        TargetHit->HitResult = HitResult;

        if (FMythicDestructibleTargetIdentity::Resolve(HitResult).IsValid()) {
            DestructibleTargetsHandle.Add(TargetHit);
        }
        else {
            TargetsHandle.Add(TargetHit);
        }
    }

    if (TargetActors.Num() > 0) {
        FGameplayAbilityTargetData_ActorArray *DestructibleActors = nullptr;
        FGameplayAbilityTargetData_ActorArray *Actors = nullptr;
        for (AActor *Actor : TargetActors) {
            if (!Admit(Actor)) {
                continue;
            }

            auto *&Group = FMythicDestructibleTargetIdentity::ResolveActor(Actor).IsValid() ? DestructibleActors : Actors;
            if (!Group) {
                Group = new FGameplayAbilityTargetData_ActorArray();
            }
            Group->TargetActorArray.Add(Actor);
        }

        if (DestructibleActors) {
            DestructibleTargetsHandle.Add(DestructibleActors);
        }
        if (Actors) {
            TargetsHandle.Add(Actors);
        }
    }
}

FMythicDamageContainerSpec FMythicDamageAction::Prepare(const FMythicDamageContainer &Container,
        FGameplayEffectContextHandle Handle, int32 Level, EDispatch Dispatch) const {
    FMythicDamageContainerSpec Spec;
    if (!Handle.IsValid() || !Container.DamageCalculationEffect || !Container.DamageApplicationEffect) {
        UE_LOG(Myth, Error, TEXT("Missing damage source or effects for %s"), *Action.GetName());
        return Spec;
    }
    Spec.EffectContextHandle = Handle;
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (Context && !Context->ActionSnapshot) {
        if (const auto *Attack = Cast<UAttackFragment>(Handle.GetSourceObject())) {
            Attack->AppendActionFacets(Context->ActionFacets);
            if (const auto *Item = Attack->GetOwningItemInstance()) {
                Item->AppendTypeTags(Context->ActionFacets, ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
            }
        }
    }

    const auto MakeEffect = [&](TSubclassOf<UGameplayEffect> Effect) {
        auto Result = System.MakeOutgoingSpec(Effect, Level, Handle);
        if (Result.IsValid()) {
            Result.Data->AppendDynamicAssetTags(ContextTags);
            if (Context) Result.Data->AppendDynamicAssetTags(Context->ActionFacets);
        }
        return Result;
    };
    const auto *Calculation = Container.DamageCalculationEffect.GetDefaultObject();
    if (Dispatch != EDispatch::Stored && UMythicDamageCalculation::CanResolveSourceDirectly(System, Calculation)) {
        Spec.DeferredCalculationEffect = Calculation;
        Spec.DeferredCalculationLevel = Level;
    } else {
        Spec.DamageCalculationEffectSpec = MakeEffect(Container.DamageCalculationEffect);
    }
    if (Dispatch == EDispatch::MassOnly) {
        Spec.MassApplication = Container.DamageApplicationEffect.GetDefaultObject();
    } else {
        Spec.DamageApplicationEffectSpec = MakeEffect(Container.DamageApplicationEffect);
    }
    return Spec;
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

bool FMythicDamageAction::ResolveHitEquipment(FMythicGameplayEffectContext &Context, UAbilitySystemComponent &System,
        const FGameplayTagContainer &AssetTags) {
    if (Context.ActionSnapshot) return true;
    auto *Owner = System.GetOwner();
    const auto *Affixes = Owner ? Owner->FindComponentByClass<UMythicAffixApplicationComponent>() : nullptr;
    if (!Affixes) {
        Context.HitBases.Reset();
        return true;
    }
    if (Affixes->ResolveHitBases(Context.ActionFacets, AssetTags, Context.HitBases)) return true;
    UE_LOG(Myth, Error, TEXT("Unable to evaluate equipped rolls for %s"), *GetNameSafe(Context.GetSourceObject()));
    return false;
}

bool FMythicDamageAction::TryWear(const UItemFragment *Fragment, int32 Amount) {
    if (Amount < 0) return false;
    auto *Item = Fragment ? Fragment->GetOwningItemInstance() : nullptr;
    auto *Durability = Item ? const_cast<UDurabilityFragment *>(Item->GetFragment<UDurabilityFragment>()) : nullptr;
    if (!Durability) return true;
    if (Durability->IsBroken()) return false;
    if (Amount > 0) Durability->ServerApplyWear(Amount);
    return true;
}

TArray<FActiveGameplayEffectHandle> FMythicDamageAction::Apply(const FMythicDamageContainerSpec &Spec,
        TConstArrayView<FMythicMassContact> MassContacts, TFunctionRef<bool(const FGameplayAbilityTargetData &)> CanApply) const {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ApplyDamageContainerSpec);
    TArray<FActiveGameplayEffectHandle> Effects;
    auto *Avatar = System.GetAvatarActor();
    const auto &Handle = Spec.EffectContextHandle;
    if (!IsValid(Avatar) || !Avatar->HasAuthority() || Handle.GetOriginalInstigatorAbilitySystemComponent() != &System
        || Handle.GetEffectCauser() != Avatar) return Effects;

    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context || (!Spec.DamageCalculationEffectSpec.IsValid() && !Spec.DeferredCalculationEffect)) return Effects;
    const auto *Application = Spec.DamageApplicationEffectSpec.Data.Get();
    FMythicMassDamageSource Damage;
    FGameplayEffectAttributeCaptureSpecContainer LiveCaptures;
    if (!MassContacts.IsEmpty()) {
        if (Application) {
            if (!Damage.Capture(Application->Def, Handle, Application->GetDynamicAssetTags())) return Effects;
        } else {
            if (Spec.TargetsHandle.Num() != 0) return Effects;
            FGameplayTagContainer Tags = ContextTags;
            Tags.AppendTags(Context->ActionFacets);
            if (!Damage.Capture(Spec.MassApplication, Handle, MoveTemp(Tags))) return Effects;
            for (const auto &Def : GetDefault<UMythicDamageApplication>()->GetAttributeCaptureDefinitions()) {
                if (Def.AttributeSource == EGameplayEffectAttributeCaptureSource::Source) LiveCaptures.AddCaptureDefinition(Def);
            }
            LiveCaptures.CaptureAttributes(&System, EGameplayEffectAttributeCaptureSource::Source);
        }
    }

    const auto SendEvent = [&](AActor *Primary, const FGameplayAbilityTargetDataHandle &Targets, FGameplayTag Tag,
                               const FMythicStrikeTarget *MassTarget = nullptr) {
        if (!UMythicAbilitySystemComponent::ObservesEvent(System, Tag)) return;
        FGameplayEventData Event;
        Event.Instigator = Avatar;
        Event.Target = Primary;
        Event.TargetData = Targets;
        Event.ContextHandle = Handle;
        Event.InstigatorTags = ContextTags;
        Event.EventTag = Tag;
        MythicCombat::DispatchCombatEvent(System, Event, MassTarget);
    };
    const auto ApplyCalculation = [&](const FGameplayEffectSpecHandle &Calculation) {
        FScopedGameplayCueSendContext Cues;
        auto Result = System.ApplyGameplayEffectSpecToSelf(*Calculation.Data, System.GetPredictionKeyForNewAction());
        if (Result.IsValid() && System.GetOwner()) System.GetOwner()->ForceNetUpdate();
        return Result;
    };
    Effects.Reserve(1 + Spec.TargetsHandle.Num());
    bool bCalculated = false;
    MythicCombat::FHitRollKey Reserved;
    const auto Calculate = [&](AActor *Primary) {
        if (!ResolveHitEquipment(*Context, System, AssetTags)) return false;
        Context->SourceRolls = Reserved.IsValid() ? Reserved : MythicCombat::ReserveHit(Avatar, Primary);
        Context->HitRolls = {};
        const auto &Calculation = Spec.DamageCalculationEffectSpec;
        if (Calculation.IsValid()) {
            Effects.Add(UMythicDamageCalculation::TryResolveSource(System, Calculation)
                ? FActiveGameplayEffectHandle::GetInstantExecutedHandle() : ApplyCalculation(Calculation));
        } else {
            const auto &Tags = Application ? Application->CapturedSourceTags.GetSpecTags() : Damage.Tags.GetSpecTags();
            if (UMythicDamageCalculation::ResolveLiveSource(System, *Context, Tags, Spec.DeferredCalculationEffect)) {
                Effects.Add(FActiveGameplayEffectHandle::GetInstantExecutedHandle());
            } else {
                auto Fallback = System.MakeOutgoingSpec(Spec.DeferredCalculationEffect->GetClass(), Spec.DeferredCalculationLevel, Handle);
                if (Fallback.IsValid()) Fallback.Data->AppendDynamicAssetTags(Tags);
                Effects.Add(Fallback.IsValid() ? ApplyCalculation(Fallback) : FActiveGameplayEffectHandle());
            }
        }
        return Effects.Last().WasSuccessfullyApplied();
    };

    if (Spec.TargetsHandle.Num() > 0 || !MassContacts.IsEmpty()) {
        TOptional<FMythicHarmScope> LocalHarm;
        const auto *Targets = &Spec.TargetsHandle;
        FGameplayAbilityTargetDataHandle Revalidated;
        auto *ActiveHarmScope = FMythicHarmScope::Pending(Action);
        if (!ActiveHarmScope) {
            // Party membership can change between saving a hit and running its pre-hit effects.
            ActiveHarmScope = &LocalHarm.Emplace(Action, Avatar);
            const auto Refused = [&](const TWeakObjectPtr<AActor> &Actor) {
                return !Actor.IsValid() || !FMythicHarmScope::Admit(Action, Avatar, Actor.Get());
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
        FMythicHarmScope::Bind(Action, Handle);
        auto *Primary = FirstDamageTarget(*Targets);
        auto *World = Avatar->GetWorld();
        auto *Living = !MassContacts.IsEmpty() && World ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
        auto *Mass = Living ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
        if (!Mass) MassContacts = {};
        const auto Attacker = MassContacts.IsEmpty() ? FMythicEntityId{}
            : UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar);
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
                return Effects;
            }
            bCalculated = true;
            Context->bDamagePreDispatched = true;
            if (Reserved.IsValid()) {
                TGuardValue<FMythicEntityId> TargetId(Context->MassTarget, MassContacts[0].Target.Id);
                SendEvent(nullptr, *Targets, GAS_EVENT_DMG_PRE, &MassContacts[0].Target);
            } else {
                SendEvent(Primary, *Targets, GAS_EVENT_DMG_PRE);
            }
        }

        const auto StillAttacking = [&]() {
            return bCalculated && IsValid(&System) && IsValid(Avatar) && System.GetAvatarActor() == Avatar;
        };
        const auto ApplyActor = [&](int32 I) {
            const auto &Target = Targets->Data[I];
            if (!Application || !Target.IsValid() || !StillAttacking() || !CanApply(*Target)) return;
            // A preceding hit can change the attacker's tags or end the ability.
            auto &Effect = *Spec.DamageApplicationEffectSpec.Data;
            Effect.RecaptureSourceActorTags();
            TOptional<FScopedTargetListLock> AbilityLock;
            TOptional<FScopedAbilityListLock> SystemLock;
            if (const auto *Ability = Handle.GetAbilityInstance_NotReplicated()) AbilityLock.Emplace(System, *Ability);
            else SystemLock.Emplace(System);
            Effects.Append(Target->ApplyGameplayEffectSpec(Effect, System.GetPredictionKeyForNewAction()));
        };
        const auto ApplyMass = [&](const FMythicMassContact &Contact) {
            if (!StillAttacking()) return;
            const auto Key = MythicCombat::ApplyMassContact(Living->MassCombat(), Mass->GetMutableEntityManager(), Contact, Attacker,
                Reserved, System, Handle, Damage, Application ? &Application->CapturedRelevantAttributes : &LiveCaptures);
            Reserved = {};
            if (auto *Verdict = ActiveHarmScope->EntityVerdicts.Find(Contact.Target.Id)) Verdict->LastHit = Key;
        };
        FMythicMassContact::VisitInOrder(Targets->Num(), MassContacts, ApplyActor, ApplyMass);
    }

    if (AActor *Primary = FirstDamageTarget(Spec.DestructibleTargetsHandle)) {
        if (!IsValid(Avatar) || System.GetAvatarActor() != Avatar || (!bCalculated && !Calculate(Primary))) return Effects;
        SendEvent(Primary, Spec.DestructibleTargetsHandle, GAS_EVENT_DMG_DESTRUCTIBLE);
    }
    return Effects;
}
