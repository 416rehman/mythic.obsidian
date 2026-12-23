#include "MythicDamageContainer.h"

#include "Abilities/GameplayAbilityTargetTypes.h"
#include "GAS/MythicCombatComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Destructible.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Mythic.h"
#include "GameModes/MythicCheatManager.h"
#include "GAS/Combat/MythicCombatStats.h"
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
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicTagComponent.h"
#include "MassEntitySubsystem.h"
#include "Settings/MythicCombatSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

bool FMythicMassDamageSource::Capture(const UGameplayEffect *Application, const UMythicCombatComponent &Attacker,
        FGameplayTagContainer ActionTags) {
    if (!MythicWeaponDamage::CanApplyToMass(Application)) return false;
    Effect = Application;
    DynamicTags = MoveTemp(ActionTags);
    auto &SpecTags = Tags.GetSpecTags();
    SpecTags = Effect->GetAssetTags();
    SpecTags.AppendTags(DynamicTags);
    Refresh(Attacker);
    return true;
}

void FMythicMassDamageSource::Refresh(const UMythicCombatComponent &Attacker) {
    Tags.GetActorTags() = UMythicTagComponent::Read(&Attacker);
}

void MythicCombat::DispatchCombatEvent(UMythicCombatComponent &Source, FGameplayEventData &Event,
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
            UMythicEventComponent::Send(Source, Event);
            return;
        }
    }
    UMythicEventComponent::Send(Source, Event);
}

namespace {
bool WithMassSource(const FMythicEntityId &Attacker, UMythicCombatComponent &ASC, const FMythicGameplayEffectContext &Context,
        FMythicMassDamageSource *Damage, TFunctionRef<void(const MythicMassCombat::FAttack &)> Apply) {
    auto *Avatar = ASC.GetAvatarActor();
    if (!IsValid(Avatar) || !Avatar->HasAuthority() || UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar) != Attacker) return false;
    const auto *Snapshot = Context.ActionSnapshot.Get();
    const auto *Source = Snapshot ? Snapshot->Source.Get() : nullptr;
    if (Snapshot && !Source) return false;
    bool bSecondary = false;
    if (Damage && !Snapshot) {
        if (!UMythicDamageApplication::ValidateWeapon(Context.GetSourceObject(), Damage->DynamicTags, bSecondary)) return false;
        // Earlier contacts can change the attacker's state. A committed cast keeps its original tags.
        Damage->Refresh(ASC);
    }
    const auto Stats = Source ? nullptr : ASC.GetStats();
    FGameplayTagContainer Scratch;
    if (!Damage && !Source) {
        Scratch = UMythicTagComponent::Read(&ASC);
        Scratch.AppendTags(Context.ActionFacets);
    }
    const auto &Tags = Source ? Source->GetEvaluationTags(Context.ActionFacets, Scratch)
        : Damage ? *Damage->Tags.GetAggregatedTags() : Scratch;
    const auto Read = [&](const FGameplayAttribute &Attribute, const FGameplayTagContainer &TargetTags) {
        float Value = 0.f;
        if (Source) return Source->EvaluateStat(Attribute, Tags, &TargetTags, Value) ? Value : 0.f;
        return Stats->Read(Attribute, Tags, TargetTags, Value, Context.HitBases.Get()) ? Value : 0.f;
    };
    const auto &Weapon = Damage && !Source ? Damage->DynamicTags : FGameplayTagContainer::EmptyContainer;
    const auto &Facets = Damage && !Source ? Damage->Tags.GetSpecTags() : Context.ActionFacets;
    MythicMassCombat::FAttack Attack{Attacker, Avatar->GetActorLocation(), Tags, Weapon, Facets,
        Context.DamageOrigin, Read};
    Attack.Activation = Context.SourceActivationId;
    Attack.Branch = Context.RollBranch;
    Attack.Reactions = Context.GetReactions();
    if (const auto *Wielded = Cast<UAttackFragment>(Context.GetSourceObject())) Attack.DeathImpact = Wielded->GetDeathImpactScale();
    if (Damage) {
        Attack.bSecondary = bSecondary;
        Attack.Intents = &Context.HitIntents;
        Attack.Overrides = &Context.IntentOverrides;
        Attack.Bonus = Context.GetBonusDamageMultiplier();
#if UE_WITH_CHEAT_MANAGER
        const auto *Pawn = Cast<APawn>(Avatar);
        const auto *Player = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
        const auto *Cheats = Player ? Cast<UMythicCheatManager>(Player->CheatManager) : nullptr;
        Attack.bOneShot = Cheats && Cheats->IsOneShotEnabled();
#endif
    }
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
    return true;
}
}

bool MythicCombat::ApplyActorContact(UMythicCombatComponent &ASC, AActor &Target, const FGameplayEffectContextHandle &Handle,
        FMythicMassDamageSource &Damage) {
    auto *Avatar = ASC.GetAvatarActor();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    auto *Recipient = UMythicCombatComponent::Find(&Target);
    if (!Context || !Recipient || !IsValid(Avatar) || !FMythicHarmScope::Allows(Handle, Avatar, &Target)) return false;
    if (!Context->HitRolls.IsValid()) Context->HitRolls = FMythicHarmScope::ClaimHit(Handle, Avatar, &Target);
    bool bStruck = false;
    WithMassSource(UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar), ASC, *Context, &Damage, [&](const auto &Attack) {
        bStruck = UMythicDamageApplication::Strike(*Recipient, Attack, Handle, *Damage.Effect);
    });
    return bStruck;
}

MythicCombat::FHitRollKey MythicCombat::ApplyMassContact(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
        const FMythicMassContact &Contact, const FMythicEntityId &Attacker, const MythicCombat::FHitRollKey &Reserved,
        UMythicCombatComponent &ASC, const FGameplayEffectContextHandle &Handle, FMythicMassDamageSource &Damage,
        FMythicAbilityDamageResult *Outcome) {
    auto *Avatar = ASC.GetAvatarActor();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context || !IsValid(Avatar) || !FMythicHarmScope::Allows(Handle, Avatar->GetWorld(), Attacker, Contact.Target.Id)
        || (Context->DamageOrigin != GAS_HIT_DIRECTWEAPON && Context->DamageOrigin != GAS_HIT_SKILL
            && Context->DamageOrigin != GAS_HIT_RUNE)) return {};
    MythicMassCombat::FReceipt Receipt;
    WithMassSource(Attacker, ASC, *Context, &Damage, [&](const auto &Attack) {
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
    UMythicStatusRegistry::ApplyStatusToActorWithContext(Target, Status, Instigator, Duration, Context, Key);
}

void MythicCombat::ApplyMassStatus(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
        const FMythicStrikeTarget &Target, const FMythicEntityId &Attacker, const MythicCombat::FHitRollKey &Key,
        UMythicCombatComponent &ASC, const FMythicGameplayEffectContext &Context, FGameplayTag Status, float Duration) {
    const auto Resistance = MythicCombat::FHitRolls(Key).Roll(MythicCombat::ERollLane::ResistSkillStatus);
    WithMassSource(Attacker, ASC, Context, nullptr, [&](const MythicMassCombat::FAttack &Attack) {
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

bool FMythicDamageAction::ResolveHitEquipment(FMythicGameplayEffectContext &Context, UMythicCombatComponent &System,
        const FGameplayTagContainer &AssetTags) {
    if (Context.ActionSnapshot) return true;
    if (UMythicAffixApplicationComponent::ResolveHitBases(System, Context.ActionFacets, AssetTags, Context.HitBases)) return true;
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

bool FMythicDamageAction::Apply(const FMythicDamageContainer &Container, const FGameplayEffectContextHandle &Handle,
        TConstArrayView<FHitResult> Hits, TConstArrayView<FMythicMassContact> MassContacts) const {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ApplyDamageContainerSpec);
    auto *Avatar = System.GetAvatarActor();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context || !IsValid(Avatar) || !Avatar->HasAuthority() || FMythicGameplayEffectContext::FindSource(Handle) != &System
        || Handle.GetEffectCauser() != Avatar) return false;
    if (const auto *Attack = Cast<UAttackFragment>(Handle.GetSourceObject()); Attack && !Context->ActionSnapshot) {
        Attack->AppendActionFacets(Context->ActionFacets);
        if (const auto *Item = Attack->GetOwningItemInstance()) {
            Item->AppendTypeTags(Context->ActionFacets, ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
        }
    }
    FGameplayTagContainer Tags = ContextTags;
    Tags.AppendTags(Context->ActionFacets);
    FMythicMassDamageSource Damage;
    if (!Damage.Capture(Container.DamageApplicationEffect.GetDefaultObject(), System, MoveTemp(Tags))) {
        UE_LOG(Myth, Error, TEXT("%s needs a plain damage application effect"), *Action.GetName());
        return false;
    }

    TOptional<FMythicHarmScope> LocalHarm;
    auto *Harm = FMythicHarmScope::Pending(Action);
    if (!Harm) Harm = &LocalHarm.Emplace(Action, Avatar);
    // Bodies keeps the contact order, so a refused or destructible hit leaves an empty place.
    using FHitList = TArray<const FHitResult *, TInlineAllocator<8>>;
    FHitList Bodies, Objects;
    Bodies.Init(nullptr, Hits.Num());
    const FHitResult *First = nullptr;
    for (int32 I = 0; I < Hits.Num(); ++I) {
        const auto &Hit = Hits[I];
        if (!IsValid(Hit.GetActor()) || !FMythicHarmScope::Admit(Action, Avatar, Hit.GetActor())) continue;
        if (FMythicDestructibleTargetIdentity::Resolve(Hit).IsValid()) {
            Objects.Add(&Hit);
            continue;
        }
        Bodies[I] = &Hit;
        if (!First) First = &Hit;
    }
    if (!First && Objects.IsEmpty() && MassContacts.IsEmpty()) return false;

    const auto SendEvent = [&](FGameplayTag Tag, const FHitResult *Primary, const FHitList &Struck,
                               const FMythicStrikeTarget *MassTarget = nullptr) {
        if (!UMythicEventComponent::IsHeard(System, Tag)) return;
        FGameplayEventData Event;
        Event.Instigator = Avatar;
        Event.Target = Primary ? Primary->GetActor() : nullptr;
        for (const auto *Hit : Struck) {
            if (Hit) Event.TargetData.Add(new FGameplayAbilityTargetData_SingleTargetHit(*Hit));
        }
        Event.ContextHandle = Handle;
        Event.InstigatorTags = ContextTags;
        Event.EventTag = Tag;
        MythicCombat::DispatchCombatEvent(System, Event, MassTarget);
    };
    MythicCombat::FHitRollKey Reserved;
    const auto Calculate = [&](const FHitResult *Primary) {
        if (!ResolveHitEquipment(*Context, System, AssetTags)) return false;
        Context->SourceRolls = Reserved.IsValid() ? Reserved : MythicCombat::ReserveHit(Avatar, Primary ? Primary->GetActor() : nullptr);
        Context->HitRolls = {};
        UMythicDamageCalculation::ResolveLiveSource(System, *Context, Damage.Tags.GetSpecTags());
        return true;
    };
    bool bCalculated = false;
    const auto StillAttacking = [&] {
        return bCalculated && IsValid(&System) && IsValid(Avatar) && System.GetAvatarActor() == Avatar;
    };

    if (First || !MassContacts.IsEmpty()) {
        TGuardValue<bool> Applying(Harm->bApplying, true);
        FMythicHarmScope::Bind(Action, Handle);
        auto *World = Avatar->GetWorld();
        auto *Living = MassContacts.IsEmpty() ? nullptr : World->GetSubsystem<UMythicLivingWorldSubsystem>();
        auto *Mass = Living ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
        if (!Mass) MassContacts = {};
        const auto Attacker = MassContacts.IsEmpty() ? FMythicEntityId{}
            : UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar);
        while (!MassContacts.IsEmpty() && (!First || MassContacts[0].ActorsBefore == 0)) {
            Reserved = Living->MassCombat().Reserve(Mass->GetMutableEntityManager(), Attacker, MassContacts[0].Target);
            if (Reserved.IsValid()) {
                First = nullptr;
                break;
            }
            MassContacts = MassContacts.RightChop(1);
        }
        if (First || Reserved.IsValid()) {
            Harm->PendingTarget = First ? First->GetActor() : nullptr;
            if (!Calculate(First)) return false;
            bCalculated = true;
            Context->bDamagePreDispatched = true;
            if (Reserved.IsValid()) {
                TGuardValue<FMythicEntityId> TargetId(Context->MassTarget, MassContacts[0].Target.Id);
                SendEvent(GAS_EVENT_DMG_PRE, nullptr, Bodies, &MassContacts[0].Target);
            } else {
                SendEvent(GAS_EVENT_DMG_PRE, First, Bodies);
            }
        }
        const auto ApplyActor = [&](int32 I) {
            auto *Target = Bodies[I] ? Bodies[I]->GetActor() : nullptr;
            if (!IsValid(Target) || !StillAttacking()) return;
            // Each recipient settles its own copy, so one target's result never reaches the next.
            auto Contact = Handle.Duplicate();
            Contact.AddHitResult(*Bodies[I], true);
            MythicCombat::ApplyActorContact(System, *Target, Contact, Damage);
        };
        const auto ApplyMass = [&](const FMythicMassContact &Contact) {
            if (!StillAttacking()) return;
            const auto Key = MythicCombat::ApplyMassContact(Living->MassCombat(), Mass->GetMutableEntityManager(), Contact, Attacker,
                Reserved, System, Handle, Damage);
            Reserved = {};
            if (auto *Verdict = Harm->EntityVerdicts.Find(Contact.Target.Id)) Verdict->LastHit = Key;
        };
        FMythicMassContact::VisitInOrder(Bodies.Num(), MassContacts, ApplyActor, ApplyMass);
    }

    if (!Objects.IsEmpty() && IsValid(Avatar) && System.GetAvatarActor() == Avatar) {
        if (!bCalculated && !Calculate(Objects[0])) return false;
        bCalculated = true;
        SendEvent(GAS_EVENT_DMG_DESTRUCTIBLE, Objects[0], Objects);
    }
    return bCalculated;
}
