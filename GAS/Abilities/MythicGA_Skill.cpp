
#include "MythicGA_Skill.h"

#include "GAS/MythicCombatComponent.h"
#include "MassEntitySubsystem.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/MythicStatComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Effects/MythicVitalEffect.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTagComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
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
    // A reduction as long as the effect still leaves a very short one. Zero would mean it has no duration at all.
    return Authored > 0.0f ? FMath::Max(MinScaledDuration, Authored + ModifierDelta + Bonus) : 0.0f;
}

float UMythicGA_Skill::ScaleMovementDistance(float Authored, float ModifierDelta) {
    return Authored > 0.0f ? FMath::Max(0.0f, Authored + ModifierDelta) : 0.0f;
}

float UMythicGA_Skill::ScaleStatusChance(float Authored, float ModifierDelta) {
    return MythicCombat::ClampProbability(Authored + ModifierDelta);
}

FVector UMythicGA_Skill::ComputeMovementDestination(const FVector &Start, const FVector &Forward, float Distance) {
    FVector Direction = Forward;
    if (!Direction.Normalize()) {
        return Start;
    }
    return Start + Direction * FMath::Max(0.0f, Distance);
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
    const auto *System = SourceSystem();
    const float RadiusBonus = UMythicStatComponent::Read(System, UMythicAttributeSet_Offense::GetSkillRadiusBonusAttribute());
    const float CountBonus = UMythicStatComponent::Read(System, UMythicAttributeSet_Offense::GetSkillTargetCountBonusAttribute());

    Resolved.Radius = ScaleRadius(Shape.Radius, RadiusBonus, Totals.RadiusDelta);
    // A single-target skill is one target by definition, whatever the asset typed in MaxTargets. Count gear and a
    // count modifier are still allowed to add to that, which is what turns a thrust into a piercing thrust.
    Resolved.MaxTargets = ScaleTargetCount(Shape.Shape == EMythicSkillShape::Single ? 1 : Shape.MaxTargets, CountBonus,
                                           Totals.TargetCountDelta);

    return Resolved;
}

float UMythicGA_Skill::ResolveSelfEffectDuration(float Authored) const {
    return ScaleDuration(Authored,
        UMythicStatComponent::Read(SourceSystem(), UMythicAttributeSet_Offense::GetSkillDurationBonusAttribute()),
        GetModifierTotals().DurationDelta);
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

void UMythicGA_Skill::OnWindowStarted_Implementation() {
    const bool bDashing = StartMovement();
    ApplySelfEffect();
    HitTargets();
    if (!bDashing) EndAbilityWindow(EMythicAbilityWindowEnd::Completed);
}

void UMythicGA_Skill::OnPredictedWindowStarted_Implementation() {
    // The server decides where a blink lands. A client that guessed wrong would snap back through what it passed.
    if (Movement == EMythicSkillMovement::Dash) StartDash();
}

void UMythicGA_Skill::OnWindowSignal_Implementation(FName Name, const FMythicAbilitySignal &Signal) {
    if (Name == UEnum::GetValueAsName(EMythicSkillMovement::Dash)) EndAbilityWindow(EMythicAbilityWindowEnd::Completed);
}

bool UMythicGA_Skill::StartMovement() {
    if (Movement == EMythicSkillMovement::Dash) return StartDash();
    if (Movement == EMythicSkillMovement::Teleport) Teleport();
    return false;
}

bool UMythicGA_Skill::StartDash() {
    const auto *Caster = GetWindowAvatar();
    const float Distance = ResolveMovementDistance();
    return Caster && Distance > 0.f && StartAbilityMovement(
        ComputeMovementDestination(Caster->GetActorLocation(), Caster->GetActorForwardVector(), Distance), MovementDuration,
        UEnum::GetValueAsName(Movement));
}

void UMythicGA_Skill::Teleport() {
    auto *Caster = GetWindowAvatar();
    auto *System = SourceSystem();
    const float Distance = ResolveMovementDistance();
    if (!Caster || !System || !(Distance > 0.f)) return;
    const FVector Start = Caster->GetActorLocation();
    System->OnAbilityMovementStarted.Broadcast({this, Start, GetStaminaPaid()});
    if (!IsWindowAuthority()) return;
    Caster->TeleportTo(ComputeMovementDestination(Start, Caster->GetActorForwardVector(), Distance), Caster->GetActorRotation());
    System->OnAbilityMovementEnded.Broadcast(this, Caster->GetActorLocation());
}

#if WITH_EDITOR
EDataValidationResult UMythicGA_Skill::IsDataValid(FDataValidationContext &Context) const {
    auto Result = Super::IsDataValid(Context);
    const auto Report = [&](const FText &Problem) {
        Context.AddError(Problem);
        Result = EDataValidationResult::Invalid;
    };
    if (HasDamage() && !MythicWeaponDamage::CanApplyToMass(Damage.DamageApplicationEffect.GetDefaultObject())) {
        Report(FText::Format(NSLOCTEXT("Mythic", "SkillDamageEffect", "Damage: set Damage Application Effect to {0}. NPCs cannot take this one."),
            FText::FromString(MythicWeaponDamage::GetApplicationEffectClass()->GetName())));
    }
    if (!SelfEffect || FMythicVitalEffect::Bind(*SelfEffect.GetDefaultObject(), 1.f, MythicEffectTranslation::NothingSupplied)) return Result;
    const auto &Effect = *SelfEffect.GetDefaultObject();
    const auto Buff = FMythicHeldEffect::Bind(Effect, 1.f, MythicEffectTranslation::NothingSupplied);
    if (!Buff) {
        const auto Problem = MythicEffectTranslation::UnsupportedHold(Effect, false);
        Report(FText::Format(NSLOCTEXT("Mythic", "SkillSelfEffect", "Self Effect ({0}): {1}"), FText::FromString(SelfEffect->GetName()),
            !Problem.IsEmpty() ? Problem : NSLOCTEXT("Mythic", "SkillSelfAmount", "Set its amounts in the effect. A skill does not supply them.")));
    } else if (Buff->Duration.IsZero() && SelfEffectDuration <= 0.f) {
        Report(NSLOCTEXT("Mythic", "SkillSelfDuration", "Set Self Effect Duration. Nothing else ends this buff."));
    }
    return Result;
}
#endif

void UMythicGA_Skill::ApplySelfEffect() {
    auto *System = IsWindowAuthority() && SelfEffect ? SourceSystem() : nullptr;
    if (!System) return;
    const auto &Effect = *SelfEffect.GetDefaultObject();
    if (const auto Grant = FMythicVitalEffect::Bind(Effect, CastLevel, MythicEffectTranslation::NothingSupplied)) {
        const FGameplayTagContainer Tags = UMythicTagComponent::Read(System);
        Grant->TryApply(*System, MakeEffectContext(), Tags);
        return;
    }
    auto Buff = FMythicHeldEffect::Bind(Effect, CastLevel, MythicEffectTranslation::NothingSupplied);
    const auto Clock = FMythicVitalSchedule::ForPlayer(*System);
    if (!Buff || !Clock) return;
    const float Authored = SelfEffectDuration > 0.f ? SelfEffectDuration : float(Buff->Duration.GetTotalSeconds());
    Buff->Duration = FTimespan::FromSeconds(ResolveSelfEffectDuration(Authored));
    // Nothing but its own duration ends a buff once the skill is over.
    if (Buff->Duration.IsZero()) return;
    Buff->Context = MakeEffectContext();
    Clock->Hold(*System, *Buff);
}

void UMythicGA_Skill::HitTargets() {
    auto *System = IsWindowAuthority() ? SourceSystem() : nullptr;
    const auto Source = MakeEffectContext();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Source);
    if (!System || !Context) return;
    Context->ActionFacets = Classification;
    FGameplayTagContainer Tags = Classification;
    Tags.AddTag(GAS_ABILITY_TYPE_SKILL);
    const FMythicDamageAction Strike{*this, *System, Tags};
    const FMythicAreaAction Area{ResolveShape(), HasDamage() ? &Damage : nullptr, ResolveStatusToApply(), ResolveStatusChance()};
    Area.Apply(Strike, Source);
}

int32 FMythicAreaAction::Apply(const FMythicDamageAction &Strike, FGameplayEffectContextHandle Source) const {
    auto *Owner = Strike.System.GetAvatarActor();
    auto *World = IsValid(Owner) ? Owner->GetWorld() : nullptr;
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Source);
    if (!World || !Owner->HasAuthority() || !Context || !(Scaled.Radius > 0.f) || !FMath::IsFinite(Scaled.Radius)) return 0;
    const FVector Forward = Owner->GetActorForwardVector();
    const FVector Origin = FMythicSkillTargeting::ResolveOrigin(Scaled, Owner->GetActorLocation(), Forward);
    FMythicHarmScope Harm(Strike.Action, Owner);
    FMythicCombatQueryFilter Filter;
    Filter.SourceActor = Owner;
    Filter.SourceEntityId = UMythicCombatRelationshipLibrary::ResolveEntityId(Owner);
    Filter.HarmAction = &Strike.Action;
    Filter.bFilterByHarm = true;
    Filter.bRequireAbilityTarget = true;

    TArray<FMythicCombatQueryHit> Found;
    FMythicCombatQueryResolver::QuerySphere(*World, Origin, Scaled.Radius, Filter, Found);

    if (bEnemiesOnly) {
        Found.RemoveAll([&](const FMythicCombatQueryHit &Hit) {
            return Hit.Kind == EMythicCombatQueryHitKind::MassEntity
                ? !UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(World, Filter.SourceEntityId, Hit.EntityId)
                : !UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(Owner, Hit.Actor.Get());
        });
    }
    TArray<FVector> Points;
    Points.Reserve(Found.Num());
    for (const auto &Hit : Found) {
        const auto *Actor = Hit.Actor.Get();
        Points.Add(Actor ? Actor->GetActorLocation() : Hit.ImpactPoint);
    }

    TArray<int32> Selected;
    FMythicSkillTargeting::SelectTargets(Scaled, Origin, Forward, Points, Selected);
    if (Selected.IsEmpty()) return 0;

    auto *Living = Filter.SourceEntityId.IsValid() ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    auto *Mass = Living ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    TArray<FHitResult> Hits;
    TArray<FMythicMassContact> MassHits;
    for (int32 Index : Selected) {
        auto &Hit = Found[Index];
        if (Mass && Hit.Kind == EMythicCombatQueryHitKind::MassEntity) {
            const FMythicStrikeTarget Target{Hit.MassEntity, Hit.EntityId};
            if (Living->MassCombat().CanReceive(Mass->GetMutableEntityManager(), Target)) {
                MassHits.Add(FMythicMassContact{Target, Hit.ToHitResult(Origin), Hits.Num()});
                continue;
            }
        }
        if (Hit.Actor.IsValid()) Hits.Add(Hit.ToHitResult(Origin));
    }
    const int32 Count = Hits.Num() + MassHits.Num();
    if (!Count) return 0;
    if (Damage) {
        if (!Strike.Apply(*Damage, Source, Hits, MassHits)) return 0;
    } else if (!Status.IsValid() || !FMythicDamageAction::ResolveHitEquipment(*Context, Strike.System, Strike.AssetTags)) {
        return 0;
    }
    auto *ASC = &Strike.System;
    if (!Status.IsValid() || !IsValid(Owner) || !IsValid(ASC) || ASC->GetAvatarActor() != Owner) return Count;

    // A status follows the damage order and reuses each recipient's roll.
    using namespace MythicCombat;
    const auto ApplyActor = [&](int32 Index) {
        if (IsValid(ASC) && ASC->GetAvatarActor() == Owner) {
            MythicCombat::ApplySkillStatus(Strike.Action, Owner, Hits[Index].GetActor(), Status, Chance, Duration, Source);
        }
    };
    const auto &Id = Filter.SourceEntityId;
    const auto ApplyMass = [&](const FMythicMassContact &Hit) {
        if (!Mass || !IsValid(ASC) || ASC->GetAvatarActor() != Owner
            || !FMythicHarmScope::Admit(Strike.Action, World, Id, Hit.Target.Id)) return;
        auto &Combat = Living->MassCombat();
        auto &Manager = Mass->GetMutableEntityManager();
        auto Key = Harm.StatusHit(Hit.Target.Id);
        if (!Key.IsValid()) Key = Combat.Reserve(Manager, Id, Hit.Target);
        if (!Key.IsValid()) return;
        const FHitRolls Rolls(Key);
        if (!RollSucceeds(Chance, Rolls.Roll(ERollLane::SkillStatus))) return;
        MythicCombat::ApplyMassStatus(Combat, Manager, Hit.Target, Id, Key, *ASC, *Context, Status, Duration);
    };
    FMythicMassContact::VisitInOrder(Hits.Num(), MassHits, ApplyActor, ApplyMass);
    return Count;
}
