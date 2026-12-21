
#include "MythicGA_Triggered.h"
#include "GAS/Combat/MythicImpactGeometry.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicGameplayEffectContext.h"

#include "AbilitySystemComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "MassEntitySubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

#include "GAS/Abilities/MythicAbilityRollSource.h"
#include "AbilitySystemGlobals.h"
#include "Engine/GameInstance.h"

#include "GAS/Combat/MythicTriggerState.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "Itemization/Inventory/Fragments/ItemFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Mythic.h"

UMythicGA_Triggered::UMythicGA_Triggered(const FObjectInitializer &ObjectInitializer)
    : Super(ObjectInitializer) {
    ActivationPolicy = EMythicAbilityActivationPolicy::OnSpawn;
    // Procs decide loot-affecting outcomes, so they resolve on the server only and are never predicted.
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
}

bool UMythicGA_Triggered::HasPayload(const FMythicTriggerSpec &Spec) {
    return Spec.StatusToApply.IsValid() || Spec.EffectToApply != nullptr;
}

bool UMythicGA_Triggered::PassesCondition(const FMythicTriggerCondition &Condition, const FGameplayTagContainer &WorldTags,
                                         const FGameplayTagContainer &EventTags, const FGameplayTagContainer &SourceTags,
                                         const FGameplayTagContainer &TargetTags, float SourceHealthFraction,
                                         float TargetHealthFraction) {
    if (Condition.RequiredWorldTag.IsValid() && !WorldTags.HasTag(Condition.RequiredWorldTag)) {
        return false;
    }
    if (Condition.RequiredEventTag.IsValid() && !EventTags.HasTag(Condition.RequiredEventTag)) {
        return false;
    }
    if (!Condition.SourceQuery.IsEmpty() && !Condition.SourceQuery.Matches(SourceTags)) {
        return false;
    }
    if (!Condition.TargetQuery.IsEmpty() && !Condition.TargetQuery.Matches(TargetTags)) {
        return false;
    }
    if (SourceHealthFraction < Condition.SourceHealthMin || SourceHealthFraction > Condition.SourceHealthMax) {
        return false;
    }
    if (TargetHealthFraction < Condition.TargetHealthMin || TargetHealthFraction > Condition.TargetHealthMax) {
        return false;
    }
    return true;
}

float UMythicGA_Triggered::GetStatusResistance(const AActor *Target, const FGameplayTag &StatusType) {
    const UAbilitySystemComponent *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Target);
    const UWorld *World = Target ? Target->GetWorld() : nullptr;
    const UGameInstance *GI = World ? World->GetGameInstance() : nullptr;
    const UMythicStatusRegistry *Registry = GI ? GI->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    if (!ASC || !Registry) {
        return 0.0f;
    }
    const UMythicStatusEffectDefinition *Definition = Registry->FindStatus(StatusType);
    if (!Definition || !Definition->ResistanceAttribute.IsValid()) {
        return 0.0f;
    }
    bool bFound = false;
    return ASC->GetGameplayAttributeValue(Definition->ResistanceAttribute, bFound);
}

EMythicTriggerFacing UMythicGA_Triggered::ResolveFacing(const FVector &OtherForward, const FVector &OtherToOwner, float Threshold) {
    const auto Facing = MythicCombat::OtherFacingOwner(OtherForward, OtherToOwner);
    if (!Facing.IsSet()) return EMythicTriggerFacing::Any;
    const float Dot = Facing.GetValue();
    const float Bound = FMath::Clamp(Threshold, 0.0f, 1.0f);
    if (Dot >= Bound) {
        return EMythicTriggerFacing::Front;
    }
    if (Dot <= -Bound) {
        return EMythicTriggerFacing::Behind;
    }
    return EMythicTriggerFacing::Flank;
}

bool UMythicGA_Triggered::PassesFacing(EMythicTriggerFacing Required, EMythicTriggerFacing Actual) {
    if (Required == EMythicTriggerFacing::Any) {
        return true;
    }
    // An unknown arc fails a clause that asked for one, rather than passing by accident.
    return Actual == Required;
}

float UMythicGA_Triggered::GetHealthFraction(const AActor *Actor) {
    const UAbilitySystemComponent *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Actor);
    const UMythicAttributeSet_Life *Life = ASC ? ASC->GetSet<UMythicAttributeSet_Life>() : nullptr;
    if (!Life) {
        return 1.0f;
    }
    const float Max = Life->GetMaxHealth();
    if (Max <= 0.0f) {
        return 1.0f;
    }
    return FMath::Clamp(Life->GetHealth() / Max, 0.0f, 1.0f);
}

void UMythicGA_Triggered::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                          const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData *TriggerEventData) {
    Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);

    UAbilitySystemComponent *ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr;
    if (!ASC) {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    UObject *Source = GetSourceObject(Handle, ActorInfo);
    const auto *Fragment = Cast<UItemFragment>(Source);
    const auto *Item = Fragment ? Fragment->GetOwningItemInstance() : Cast<UMythicItemInstance>(Source);
    auto *Talent = Cast<UTalentFragment>(Source);
    TriggerState = MakeShared<FMythicTriggerState>();
    if (!TriggerState->Bind(*this, Item ? Item->GetItemInstanceGuid() : FGuid(), Talent ? Talent->FindTalent(Handle) : nullptr)) {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    // One binding per distinct event, however many clauses share it.
    for (const FMythicTriggerSpec &Spec : Triggers) {
        if (!Spec.TriggerEvent.IsValid() || BoundEvents.Contains(Spec.TriggerEvent)) {
            continue;
        }
        const FGameplayTag EventTag = Spec.TriggerEvent;
        const FDelegateHandle Bound = ASC->GenericGameplayEventCallbacks.FindOrAdd(EventTag).AddUObject(
            this, &UMythicGA_Triggered::HandleTriggerEvent, EventTag);
        BoundEvents.Add(EventTag, Bound);
    }

    // Being downed and dying both CancelAllAbilities. A passive that ends there loses its bindings until respawn,
    // which reads as every rune and talent silently switching off. A replaceable group cannot opt out and the base
    // class refuses with an error, so that case is named here instead of logged as a fault.
    if (GetActivationGroup() == EMythicAbilityActivationGroup::Exclusive_Replaceable) {
        UE_LOG(Myth, Warning, TEXT("Runes: %s is Exclusive_Replaceable, so CancelAllAbilities will still end it"), *GetName());
    } else {
        SetCanBeCanceled(false);
    }

    // No EndAbility: this stays active for as long as the talent is equipped.
}

bool UMythicGA_Triggered::CanArchiveTalent() const {
    // A running event holds a second reference until it saves its changes on the item.
    if (!TriggerState || !TriggerState.IsUnique() || TriggerState->IsDirty()) return false;
    auto *Fragment = Cast<UTalentFragment>(GetCurrentSourceObject());
    return Fragment && Fragment->FindTalent(GetCurrentAbilitySpecHandle());
}

void UMythicGA_Triggered::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                     const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) {
    if (UAbilitySystemComponent *ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr) {
        for (const TPair<FGameplayTag, FDelegateHandle> &Bound : BoundEvents) {
            if (FGameplayEventMulticastDelegate *Delegate = ASC->GenericGameplayEventCallbacks.Find(Bound.Key)) {
                Delegate->Remove(Bound.Value);
            }
        }
    }
    BoundEvents.Empty();
    TriggerState.Reset();

    Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

bool UMythicGA_Triggered::ApplyClauseEffect(const FMythicTriggerSpec &Spec, AActor *Target, const FGameplayEffectContextHandle &Context) const {
    UAbilitySystemComponent *OwnerASC = GetAbilitySystemComponentFromActorInfo();
    UAbilitySystemComponent *TargetASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Target);
    if (!OwnerASC || !TargetASC || !Spec.EffectToApply) {
        return false;
    }

    const FGameplayEffectSpecHandle EffectSpec = OwnerASC->MakeOutgoingSpec(Spec.EffectToApply, 1.0f, Context);
    if (!EffectSpec.IsValid()) {
        return false;
    }
    if (Spec.MagnitudeParameter.IsValid()) {
        EffectSpec.Data->SetSetByCallerMagnitude(Spec.MagnitudeParameter,
                                                 ResolveRolledValue(Spec.MagnitudeParameter, Spec.Magnitude));
    }
    if (Spec.DurationParameter.IsValid()) {
        EffectSpec.Data->SetSetByCallerMagnitude(Spec.DurationParameter,
                                                 ResolveRolledValue(Spec.DurationParameter, Spec.Duration));
    }

    return OwnerASC->ApplyGameplayEffectSpecToTarget(*EffectSpec.Data.Get(), TargetASC).WasSuccessfullyApplied();
}

void UMythicGA_Triggered::HandleTriggerEvent(const FGameplayEventData *Payload, FGameplayTag EventTag) {
    auto State = TriggerState;
    auto *ASC = GetAbilitySystemComponentFromActorInfo();
    if (!State || !ASC) return;
    State->Dispatch(*this, *ASC, Payload, EventTag, [&] { return State == TriggerState; }, this);
    if (State == TriggerState && State->IsDirty()) {
        if (auto *Fragment = Cast<UTalentFragment>(GetCurrentSourceObject())) {
            auto *Talent = Fragment->FindTalent(GetCurrentAbilitySpecHandle());
            if (Talent && State->Save(*Talent)) State->Saved();
        }
    }
}

void FMythicTriggerState::Dispatch(const UMythicGA_Triggered &Rules, UAbilitySystemComponent &SourceASC,
        const FGameplayEventData *Payload, FGameplayTag EventTag, TFunctionRef<bool()> IsBound,
        const UMythicGA_Triggered *Instance) {
    const auto *Incoming = Payload ? FMythicGameplayEffectContext::ExtractEffectContext(Payload->ContextHandle) : nullptr;
    const FGuid Activation = Incoming ? Incoming->SourceActivationId : FGuid();
    const auto Reactions = Incoming ? Incoming->GetReactions() : FMythicReactionPath{};
    const bool bPeriodic = Incoming && Incoming->DamageOrigin == GAS_HIT_PERIODIC;
    auto EventKey = Incoming ? Incoming->EventRolls() : MythicCombat::FHitRollKey{};
    auto *Owner = SourceASC.GetAvatarActor();
    if (!IsValid(Owner) || !Owner->HasAuthority()) return;
    auto *World = Owner->GetWorld();
    if (!World) return;
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    FMythicTriggerParty Wearer, Other;
    Wearer.ReadActor(*Owner);
    const auto &SourceId = Wearer.Contact.EntityId;
    if (auto *Target = Payload ? const_cast<AActor *>(Payload->Target.Get()) : nullptr) {
        Other.ReadActor(*Target);
    } else if (const auto *Participant = Incoming ? Incoming->MassParticipant : nullptr) {
        Participant->Describe(Incoming->MassTarget, Other);
    }
    const auto &EventTags = Payload ? Payload->InstigatorTags : FGameplayTagContainer::EmptyContainer;
    for (int32 Index = 0; Index < Rules.Triggers.Num() && IsBound(); ++Index) {
        const auto &Spec = Rules.Triggers[Index];
        if (Spec.TriggerEvent != EventTag) continue;
        if (!EventKey.IsValid()) EventKey = MythicCombat::ReserveHit(nullptr, Owner);
        const FMythicTriggerEvent Event{*World, EventTag, EventTags, Wearer, Other, EventKey,
            Incoming ? Incoming->RollBranch : 0u, bPeriodic, Reactions, Instance};
        TOptional<FMythicHarmScope> Harm;
        if (Instance) Harm.Emplace(*Instance, Owner);
        const auto Apply = [&](FMythicCombatQueryHit &Hit, float ResistRoll, uint32 ChildBranch, float Duration,
                const FMythicReactionPath &Path) {
            if (!IsBound() || SourceASC.GetAvatarActor() != Owner) return false;
            if (Hit.Kind == EMythicCombatQueryHitKind::MassEntity && Mass && Living && Spec.CanApplyToMass()) {
                auto &Manager = Mass->GetMutableEntityManager();
                const FMythicStrikeTarget Subject{Hit.MassEntity, Hit.EntityId};
                auto &Combat = Living->MassCombat();
                if (Combat.CanReceive(Manager, Subject)) {
                    const bool bAllowed = Instance ? FMythicHarmScope::Admit(*Instance, World, SourceId, Hit.EntityId)
                        : UMythicCombatRelationshipLibrary::CanHarm(World, SourceId, Hit.EntityId);
                    if (!bAllowed) return false;
                    const auto Read = [&SourceASC](const FGameplayAttribute &Attribute, const FGameplayTagContainer &) {
                        return Attribute.IsValid() && SourceASC.HasAttributeSetForAttribute(Attribute)
                            ? SourceASC.GetNumericAttribute(Attribute) : 0.f;
                    };
                    const auto &Empty = FGameplayTagContainer::EmptyContainer;
                    MythicMassCombat::FAttack Source{SourceId, Owner->GetActorLocation(), Wearer.Tags, Empty, Empty, GAS_HIT_TALENT, Read};
                    Source.Activation = Activation;
                    Source.Reactions = Path;
                    Source.Branch = ChildBranch;
                    return Combat.ApplyStatus(Manager, Source, Subject, Spec.StatusToApply, Duration, EventKey, ResistRoll);
                }
            }
            AActor *Recipient = Hit.ResolveActor(*World);
            if (!Recipient) return false;
            const bool bApplyStatus = Spec.StatusToApply.IsValid() && MythicCombat::RollSucceeds(
                MythicCombat::SurviveChanceFromResistance(UMythicGA_Triggered::GetStatusResistance(Recipient, Spec.StatusToApply)), ResistRoll);
            if (!bApplyStatus && !Spec.EffectToApply) return false;
            // The child owns its payload and keeps the event's provenance without copying a direct damage snapshot.
            auto Context = SourceASC.MakeEffectContext();
            if (Instance) {
                Context.SetAbility(Instance);
                FMythicHarmScope::Bind(*Instance, Context);
            }
            Context.AddInstigator(Owner, Owner);
            if (auto *Child = FMythicGameplayEffectContext::ExtractEffectContext(Context)) {
                Child->DamageOrigin = GAS_HIT_TALENT;
                Child->SetReactions(Path);
                Child->SourceActivationId = Activation;
                Child->SourceRolls = EventKey;
                Child->RollBranch = ChildBranch;
            }
            bool bLanded = false;
            if (bApplyStatus) {
                bLanded |= UMythicStatusRegistry::ApplyStatusToActorWithContext(Recipient, Spec.StatusToApply, Owner,
                    Duration, Context, Instance);
            }
            if (Instance && Spec.EffectToApply) {
                bLanded |= Instance->ApplyClauseEffect(Spec, Recipient, Context);
            }
            return bLanded;
        };
        const bool bApplied = Fire(Index, Spec, Event, Apply);
        if (!IsBound()) break;
        if (bApplied) UMythicStatusRegistry::PlayStatusCue(&SourceASC, TAG_GameplayCue_Affix_Proc);
    }
}
