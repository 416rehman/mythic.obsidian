
#include "MythicGA_Skill.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Abilities/Tasks/AbilityTask_ApplyRootMotionMoveToForce.h"
#include "Abilities/Tasks/AbilityTask_PlayMontageAndWait.h"
#include "Abilities/Tasks/AbilityTask_WaitGameplayEvent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/RootMotionSource.h"

#include "GAS/Abilities/MythicGA_Triggered.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicTags_GAS.h"
#include "Progression/Skills/MythicSkillComponent.h"

float FMythicSkillTargeting::CosineHalfAngle(float AngleDegrees) {
    // A full turn takes everything, and nothing wider than a full turn exists.
    const float Width = FMath::Clamp(AngleDegrees, 0.0f, 360.0f);
    return FMath::Cos(FMath::DegreesToRadians(Width * 0.5f));
}

FVector FMythicSkillTargeting::ResolveOrigin(const FMythicSkillShape &Shape, const FVector &ActorLocation, const FVector &Forward) {
    FVector Direction = Forward;
    if (!Direction.Normalize()) {
        return ActorLocation;
    }
    return ActorLocation + Direction * Shape.ForwardOffset;
}

bool FMythicSkillTargeting::IsInside(const FMythicSkillShape &Shape, const FVector &Origin, const FVector &Forward, const FVector &Point) {
    if (Shape.Radius <= 0.0f) {
        return false;
    }

    const FVector ToPoint = Point - Origin;
    if (ToPoint.SizeSquared() > Shape.Radius * Shape.Radius) {
        return false;
    }
    if (Shape.Shape == EMythicSkillShape::Sphere || Shape.Shape == EMythicSkillShape::Single) {
        return true;
    }

    FVector Direction = ToPoint;
    FVector Facing = Forward;
    if (Shape.Shape == EMythicSkillShape::Arc) {
        Direction.Z = 0.0f;
        Facing.Z = 0.0f;
    }
    // A target standing on the caster, or a caster with no facing, has no angle to fail.
    if (!Direction.Normalize() || !Facing.Normalize()) {
        return true;
    }

    return FVector::DotProduct(Facing, Direction) >= CosineHalfAngle(Shape.AngleDegrees);
}

void FMythicSkillTargeting::SelectTargets(const FMythicSkillShape &Shape, const FVector &Origin, const FVector &Forward,
                                          const TArray<FVector> &Points, TArray<int32> &OutSelected) {
    OutSelected.Reset();

    for (int32 Index = 0; Index < Points.Num(); ++Index) {
        if (IsInside(Shape, Origin, Forward, Points[Index])) {
            OutSelected.Add(Index);
        }
    }

    OutSelected.Sort([&Points, &Origin](const int32 &A, const int32 &B) {
        return FVector::DistSquared(Points[A], Origin) < FVector::DistSquared(Points[B], Origin);
    });

    if (Shape.MaxTargets > 0 && OutSelected.Num() > Shape.MaxTargets) {
        OutSelected.SetNum(Shape.MaxTargets);
    }
}

FMythicSkillModifierTotals FMythicSkillModifierTotals::Sum(const TArray<FMythicSkillModifier> &Modifiers, const TArray<int32> &ActiveIndices) {
    FMythicSkillModifierTotals Totals;

    for (const int32 Index : ActiveIndices) {
        if (!Modifiers.IsValidIndex(Index)) {
            continue;
        }
        const FMythicSkillModifier &Modifier = Modifiers[Index];

        Totals.RadiusDelta += Modifier.RadiusDelta;
        Totals.TargetCountDelta += Modifier.TargetCountDelta;
        Totals.DurationDelta += Modifier.DurationDelta;
        Totals.MovementDistanceDelta += Modifier.MovementDistanceDelta;
        Totals.StatusChanceDelta += Modifier.StatusChanceDelta;
        if (Modifier.StatusOverride.IsValid()) {
            Totals.StatusOverride = Modifier.StatusOverride;
        }
    }

    return Totals;
}

float UMythicGA_Skill::ScaleRadius(float Authored, float Bonus, float ModifierDelta) {
    return FMath::Max(0.0f, Authored + ModifierDelta + Bonus);
}

int32 UMythicGA_Skill::ScaleTargetCount(int32 Authored, float Bonus, int32 ModifierDelta) {
    // The gate is the authored number alone. Summing the delta in first would let a modifier that takes a target
    // away from a one-target skill read as 0 - uncapped - and turn a thrust into a skill that hits the whole room.
    if (Authored <= 0) {
        return 0;
    }
    return FMath::Max(1, Authored + ModifierDelta + FMath::RoundToInt(Bonus));
}

float UMythicGA_Skill::ScaleDuration(float Authored, float Bonus, float ModifierDelta) {
    // Floors at a tick rather than 0. A reduction big enough to zero the duration must still read as "very short";
    // returning 0 would mean "instant" to GAS and "leave it alone" to the caller, both of which are longer, not
    // shorter, than what the stat asked for.
    return Authored > 0.0f ? FMath::Max(MinScaledDuration, Authored + ModifierDelta + Bonus) : 0.0f;
}

float UMythicGA_Skill::ScaleMovementDistance(float Authored, float ModifierDelta) {
    return Authored > 0.0f ? FMath::Max(0.0f, Authored + ModifierDelta) : 0.0f;
}

float UMythicGA_Skill::ScaleStatusChance(float Authored, float ModifierDelta) {
    return MythicCombat::ClampProbability(Authored + ModifierDelta);
}

float UMythicGA_Skill::GetSkillDurationBonus() const {
    const UMythicAttributeSet_Offense *Offense = GetOffenseSet();
    return Offense ? Offense->GetSkillDurationBonus() : 0.0f;
}

FVector UMythicGA_Skill::ComputeMovementDestination(const FVector &Start, const FVector &Forward, float Distance) {
    FVector Direction = Forward;
    if (!Direction.Normalize()) {
        return Start;
    }
    return Start + Direction * FMath::Max(0.0f, Distance);
}

const UMythicAttributeSet_Offense *UMythicGA_Skill::GetOffenseSet() const {
    const UAbilitySystemComponent *ASC = GetAbilitySystemComponentFromActorInfo();
    return ASC ? ASC->GetSet<UMythicAttributeSet_Offense>() : nullptr;
}

UMythicSkillDefinition *UMythicGA_Skill::GetSkillDefinition() const {
    return Cast<UMythicSkillDefinition>(GetCurrentSourceObject());
}

UMythicSkillComponent *UMythicGA_Skill::GetSkillComponent() const {
    const FGameplayAbilityActorInfo *Info = GetCurrentActorInfo();
    if (!Info) {
        return nullptr;
    }

    // The component sits beside the ASC on the player state. Asking the avatar's own state as well keeps the fold
    // working wherever the ASC lives, rather than going quietly inert if it ever moves onto the pawn.
    if (const AActor *Owner = Info->OwnerActor.Get()) {
        if (UMythicSkillComponent *Found = Owner->FindComponentByClass<UMythicSkillComponent>()) {
            return Found;
        }
    }
    const APawn *Avatar = Cast<APawn>(Info->AvatarActor.Get());
    const APlayerState *PlayerState = Avatar ? Avatar->GetPlayerState() : nullptr;
    return PlayerState ? PlayerState->FindComponentByClass<UMythicSkillComponent>() : nullptr;
}

FMythicSkillModifierTotals UMythicGA_Skill::GetModifierTotals() const {
    const UMythicSkillDefinition *Definition = GetSkillDefinition();
    const UMythicSkillComponent *Skills = Definition ? GetSkillComponent() : nullptr;
    if (!Skills) {
        return FMythicSkillModifierTotals();
    }
    return FMythicSkillModifierTotals::Sum(Definition->Modifiers, Skills->GetActiveModifiers(Definition));
}

FMythicSkillShape UMythicGA_Skill::ResolveShape() const {
    FMythicSkillShape Resolved = Shape;

    const FMythicSkillModifierTotals Totals = GetModifierTotals();
    const UMythicAttributeSet_Offense *Offense = GetOffenseSet();
    const float RadiusBonus = Offense ? Offense->GetSkillRadiusBonus() : 0.0f;
    const float CountBonus = Offense ? Offense->GetSkillTargetCountBonus() : 0.0f;

    Resolved.Radius = ScaleRadius(Shape.Radius, RadiusBonus, Totals.RadiusDelta);
    // A single-target skill is one target by definition, whatever the asset typed in MaxTargets. Count gear and a
    // count modifier are still allowed to add to that, which is what turns a thrust into a piercing thrust.
    Resolved.MaxTargets = ScaleTargetCount(Shape.Shape == EMythicSkillShape::Single ? 1 : Shape.MaxTargets, CountBonus,
                                           Totals.TargetCountDelta);

    return Resolved;
}

float UMythicGA_Skill::ResolveSelfEffectDuration() const {
    return ScaleDuration(SelfEffectDuration, GetSkillDurationBonus(), GetModifierTotals().DurationDelta);
}

float UMythicGA_Skill::ResolveMovementDistance() const {
    return ScaleMovementDistance(MovementDistance, GetModifierTotals().MovementDistanceDelta);
}

FGameplayTag UMythicGA_Skill::ResolveStatusToApply() const {
    const FGameplayTag Override = GetModifierTotals().StatusOverride;
    return Override.IsValid() ? Override : StatusToApply;
}

float UMythicGA_Skill::ResolveStatusChance() const {
    return ScaleStatusChance(StatusChance, GetModifierTotals().StatusChanceDelta);
}

void UMythicGA_Skill::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                      const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData *TriggerEventData) {
    Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);

    if (!CommitAbility(Handle, ActorInfo, ActivationInfo)) {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    // One cast is one use, so it is counted here and not in ExecutePayload: a montage carrying three impact notifies
    // runs the payload three times, and a skill that finds nobody has still been practised. Authority mode only, so
    // the predicting client counts nothing there is no way to take back.
    UMythicSkillDefinition *Practised = HasAuthority(&ActivationInfo) ? GetSkillDefinition() : nullptr;
    if (UMythicSkillComponent *Skills = Practised ? GetSkillComponent() : nullptr) {
        Skills->RecordSkillUse(Practised);
    }

    UAbilityTask_ApplyRootMotionMoveToForce *Dash = StartMovement();
    const bool bOutlivesActivation = (Montage != nullptr) || (Dash != nullptr);

    // An impact event with nothing to outlive the activation could never arrive, because the ability would have
    // ended first. Such a skill hits early rather than never.
    if (ImpactEventTag.IsValid() && bOutlivesActivation) {
        UAbilityTask_WaitGameplayEvent *Impact = UAbilityTask_WaitGameplayEvent::WaitGameplayEvent(this, ImpactEventTag, nullptr, false, true);
        Impact->EventReceived.AddDynamic(this, &UMythicGA_Skill::OnImpact);
        Impact->ReadyForActivation();
    }
    else {
        ExecutePayload();
    }

    if (Montage) {
        UAbilityTask_PlayMontageAndWait *Play = UAbilityTask_PlayMontageAndWait::CreatePlayMontageAndWaitProxy(
            this, NAME_None, Montage, GetClampedAttackSpeedPlayRate());
        // Not OnBlendOut: it fires as the blend starts, and ending there stops the montage mid-blend.
        Play->OnCompleted.AddDynamic(this, &UMythicGA_Skill::OnSkillFinished);
        Play->OnInterrupted.AddDynamic(this, &UMythicGA_Skill::OnSkillFinished);
        Play->OnCancelled.AddDynamic(this, &UMythicGA_Skill::OnSkillFinished);
        Play->ReadyForActivation();
        return;
    }

    // Ending the ability tears its tasks down, so a dash with no montage has to outlive the activation itself.
    if (Dash) {
        Dash->OnTimedOut.AddDynamic(this, &UMythicGA_Skill::OnSkillFinished);
        Dash->OnTimedOutAndDestinationReached.AddDynamic(this, &UMythicGA_Skill::OnSkillFinished);
        return;
    }

    EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
}

void UMythicGA_Skill::OnImpact(FGameplayEventData Payload) {
    ExecutePayload();
}

void UMythicGA_Skill::OnSkillFinished() {
    EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, false);
}

UAbilityTask_ApplyRootMotionMoveToForce *UMythicGA_Skill::StartMovement() {
    ACharacter *Character = Cast<ACharacter>(GetAvatarActorFromActorInfo());
    const float Distance = ResolveMovementDistance();
    if (!Character || Movement == EMythicSkillMovement::None || Distance <= 0.0f) {
        return nullptr;
    }

    const FVector Destination = ComputeMovementDestination(Character->GetActorLocation(), Character->GetActorForwardVector(), Distance);

    if (Movement == EMythicSkillMovement::Teleport) {
        // No prediction on a blink: a client that guesses a destination the server refuses snaps back through
        // whatever it blinked past. The dash below is predicted because the movement component replays it.
        if (HasAuthority(&CurrentActivationInfo)) {
            Character->TeleportTo(Destination, Character->GetActorRotation());
        }
        return nullptr;
    }

    UAbilityTask_ApplyRootMotionMoveToForce *Dash = UAbilityTask_ApplyRootMotionMoveToForce::ApplyRootMotionMoveToForce(
        this, FName("SkillDash"), Destination, FMath::Max(0.01f, MovementDuration), false, MOVE_Walking, false, nullptr,
        ERootMotionFinishVelocityMode::ClampVelocity, FVector::ZeroVector, 0.0f);
    if (Dash) {
        Dash->ReadyForActivation();
    }
    return Dash;
}

void UMythicGA_Skill::ExecutePayload() {
    // The server decides every outcome. It also has to: a payload run from a task callback is outside the
    // activation's prediction window, so a predicted copy of it would never be rolled back.
    if (!HasAuthority(&CurrentActivationInfo)) {
        return;
    }

    AActor *Owner = GetAvatarActorFromActorInfo();
    if (!Owner) {
        return;
    }

    ApplySelfEffect();

    const FMythicSkillShape Scaled = ResolveShape();
    const FVector Forward = Owner->GetActorForwardVector();
    const FVector Origin = FMythicSkillTargeting::ResolveOrigin(Scaled, Owner->GetActorLocation(), Forward);

    FMythicHarmScope Harm(*this, Owner);
    TArray<FHitResult> Hits;
    GatherTargets(Scaled, Origin, Forward, Hits);
    if (Hits.IsEmpty()) {
        return;
    }

    if (HasDamage()) {
        FMythicDamageContainerSpec Spec = MakeDamageContainerSpec(Damage);
        MarkSpecAsSkill(Spec);
        AddTargetsToDamageContainerSpec(Spec, Hits, TArray<AActor *>());
        ApplyDamageContainerSpec(Spec);
    }

    const FGameplayTag Status = ResolveStatusToApply();
    if (Status.IsValid()) {
        ApplyStatus(Hits, Owner, Status, ResolveStatusChance());
    }
}

void UMythicGA_Skill::GatherTargets(const FMythicSkillShape &Scaled, const FVector &Origin, const FVector &Forward,
                                    TArray<FHitResult> &OutHits) const {
    AActor *Owner = GetAvatarActorFromActorInfo();
    const UWorld *World = Owner ? Owner->GetWorld() : nullptr;
    if (!World || Scaled.Radius <= 0.0f) {
        return;
    }

    FMythicCombatQueryFilter Filter;
    Filter.SourceActor = Owner;
    Filter.SourceEntityId = UMythicCombatRelationshipLibrary::ResolveEntityId(Owner);
    Filter.HarmScopeAbility = this;
    Filter.ObjectQueryParams = FCollisionObjectQueryParams(ECC_Pawn);
    Filter.bIncludeMassEntities = true;
    Filter.bIncludeActors = true;
    Filter.bExcludeSource = true;
    Filter.bExcludeDead = true;
    Filter.bFilterByHarm = true;

    TArray<FMythicCombatQueryHit> Found;
    FMythicCombatQueryResolver::QuerySphere(*World, Origin, Scaled.Radius, Filter, Found);

    TSet<const AActor *> Seen;
    TArray<FHitResult> Candidates;
    TArray<FVector> Points;
    Candidates.Reserve(Found.Num());
    Points.Reserve(Found.Num());
    for (const FMythicCombatQueryHit &QueryHit : Found) {
        const AActor *Victim = QueryHit.Actor.Get();
        if (!Victim || Victim == Owner || Seen.Contains(Victim)) {
            continue;
        }
        if (!UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Victim)) {
            continue;
        }
        Seen.Add(Victim);
        Candidates.Add(QueryHit.ToHitResult());
        Points.Add(Victim->GetActorLocation());
    }

    TArray<int32> Selected;
    FMythicSkillTargeting::SelectTargets(Scaled, Origin, Forward, Points, Selected);

    OutHits.Reserve(Selected.Num());
    for (const int32 Index : Selected) {
        OutHits.Add(Candidates[Index]);
    }
}

void UMythicGA_Skill::ApplySelfEffect() {
    if (!SelfEffect) {
        return;
    }

    const FGameplayEffectSpecHandle SpecHandle = MakeOutgoingGameplayEffectSpec(SelfEffect, GetAbilityLevel());
    if (!SpecHandle.IsValid() || !SpecHandle.Data.IsValid()) {
        return;
    }

    // An authored 0 means "whatever the effect says", so the base to add gear to is the spec's own duration, not
    // zero. Reading it back is what keeps a +2s bonus from replacing a 15s stance with a 2s one.
    const float Authored = SelfEffectDuration > 0.0f ? SelfEffectDuration : SpecHandle.Data->GetDuration();
    if (Authored > 0.0f) {
        SpecHandle.Data->SetDuration(ScaleDuration(Authored, GetSkillDurationBonus(), GetModifierTotals().DurationDelta), true);
    }

    K2_ApplyGameplayEffectSpecToOwner(SpecHandle);
}

void UMythicGA_Skill::ApplyStatus(const TArray<FHitResult> &Hits, AActor *Instigator, const FGameplayTag &Status, float Chance, float DurationOverride) const {
    for (const FHitResult &Hit : Hits) {
        AActor *Target = Hit.GetActor();
        if (!Target || !FMythicHarmScope::Admit(*this, Instigator, Target)) {
            continue;
        }
        const auto Key = FMythicHarmScope::StatusHit(*this, Instigator, Target);
        const MythicCombat::FHitRolls Rolls(Key);
        if (!MythicCombat::RollSucceeds(Chance, Rolls.Roll(MythicCombat::ERollLane::SkillStatus))) {
            continue;
        }
        // The resistance gate a weapon proc passes through, so a skill cannot ignore what a proc respects.
        const float Survives = UMythicGA_Triggered::SurviveChanceFromResistance(
            UMythicGA_Triggered::GetStatusResistance(Target, Status));
        if (!MythicCombat::RollSucceeds(Survives, Rolls.Roll(MythicCombat::ERollLane::ResistSkillStatus))) {
            continue;
        }
        UMythicStatusRegistry::ApplyStatusToActorWithContext(Target, Status, Instigator, DurationOverride, {}, this, Key);
    }
}

void UMythicGA_Skill::MarkSpecAsSkill(FMythicDamageContainerSpec &Spec) {
    const FGameplayTagContainer SkillTag(GAS_ABILITY_TYPE_SKILL);

    if (Spec.DamageApplicationEffectSpec.IsValid() && Spec.DamageApplicationEffectSpec.Data.IsValid()) {
        Spec.DamageApplicationEffectSpec.Data->AppendDynamicAssetTags(SkillTag);
    }
    if (Spec.DamageCalculationEffectSpec.IsValid() && Spec.DamageCalculationEffectSpec.Data.IsValid()) {
        Spec.DamageCalculationEffectSpec.Data->AppendDynamicAssetTags(SkillTag);
    }
}
