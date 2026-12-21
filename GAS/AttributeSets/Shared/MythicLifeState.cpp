#include "GAS/AttributeSets/Shared/MythicLifeState.h"

#include "AI/Mounts/MythicRiddenPawn.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/MovementComponent.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "MassAbilities/ResourceBalance.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassMovementFragments.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"

namespace {
FMythicConditionFragment *FindConditionFragment(UWorld &World, const MythicCombat::FLifeStore::FEntry &Entry) {
    const FMassEntityHandle Resolved = FMythicLifeRules::ResolveMassEntity(&World, Entry.BoundActor.Get(), Entry.MassEntity);
    UMassEntitySubsystem *Mass = Resolved.IsSet() ? World.GetSubsystem<UMassEntitySubsystem>() : nullptr;
    if (!Mass || !Mass->GetEntityManager().IsEntityValid(Resolved)) {
        return nullptr;
    }
    return Mass->GetEntityManager().GetFragmentDataPtr<FMythicConditionFragment>(Resolved);
}
}

float FMythicStrainSample::Read(double Now) const {
    return Now > WrittenAt ? MythicEncounter::DecayStrain(Value, Now - WrittenAt, MythicEncounter::GetTuning()) : Value;
}

void FMythicStrainSample::Add(float Amount, double Now) {
    if (!(Amount > 0.f) || !FMath::IsFinite(Amount) || !FMath::IsFinite(Now) || Now < WrittenAt) return;
    Value = MythicEncounter::AddStrain(Read(Now), Amount);
    WrittenAt = Now;
}

bool FMythicLifeRules::CanReviveTarget(const bool bTargetDowned, const bool bReviverDowned) {
    return bTargetDowned && !bReviverDowned;
}

float FMythicLifeRules::ComputeReviveReward(const bool bReviverIsEligiblePlayer, const float ConfiguredReward) {
    return bReviverIsEligiblePlayer ? FMath::Max(0.0f, ConfiguredReward) : 0.0f;
}

float FMythicLifeRules::ComputeReviveProgressAfterTick(const float CurrentSeconds, const float DeltaSeconds,
                                                       const float ChannelSeconds) {
    const float MaxProgress = FMath::Max(0.0f, ChannelSeconds);
    return FMath::Clamp(CurrentSeconds + FMath::Max(0.0f, DeltaSeconds), 0.0f, MaxProgress);
}

bool FMythicLifeRules::IsReviveComplete(const float ProgressSeconds, const float ChannelSeconds) {
    return ChannelSeconds > 0.0f && ProgressSeconds >= ChannelSeconds;
}

bool FMythicLifeRules::ShouldContinueReviveChannel(const bool bTargetDowned, const bool bReviverValid,
                                                   const bool bReviverDowned, const bool bReviverInRange) {
    return bTargetDowned && bReviverValid && !bReviverDowned && bReviverInRange;
}

bool FMythicLifeRules::ShouldInterruptReviveOnDamage(const float ReviverHealthNow, const float ReviverHealthAtLastTick) {
    return ReviverHealthNow + KINDA_SMALL_NUMBER < ReviverHealthAtLastTick;
}

bool FMythicLifeRules::IsEligibleForSharedKillCredit(const bool bIsKiller, const float DistSqToVictim, const float RangeSq) {
    return bIsKiller || (RangeSq > 0.0f && DistSqToVictim <= RangeSq);
}

float FMythicLifeRules::EffectiveStaminaCost(const float RawCost, const float StaminaCostReduction) {
    if (!FMath::IsFinite(RawCost) || RawCost < 0.0f || !FMath::IsFinite(StaminaCostReduction)) {
        return MAX_flt;
    }
    return RawCost * (1.0f - FMath::Clamp(StaminaCostReduction, 0.0f, 1.0f));
}

float FMythicLifeRules::HealthAfterGain(float Current, float Maximum, float Amount) {
    // Passive recovery cannot save a character at zero. A death-prevention effect still can.
    UE::MassAbilities::FResourceBalance Health{Current};
    if (Current > 0.f) Health.Gain(Amount, Maximum);
    return Health.Value;
}

float FMythicLifeRules::ComputeRegenTarget(const float Cur, const float Max, const float Rate, const float DeltaSeconds) {
    if (Rate <= 0.0f || Cur >= Max) {
        return Cur;
    }
    return FMath::Min(Cur + Rate * DeltaSeconds, Max);
}

float FMythicLifeRules::ComputeStaminaAfterSprintTick(const float Cur, const float DrainPerSecond, const float DeltaSeconds) {
    const float Drain = FMath::Max(0.0f, DrainPerSecond) * FMath::Max(0.0f, DeltaSeconds);
    return FMath::Max(0.0f, Cur - Drain);
}

bool FMythicLifeRules::ShouldRecoverFromExhaustion(const float CurrentStamina, const float MaxStamina, const float RecoverFraction) {
    if (MaxStamina <= 0.0f) {
        return false;
    }
    const float Threshold = FMath::Clamp(RecoverFraction, 0.0f, 1.0f) * MaxStamina;
    return CurrentStamina >= Threshold;
}

FMassEntityHandle FMythicLifeRules::ResolveMassEntity(const UWorld *World, const AActor *Actor, FMassEntityHandle ExplicitMassEntity) {
    if (ExplicitMassEntity.IsSet()) {
        return ExplicitMassEntity;
    }
    if (!Actor) {
        return {};
    }
    if (const auto *Husk = Cast<AMythicNpcHusk>(Actor)) return Husk->GetMassSource();
    if (World) {
        if (const UMythicEntityPresentationComponent *Presentation = Actor->FindComponentByClass<UMythicEntityPresentationComponent>()) {
            if (const UMythicPlayerRegistrySubsystem *Players = World->GetSubsystem<UMythicPlayerRegistrySubsystem>()) {
                return Players->FindPlayerEntity(Presentation->GetPresentationInstance());
            }
        }
    }
    return {};
}

void FMythicLifeRules::ApplyMovementScale(UWorld *World, FMassEntityHandle MassEntity, const FMythicEntityId &Expected, float Scale,
                                          double ValidUntil) {
    auto *Mass = World && MassEntity.IsSet() ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    if (!Mass) return;
    auto &Manager = Mass->GetMutableEntityManager();
    if (!Manager.IsEntityActive(MassEntity)) return;
    const auto *Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(MassEntity);
    if (!Identity || Identity->GetEntityId() != Expected) return;
    auto *Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(MassEntity);
    if (!Agent) return;
    Agent->SpeedValidUntil = ValidUntil;
    if (Agent->SpeedMultiplier == Scale) return;
    Agent->SpeedMultiplier = Scale;
    if (const auto *Saddle = Manager.GetFragmentDataPtr<FMythicSaddleFragment>(MassEntity); Saddle && Saddle->Seat.IsValid()) {
        Saddle->Seat->ApplySpeed(Agent->TopSpeed());
    }
}

FVector FMythicLifeRules::ResolveEntityVelocity(const UWorld *World, FMassEntityHandle MassEntity, const AActor *Actor) {
    const FMassEntityHandle Resolved = ResolveMassEntity(World, Actor, MassEntity);
    const UMassEntitySubsystem *Mass = (World && Resolved.IsSet()) ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    if (Mass && Mass->GetEntityManager().IsEntityValid(Resolved)) {
        if (const FMassVelocityFragment *Velocity = Mass->GetEntityManager().GetFragmentDataPtr<FMassVelocityFragment>(Resolved)) {
            if (!Velocity->Value.IsNearlyZero() || !Actor || !Actor->FindComponentByClass<UMovementComponent>()) {
                return Velocity->Value;
            }
        }
    }
    return Actor ? Actor->GetVelocity() : FVector::ZeroVector;
}

bool FMythicLifeRules::ResolveEntityLocation(const UWorld *World, FMassEntityHandle MassEntity, const AActor *Actor,
                                             FVector &OutLocation) {
    const FMassEntityHandle Resolved = ResolveMassEntity(World, Actor, MassEntity);
    const bool bHasMovementComponent = Actor && Actor->FindComponentByClass<UMovementComponent>() != nullptr;
    if (World && Resolved.IsSet() && !bHasMovementComponent) {
        if (const UMassEntitySubsystem *Mass = World->GetSubsystem<UMassEntitySubsystem>()) {
            const FMassEntityManager &Manager = Mass->GetEntityManager();
            if (Manager.IsEntityValid(Resolved)) {
                if (const FTransformFragment *Transform = Manager.GetFragmentDataPtr<FTransformFragment>(Resolved)) {
                    OutLocation = Transform->GetTransform().GetLocation();
                    return true;
                }
            }
        }
    }
    if (IsValid(Actor)) {
        OutLocation = Actor->GetActorLocation();
        return true;
    }
    return false;
}

namespace MythicCombat {
void FLifeStore::Upsert(const FMythicEntityId &EntityId, const FMythicEntityLifeState &State, FMassEntityHandle MassEntity,
                        UMythicLifeComponent *Component, UAbilitySystemComponent *ASC, AActor *Actor) {
    if (!EntityId.IsValid()) {
        return;
    }
    FEntry &Entry = Entries.FindOrAdd(EntityId);
    Entry.State = State;
    if (MassEntity.IsSet()) {
        Entry.MassEntity = MassEntity;
    }
    if (Component) {
        Entry.BoundComponent = Component;
    }
    if (ASC) {
        Entry.BoundASC = ASC;
    }
    if (Actor) {
        Entry.BoundActor = Actor;
    }
}

void FLifeStore::UpdateState(const FMythicEntityId &EntityId, const FMythicEntityLifeState &State) {
    if (!EntityId.IsValid()) {
        return;
    }
    Entries.FindOrAdd(EntityId).State = State;
}

void FLifeStore::UnbindComponent(const FMythicEntityId &EntityId, const UMythicLifeComponent *Component) {
    FEntry *Entry = EntityId.IsValid() ? Entries.Find(EntityId) : nullptr;
    if (!Entry || (Component && Entry->BoundComponent.Get() != Component)) {
        return;
    }
    Entry->BoundComponent = nullptr;
    Entry->BoundASC = nullptr;
    Entry->BoundActor = nullptr;
}

const FMythicEntityLifeState *FLifeStore::FindState(const FMythicEntityId &EntityId) const {
    if (const FEntry *Entry = EntityId.IsValid() ? Entries.Find(EntityId) : nullptr) {
        return &Entry->State;
    }
    return nullptr;
}

FMythicEntityLifeState *FLifeStore::FindState(const FMythicEntityId &EntityId) {
    if (FEntry *Entry = EntityId.IsValid() ? Entries.Find(EntityId) : nullptr) {
        return &Entry->State;
    }
    return nullptr;
}

void FLifeStore::SyncToMassFragment(UWorld &World, const FMythicEntityId &EntityId) const {
    const FEntry *Entry = EntityId.IsValid() ? Entries.Find(EntityId) : nullptr;
    if (!Entry) {
        return;
    }
    if (FMythicConditionFragment *Condition = FindConditionFragment(World, *Entry)) {
        Condition->Values.Life = Entry->State;
    }
}

void FLifeStore::SyncFromMassFragment(UWorld &World, const FMythicEntityId &EntityId) {
    FEntry *Entry = EntityId.IsValid() ? Entries.Find(EntityId) : nullptr;
    if (!Entry) {
        return;
    }
    if (const FMythicConditionFragment *Condition = FindConditionFragment(World, *Entry)) {
        Entry->State = Condition->Values.Life;
    }
}
}
