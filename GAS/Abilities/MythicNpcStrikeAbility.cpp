#include "GAS/Abilities/MythicNpcStrikeAbility.h"

#include "AI/Creatures/MythicCreatureCharacter.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "Animation/AnimMontage.h"
#include "Components/CapsuleComponent.h"
#include "GAS/Abilities/MythicAnimNotify_SphereOverlap.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Mass/MythicMassRowEvents.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityPresentationComponent.h"

namespace {
FTransform StrikeFrame(const AActor &Source) {
    FTransform Frame = Source.GetActorTransform();
    if (const auto *Husk = Cast<AMythicNpcHusk>(&Source)) {
        Frame.AddToTranslation(FVector::UpVector * Husk->GetCenterHeight());
    }
    return Frame;
}

bool InReach(const FTransform &Frame, const FVector &Victim, float Reach) {
    const FVector Offset = Victim - Frame.GetLocation();
    return Offset.SizeSquared() <= FMath::Square(Reach)
        && FVector::DotProduct(Frame.GetRotation().GetForwardVector(), Offset.GetSafeNormal2D())
            > GetDefault<UMythicCombatSettings>()->CreatureStrikeMinFacingDot;
}
}

UMythicNpcStrikeAbility::UMythicNpcStrikeAbility() {
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
}

bool UMythicNpcStrikeAbility::ResolveVictim(FMythicCombatCapsule& Capsule) const {
    if (!IsActive() || !Target.Resolve(*GetWorld(), Capsule)) return false;
    const auto* Source = GetAvatarActorFromActorInfo();
    if (const auto* Husk = Cast<AMythicNpcHusk>(Source)) {
        return Lease && Lease == Husk->GetActivation() && Husk->HasStrikeSlot(Target.Id);
    }
    const auto* Npc = Cast<AMythicNPCCharacter>(Source);
    const auto* Natural = Cast<AMythicCreatureCharacter>(Npc);
    return Npc && (!Natural || !Natural->IsConfined()) && Npc->LifeComponent && !Npc->LifeComponent->IsDead()
        && Npc->HasStrikeSlot(Target.GetActor());
}

void UMythicNpcStrikeAbility::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                             FGameplayAbilityActivationInfo ActivationInfo,
                                             const FGameplayEventData *TriggerEventData) {
    AActor *Source = ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr;
    const auto *Husk = Cast<AMythicNpcHusk>(Source);
    const auto *Npc = Cast<AMythicNPCCharacter>(Source);
    const auto *Profile = Husk ? Husk->GetProfile() : Npc;
    if (!Profile || !Source->HasAuthority() || GetCurrentSourceObject() != Source) {
        FinishStrike(true);
        return;
    }
    Lease = Husk ? Husk->GetActivation() : 0;
    Target = Husk ? Husk->GetStrikeTarget() : Npc->GetStrikeTarget();
    FMythicCombatCapsule Victim;
    if (!ResolveVictim(Victim)) {
        FinishStrike(true);
        return;
    }

    TArray<FAttackHitSample, TInlineAllocator<4>> Samples;
    float Duration = 0.f;
    float MinRecoveryEnd = 0.f;
    uint8 Variant = 0;
    if (const auto *Natural = Cast<AMythicCreatureCharacter>(Profile)) {
        Reach = Natural->GetStrikeReach() * (Husk ? Husk->GetBodyScale() : 1.f);
        Duration = Natural->GetStrikeLength();
        const float Windup = Natural->GetStrikeWindup();
        if (Reach <= 0.f || Windup <= 0.f || Duration < Windup || !InReach(StrikeFrame(*Source), Victim.Center, Reach)) {
            FinishStrike(true);
            return;
        }
        MinRecoveryEnd = Windup + GetDefault<UMythicCombatSettings>()->CreatureStrikeMinRecoverySeconds;
        Samples.Add({{}, Windup});
    } else {
        Weapon = Husk ? Husk->GetResidentWeapon() : Npc->GetResidentWeapon();
        const auto *Attack = Weapon.Get();
        const auto *Section = Attack ? Attack->GetRuntimeSection(SelectAttackMontageSection(Attack)) : nullptr;
        if (!Section || Section->AuthorizedHitSamples.IsEmpty()) {
            FinishStrike(true);
            return;
        }
        const float Rate = GetClampedAttackSpeedPlayRate();
        Duration = Section->DurationSeconds / Rate;
        Variant = static_cast<uint8>(Attack->AttackConfig.AttackMontage->GetSectionIndex(Section->SectionName));
        Samples.Append(Section->AuthorizedHitSamples);
        for (auto &Sample : Samples) Sample.OffsetSeconds /= Rate;
    }
    if (!CommitAbility(Handle, ActorInfo, ActivationInfo) || !ResolveVictim(Victim)) {
        FinishStrike(true);
        return;
    }
    if (auto *Body = Cast<AMythicCreatureCharacter>(Source)) Body->StartStrikePresentation();
    MythicMassRowEvents::RecordForActor(*Source, EMythicMassRowEventKind::Swing, Variant, Duration);
    UMythicAbilityTask_NpcStrike::Start(*this, Samples, FMath::Max(Duration, MinRecoveryEnd));
}

bool UMythicNpcStrikeAbility::Contact(const FAttackHitSample &Sample) {
    FMythicCombatCapsule Bounds;
    if (!ResolveVictim(Bounds)) return true;
    auto* Victim = Target.GetActor();
    auto *Source = GetAvatarActorFromActorInfo();
    const FTransform Frame = StrikeFrame(*Source);
    const FVector Start = Frame.GetLocation();
    const FVector End = Bounds.Center;
    if (!FMythicCombatQueryResolver::HasLineOfSight(*Source->GetWorld(), Start, End, Source, Victim)) return false;

    FHitResult Hit;
    FMythicHarmScope Harm(*this, Source);
    if (Reach > 0.f) {
        if (!InReach(Frame, End, Reach)) return false;
        if (Target.Entity.IsSet()) {
            FMythicCombatQueryHit Contact;
            Contact.Kind = EMythicCombatQueryHitKind::MassEntity;
            Contact.EntityId = Target.Id;
            Contact.MassEntity = Target.Entity;
            const FVector Ray = End - Start;
            if (!FMythicCombatCapsule::IntersectRay(Start, Ray.GetSafeNormal(), Ray.Size(), Bounds, 0.f,
                Contact.Distance, Contact.ImpactPoint, Contact.ImpactNormal) || !Contact.ClaimTarget(*Source->GetWorld())) return false;
            Hit = Contact.ToHitResult();
        } else {
            const auto* Character = Cast<ACharacter>(Victim);
            auto* Capsule = Character ? Character->GetCapsuleComponent() : nullptr;
            if (!Capsule || !Capsule->IsQueryCollisionEnabled()) return false;
            FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicNpcStrikeContact), false, Source);
            Query.bReturnPhysicalMaterial = true;
            if (!Capsule->LineTraceComponent(Hit, Start, End, Query) || Hit.GetActor() != Victim) return false;
        }
        Hit.TraceStart = Start;
        Hit.TraceEnd = End;
    } else {
        const auto *Notify = Sample.Notify.Get();
        if (!Notify || !Weapon.IsValid() || Weapon.Get() != FMythicNpcCombat::AttackWeapon(Source, GetClass())) return true;
        FMythicWeaponHitSample Shape;
        Shape.AttackerTransform = Frame;
        Shape.LocalOffset = Shape.SweepEndLocalOffset = Notify->HitboxLocationOffset;
        Shape.Radius = Notify->HitboxRadius;
        Shape.MaxTargets = Notify->MaxTargets;
        FMythicCombatQueryFilter Filter;
        Filter.SourceActor = Source;
        Filter.HarmScopeAbility = this;
        Filter.bFilterByHarm = true;
        Filter.bIncludeMassEntities = Target.Entity.IsSet() || !Victim->IsA<ACharacter>();
        TArray<FMythicCombatQueryHit> Hits, Resources;
        FMythicCombatQueryResolver::QueryWeaponHitSample(*Source->GetWorld(), Shape, Filter, Hits, Resources);
        auto* Found = Hits.FindByPredicate([&](const auto& Candidate) {
            return Target.Entity.IsSet() ? Candidate.MassEntity == Target.Entity && Candidate.EntityId == Target.Id
                : Candidate.Actor.Get() == Victim;
        });
        if (!Found || !Found->ClaimTarget(*Source->GetWorld())) return false;
        Hit = Found->ToHitResult();
    }
    TGuardValue<bool> Dispatch(bResolving, true);
    ApplyDamageContainerNative(MythicWeaponDamage::MakeDamageContainer(), {Hit}, {}, INDEX_NONE, Reach <= 0.f);
    return true;
}

bool UMythicNpcStrikeAbility::CanApplyDamageContainerTarget(const FGameplayAbilityTargetData &Data) const {
    const FHitResult *Hit = Data.GetHitResult();
    FMythicCombatCapsule Bounds;
    return bResolving && Hit && Target.Matches(Hit->GetActor()) && ResolveVictim(Bounds);
}

FGameplayEffectContextHandle UMythicNpcStrikeAbility::MakeEffectContext(FGameplayAbilitySpecHandle Handle,
                                                                         const FGameplayAbilityActorInfo *ActorInfo) const {
    auto Context = Super::MakeEffectContext(Handle, ActorInfo);
    if (Reach > 0.f) {
        if (auto *Mythic = FMythicGameplayEffectContext::ExtractEffectContext(Context)) {
            Mythic->DamageOrigin = GAS_HIT_NATURALATTACK;
        }
    }
    return Context;
}

void UMythicNpcStrikeAbility::FinishStrike(bool bCancelled) {
    if (IsActive()) EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), GetCurrentActivationInfo(), false, bCancelled);
}

void UMythicNpcStrikeAbility::EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                        FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) {
    Target = {};
    Weapon.Reset();
    Lease = 0;
    Reach = 0.f;
    Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UMythicAbilityTask_NpcStrike::Start(UMythicNpcStrikeAbility &Strike, TConstArrayView<FAttackHitSample> Samples,
                                        float Duration) {
    auto *Task = NewAbilityTask<UMythicAbilityTask_NpcStrike>(&Strike);
    Task->Contacts.Append(Samples.GetData(), Samples.Num());
    Task->Length = Duration;
    Task->ReadyForActivation();
}

void UMythicAbilityTask_NpcStrike::Activate() {
    Started = UMythicClockSubsystem::Now(*GetWorld());
    Advance();
}

void UMythicAbilityTask_NpcStrike::Advance() {
    Deadline = 0;
    auto *Strike = CastChecked<UMythicNpcStrikeAbility>(Ability);
    auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock) {
        Strike->FinishStrike(true);
        return;
    }
    const double Now = Clock->GetWorldTime();
    // Catch up from the original start after a hitch. Later samples can rescue a miss but cannot hit twice.
    while (Contacts.IsValidIndex(Next) && Started + Contacts[Next].OffsetSeconds <= Now) {
        const bool bDone = Strike->Contact(Contacts[Next++]);
        if (!ShouldBroadcastAbilityTaskDelegates()) return;
        if (bDone) Next = Contacts.Num();
    }
    if (Started + Length <= Now) {
        Strike->FinishStrike(false);
        return;
    }
    const double Due = Started + (Contacts.IsValidIndex(Next) ? Contacts[Next].OffsetSeconds : Length);
    Deadline = Clock->ScheduleAt(Due, FSimpleDelegate::CreateUObject(this, &ThisClass::Advance));
    if (!Deadline) Strike->FinishStrike(true);
}

void UMythicAbilityTask_NpcStrike::OnDestroy(bool bInOwnerFinished) {
    UMythicClockSubsystem::CancelHandle(GetWorld(), Deadline);
    Super::OnDestroy(bInOwnerFinished);
}
