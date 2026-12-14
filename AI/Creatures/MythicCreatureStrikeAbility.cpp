#include "AI/Creatures/MythicCreatureStrikeAbility.h"
#include "GAS/MythicTags_GAS.h"

#include "AI/Creatures/MythicCreatureCharacter.h"
#include "AI/NPCs/MythicAIController.h"
#include "CollisionQueryParams.h"
#include "Components/CapsuleComponent.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Mass/MythicMassRowEvents.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Entity/MythicEntityPresentationComponent.h"

namespace {
bool IsStrikeTarget(const AMythicCreatureCharacter &Creature, const AMythicAIController *AI, AActor *Target) {
    const auto *Victim = UMythicLifeComponent::FindHealthComponent(Target);
    return AI && Victim && !Victim->IsDead() && !Creature.IsConfined() && Creature.LifeComponent && !Creature.LifeComponent->IsDead()
        && AI->GetCurrentHostileTarget() == Target && Creature.HasStrikeSlot(Target) && Target->GetActorEnableCollision();
}

bool CanStrike(const AMythicCreatureCharacter &Creature, AActor *Target) {
    const auto *AI = Cast<AMythicAIController>(Creature.GetController());
    if (!IsStrikeTarget(Creature, AI, Target)) {
        return false;
    }
    const FVector Offset = Target->GetActorLocation() - Creature.GetActorLocation();
    return Offset.SizeSquared() <= FMath::Square(Creature.GetStrikeReach())
        && FVector::DotProduct(Creature.GetActorForwardVector(), Offset.GetSafeNormal2D()) > GetDefault<UMythicCombatSettings>()->CreatureStrikeMinFacingDot
        && AI->LineOfSightTo(Target);
}

bool FindStrikeContact(const AMythicCreatureCharacter &Creature, AActor *Target, FHitResult &Hit) {
    const auto *Character = Cast<ACharacter>(Target);
    UCapsuleComponent *Capsule = Character ? Character->GetCapsuleComponent() : nullptr;
    if (!Capsule || !Capsule->IsQueryCollisionEnabled()) {
        return false;
    }

    const FVector Start = Creature.GetActorLocation();
    const FVector End = Capsule->GetComponentLocation();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicCreatureStrikeContact), false, &Creature);
    Query.bReturnPhysicalMaterial = true;
    if (!Capsule->LineTraceComponent(Hit, Start, End, Query) || Hit.GetActor() != Target) {
        return false;
    }
    Hit.TraceStart = Start;
    Hit.TraceEnd = End;
    return true;
}
}

UMythicCreatureStrikeAbility::UMythicCreatureStrikeAbility() {
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
}

void UMythicCreatureStrikeAbility::ActivateAbility(FGameplayAbilitySpecHandle Handle,
                                                  const FGameplayAbilityActorInfo *ActorInfo,
                                                  FGameplayAbilityActivationInfo ActivationInfo,
                                                  const FGameplayEventData *TriggerEventData) {
    auto *Creature = ActorInfo ? Cast<AMythicCreatureCharacter>(ActorInfo->AvatarActor.Get()) : nullptr;
    const auto *AI = Creature ? Cast<AMythicAIController>(Creature->GetController()) : nullptr;
    AActor *Victim = AI ? AI->GetCurrentHostileTarget() : nullptr;
    auto *Presentation = Victim ? Victim->FindComponentByClass<UMythicEntityPresentationComponent>() : nullptr;
    const FMythicEntityInstanceHandle VictimInstance = Presentation
        ? FMythicEntityInstanceHandle(Presentation->GetPresentationInstance(), Presentation) : FMythicEntityInstanceHandle();
    if (!Creature || !Creature->HasAuthority() || Creature->GetStrikeLength() <= 0.0f
        || !VictimInstance.IsValid() || !CanStrike(*Creature, Victim)
        || !CommitAbility(Handle, ActorInfo, ActivationInfo)) {
        EndAbility(Handle, ActorInfo, ActivationInfo, false, true);
        return;
    }

    Target = VictimInstance;
    Creature->StartStrikePresentation();
    MythicMassRowEvents::RecordForActor(*Creature, EMythicMassRowEventKind::Swing, 0, Creature->GetStrikeLength());
    Creature->GetWorldTimerManager().SetTimer(StrikeTimer, this, &ThisClass::Strike, Creature->GetStrikeWindup());
}

void UMythicCreatureStrikeAbility::Strike() {
    auto *Creature = Cast<AMythicCreatureCharacter>(GetAvatarActorFromActorInfo());
    if (!Creature || !Creature->HasAuthority()) {
        FinishStrike();
        return;
    }

    const FMythicEntityInstanceHandle StrikeTarget = Target;
    AActor *Victim = StrikeTarget.IsValid() ? StrikeTarget.Component->GetOwner() : nullptr;
    FHitResult Hit;
    if (Victim && CanStrike(*Creature, Victim) && FindStrikeContact(*Creature, Victim, Hit)) {
        const TGuardValue<FMythicEntityInstanceHandle> Guard(ResolvingTarget, StrikeTarget);
        ApplyDamageContainerNative(MythicWeaponDamage::MakeDamageContainer(), {Hit}, {}, INDEX_NONE, false);
    }
    if (!IsActive() || !IsValid(Creature) || Target.Instance != StrikeTarget.Instance) {
        return;
    }
    const float Recovery = FMath::Max(GetDefault<UMythicCombatSettings>()->CreatureStrikeMinRecoverySeconds,
                                    Creature->GetStrikeLength() - Creature->GetStrikeWindup());
    Creature->GetWorldTimerManager().SetTimer(StrikeTimer, this, &ThisClass::FinishStrike, Recovery);
}

bool UMythicCreatureStrikeAbility::CanApplyDamageContainerTarget(const FGameplayAbilityTargetData &TargetData) const {
    const auto *Creature = Cast<AMythicCreatureCharacter>(GetAvatarActorFromActorInfo());
    const auto *AI = Creature ? Cast<AMythicAIController>(Creature->GetController()) : nullptr;
    const FHitResult *Hit = TargetData.GetHitResult();
    AActor *Victim = ResolvingTarget.IsValid() && ResolvingTarget.Instance == Target.Instance
        ? ResolvingTarget.Component->GetOwner() : nullptr;
    return IsActive() && Creature && Victim && Hit && Hit->GetActor() == Victim && Hit->GetComponent()
        && Hit->TraceStart.Equals(Creature->GetActorLocation(), 1.f)
        && Hit->TraceEnd.Equals(Hit->GetComponent()->GetComponentLocation(), 1.f)
        && IsStrikeTarget(*Creature, AI, Victim);
}

FGameplayEffectContextHandle UMythicCreatureStrikeAbility::MakeEffectContext(FGameplayAbilitySpecHandle Handle,
                                                                              const FGameplayAbilityActorInfo *ActorInfo) const {
    auto Context = Super::MakeEffectContext(Handle, ActorInfo);
    if (auto *Mythic = FMythicGameplayEffectContext::ExtractEffectContext(Context)) {
        Mythic->DamageOrigin = GAS_HIT_NATURALATTACK;
    }
    return Context;
}

void UMythicCreatureStrikeAbility::FinishStrike() {
    EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), GetCurrentActivationInfo(), false, false);
}

void UMythicCreatureStrikeAbility::EndAbility(FGameplayAbilitySpecHandle Handle,
                                             const FGameplayAbilityActorInfo *ActorInfo,
                                             FGameplayAbilityActivationInfo ActivationInfo,
                                             bool bReplicateEndAbility, bool bWasCancelled) {
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(StrikeTimer);
    }
    Target.Reset();
    Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}
