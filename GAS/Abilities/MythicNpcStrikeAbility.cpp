#include "GAS/Abilities/MythicNpcStrikeAbility.h"

#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "Animation/AnimMontage.h"
#include "Components/PrimitiveComponent.h"
#include "GAS/Abilities/MythicAnimNotify_SphereOverlap.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Mass/MythicMassRowEvents.h"
#include "Settings/MythicCombatSettings.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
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

bool NaturalContact(const FTransform &Frame, const FMythicCombatCapsule &Target, float Reach, FMythicCombatQueryHit &Hit) {
    const FVector Start = Frame.GetLocation();
    const FVector Direction = (Target.Center - Start).GetSafeNormal2D();
    return FVector::DotProduct(Frame.GetRotation().GetForwardVector(), Direction)
            > GetDefault<UMythicCombatSettings>()->NpcStrikeMinFacingDot
        && FMythicCombatCapsule::IntersectSphere(Start, Reach, Target, Hit.ImpactPoint, Hit.ImpactNormal, Hit.Distance);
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
    return Npc && Npc->LifeComponent && !Npc->LifeComponent->IsDead()
        && Npc->HasStrikeSlot(Target.GetActor());
}

void UMythicNpcStrikeAbility::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                             FGameplayAbilityActivationInfo ActivationInfo,
                                             const FGameplayEventData *TriggerEventData) {
    AActor *Source = ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr;
    const auto *Husk = Cast<AMythicNpcHusk>(Source);
    const auto *Npc = Cast<AMythicNPCCharacter>(Source);
    const auto *Profile = Husk ? Husk->GetProfile() : nullptr;
    if ((!Profile && !Npc) || !Source->HasAuthority() || GetCurrentSourceObject() != Source) {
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
    if (Profile && Profile->Body.Strike) {
        Reach = Profile->Body.Reach * Husk->GetBodyScale();
        Duration = Profile->Body.StrikeDuration();
        const float Windup = Profile->Body.Windup;
        FMythicCombatQueryHit Contact;
        if (Reach <= 0.f || Windup <= 0.f || Duration < Windup || !NaturalContact(StrikeFrame(*Source), Victim, Reach, Contact)) {
            FinishStrike(true);
            return;
        }
        MinRecoveryEnd = Windup + GetDefault<UMythicCombatSettings>()->NpcStrikeMinRecoverySeconds;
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
    MythicMassRowEvents::RecordForActor(*Source, EMythicMassRowEventKind::Swing, Variant, Duration);
    UMythicAbilityTask_NpcStrike::Start(*this, Samples, FMath::Max(Duration, MinRecoveryEnd));
}

bool UMythicNpcStrikeAbility::Contact(const FAttackHitSample &Sample, const FAttackHitSample *Previous) {
    FMythicCombatCapsule Bounds;
    if (!ResolveVictim(Bounds)) return true;
    auto* Victim = Target.GetActor();
    auto *Source = GetAvatarActorFromActorInfo();
    const FTransform Frame = StrikeFrame(*Source);
    const FVector Start = Frame.GetLocation();

    FHitResult Hit;
    FMythicHarmScope Harm(*this, Source);
    if (Reach > 0.f) {
        FMythicCombatQueryHit Contact;
        if (!NaturalContact(Frame, Bounds, Reach, Contact)
            || !FMythicCombatQueryResolver::HasLineOfSight(*Source->GetWorld(), Start, Contact.ImpactPoint, Source, Victim)) {
            return false;
        }
        Contact.EntityId = Target.Id;
        Contact.MassEntity = Target.Entity;
        Contact.Actor = Victim;
        if (Victim) Contact.Component = Cast<UPrimitiveComponent>(Victim->GetRootComponent());
        if (!Contact.ClaimTarget(*Source->GetWorld())) return false;
        Hit = Contact.ToHitResult();
        Hit.TraceStart = Start;
        Hit.TraceEnd = Contact.ImpactPoint;
    } else {
        const auto *Notify = Sample.Notify.Get();
        if (!Notify || !Weapon.IsValid() || Weapon.Get() != FMythicNpcCombat::AttackWeapon(Source, GetClass())) return true;
        if (!FMythicCombatQueryResolver::HasLineOfSight(*Source->GetWorld(), Start, Bounds.Center, Source, Victim)) return false;
        const auto Shape = Notify->Sweep(Frame, Previous ? Previous->Notify.Get() : nullptr);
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
        const int32 Index = Next++;
        const bool bDone = Strike->Contact(Contacts[Index], Index > 0 ? &Contacts[Index - 1] : nullptr);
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
