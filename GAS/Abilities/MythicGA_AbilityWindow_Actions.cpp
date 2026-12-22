#include "MythicGA_AbilityWindow.h"
#include "AbilitySystemGlobals.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicStatContribution.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/Combat/MythicImpactGeometry.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "MassEntitySubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "Settings/MythicCombatSettings.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Misc/ScopeExit.h"

float UMythicGA_AbilityWindow::GetAbilityParameter(FName Name,float Fallback) const {
    if (const float* Value=Parameters.Find(Name)) return *Value;
    return FMath::IsFinite(Fallback) ? Fallback : 0;
}

bool UMythicGA_AbilityWindow::CaptureActionSource() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_CaptureActionSource);
    if (ActionProfiles.IsEmpty()) return true;
    if (bCleaned || !IsAuthority() || !WindowAvatar.IsValid()
        || WindowAvatar.Get()!=CurrentPawn() || !CheckTargetIncarnation(WindowAvatar.Get())) return false;
    auto* ASC=SourceSystem();
    auto Source=MakeShared<FMythicAbilityActionSource>();
    ASC->GetOwnedGameplayTags(Source->StateTags);
    Source->AbilityFacets=Classification;
    bool bHasOffensiveWork=false;
    for (const auto& Profile:ActionProfiles) {
        TArray<FText> Errors;
        if (!Profile.Value.Validate(Errors)) return false;
        bHasOffensiveWork|=Profile.Value.Work==EMythicAbilityActionWork::Offensive;
    }
    if (bHasOffensiveWork) {
    GetDefault<UMythicDamageCalculation>()->CaptureActionAttributes(ASC,*Source);
    GetDefault<UMythicDamageApplication>()->CaptureActionAttributes(ASC,*Source);
    const auto* Settings=GetDefault<UMythicCombatSettings>();
    for (const auto& Contribution:Settings->StatContributions.Contributions) {
        const auto& Attribute=Contribution.SourceStat;
        if (!Attribute.IsValid() || Source->Stats.Contains(Attribute)) continue;
        const float Value=ASC->HasAttributeSetForAttribute(Attribute) ? ASC->GetNumericAttribute(Attribute) : 0;
        Source->Stats.Add(Attribute,FMath::IsFinite(Value) ? Value : 0);
    }
    auto CaptureStatusStat=[&](const FGameplayAttribute& Attribute) {
        if (!Attribute.IsValid() || Source->Stats.Contains(Attribute) || !ASC->HasAttributeSetForAttribute(Attribute)) return;
        const float Value=ASC->GetNumericAttribute(Attribute); Source->Stats.Add(Attribute,FMath::IsFinite(Value) ? Value : 0);
    };
    CaptureStatusStat(UMythicAttributeSet_Offense::GetStatusThresholdReductionAttribute());
    if (const auto* GI=GetWorld()->GetGameInstance()) if (const auto* Registry=GI->GetSubsystem<UMythicStatusRegistry>()) {
        for (const auto* Status:Registry->GetAllStatuses()) if (Status) {
            CaptureStatusStat(Status->BonusDamageAttribute); CaptureStatusStat(Status->DurationMultiplierAttribute); CaptureStatusStat(Status->ControlMagnitudeAttribute);
        }
    }
    Source->ControlDamageMultiplier=UMythicStatusRegistry::GetControlReductionMultiplier(ASC,GAS_DEBUFF_WEAKENED,Settings->WeakenedDamagePenalty);
    }
    for (const auto& Profile:ActionProfiles) for (const auto& Attribute:Profile.Value.SourceAttributes) {
        if (!ASC->HasAttributeSetForAttribute(Attribute)) return false;
        const float Value=ASC->GetNumericAttribute(Attribute);
        if (!FMath::IsFinite(Value)) return false;
        Source->Stats.FindOrAdd(Attribute)=Value;
    }
    Source->CaptureAdditionalAttributes(*ASC);
    FMythicActionAffixSnapshot Equipment;
    const auto* Affixes=ASC->GetOwner() ? ASC->GetOwner()->FindComponentByClass<UMythicAffixApplicationComponent>() : nullptr;
    if (Affixes && !Affixes->CaptureActionAffixState(Equipment)) return false;
    int32 RemainingProfiles = ActionProfiles.Num();
    ActionSources.Reserve(RemainingProfiles);
    for (const auto& Profile:ActionProfiles) {
        TMap<FGameplayAttribute,float> Bases;
        if (!UMythicAffixApplicationComponent::ResolveActionEquipmentBases(Equipment,Profile.Value.Facets,Classification,Source->StateTags,Bases)) { ActionSources.Reset(); return false; }
        // Only the last profile can change the original source without affecting its siblings.
        auto PerAction = --RemainingProfiles == 0 ? Source : MakeShared<FMythicAbilityActionSource>(*Source);
        PerAction->EquipmentBases = MoveTemp(Bases);
        PerAction->GetEvaluationTags(Profile.Value.Facets, PerAction->EvaluationTags);
        for (auto& Stat:PerAction->Stats) {
            float Value=0;
            if (PerAction->EvaluateStat(Stat.Key,PerAction->EvaluationTags,nullptr,Value)) Stat.Value=Value;
            else if (ASC->HasAttributeSetForAttribute(Stat.Key)) { ActionSources.Reset(); return false; }
        }
        ActionSources.Add(Profile.Key, MoveTemp(PerAction));
    }
    Source->FinishCapture();
    return true;
}

FGuid UMythicGA_AbilityWindow::BeginAbilityAction(FName ActionId) {
    if (!IsWindowAuthority() || !bHasReactionLineage) return {};
    const auto* Profile=ActionProfiles.Find(ActionId);
    const auto* PerActionSource=ActionSources.Find(ActionId);
    if (!Profile || !PerActionSource || Profile->Shares.Num() != 1) return {};
    const FGuid Serial=ActivationId;
    const FGuid GroupId=FGuid::NewGuid();
    auto Group=MakeShared<FActionGroup>();
    Group->Activation=Serial; Group->Profile=*Profile;
    Group->ClaimedTargets.SetNum(Profile->Shares.Num());
    auto Snapshot=MakeShared<FMythicAbilityActionSnapshot>();
    Snapshot->Source=*PerActionSource; Snapshot->ActionId=ActionId; Snapshot->Facets=Profile->Facets;
    Group->Context=MakeEffectContext();
    auto* Context=FMythicGameplayEffectContext::ExtractEffectContext(Group->Context);
    if (!Context) return {};
    Context->ActionSnapshot=Snapshot; Context->ActionId=ActionId; Context->ActionGroupId=GroupId;
    Context->ActionFacets=Snapshot->Facets; Context->DamageOrigin=GAS_HIT_SKILL;
    if (Profile->Work==EMythicAbilityActionWork::Utility) {
        ActionGroups.Add(GroupId,Group); return GroupId;
    }
    // A cast can open a group before any contact. All its targets share the server's group roll.
    Context->ActionShare = Profile->Shares[0];
    Context->SourceRolls = {GroupId};
    const MythicCombat::FHitRolls Rolls(Context->SourceRolls);
    if (Profile->StatusApplication != EMythicAbilityStatusApplication::None
        && MythicCombat::RollSucceeds(Profile->StatusChance, Rolls.Roll(MythicCombat::ERollLane::SkillStatus))) {
        const auto *Instance = GetWorld()->GetGameInstance();
        const auto *Registry = Instance ? Instance->GetSubsystem<UMythicStatusRegistry>() : nullptr;
        auto &Status = Group->Damage.SkillStatus;
        Status.Definition = Registry ? Registry->FindStatus(Profile->StatusType) : nullptr;
        if (!Status.Definition.IsValid()) return {};
        Status.Duration = Profile->StatusDuration;
        if (Profile->StatusApplication == EMythicAbilityStatusApplication::Buildup) Status.Buildup = Profile->BuildupAmount;
    }
    Snapshot->RolledDamage = Rolls.Damage(Profile->MinimumDamage, Profile->MaximumDamage);
    Snapshot->bScaleWithPrimaryStats = Profile->bScaleWithPrimaryStats;
    if (!FMath::IsFinite(Snapshot->RolledDamage) || Snapshot->RolledDamage<0) return {};
    if (!PrepareDamage(*Group)) return {};
    if (Serial!=ActivationId || !IsWindowAuthority()) return {};
    ActionGroups.Add(GroupId,Group);
    return GroupId;
}

bool UMythicGA_AbilityWindow::PrepareDamage(FActionGroup &Group) const {
    auto *ASC = SourceSystem();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Group.Context);
    const auto &Damage = Group.Profile.Damage;
    if (!ASC || !Context || !Damage.DamageApplicationEffect || !Damage.DamageCalculationEffect) return false;
    Group.Level = CastLevel;
    FGameplayTagContainer WorkTags = Context->ActionFacets;
    WorkTags.AddTag(GAS_ABILITY_TYPE_SKILL);
    const auto MakeWork = [&](TSubclassOf<UGameplayEffect> Effect) {
        auto Spec = ASC->MakeOutgoingSpec(Effect, Group.Level, Group.Context);
        if (Spec.IsValid()) Spec.Data->AppendDynamicAssetTags(WorkTags);
        return Spec;
    };
    if (!Group.Damage.Capture(Damage.DamageApplicationEffect.GetDefaultObject(), Group.Context, WorkTags)) {
        Group.ActorApplication = MakeWork(Damage.DamageApplicationEffect);
        if (!Group.ActorApplication.IsValid()) return false;
    }
    if (Context->ActionSnapshot && UMythicDamageCalculation::CanResolveSourceDirectly(*ASC, Damage.DamageCalculationEffect.GetDefaultObject())) {
        UMythicDamageCalculation::ResolveActionIntents(*Context, nullptr, UMythicStatusRegistry::OnHitFor(ASC));
        return true;
    }
    const auto Calculation = MakeWork(Damage.DamageCalculationEffect);
    return Calculation.IsValid() && (UMythicDamageCalculation::TryResolveSource(*ASC, Calculation)
        || ASC->ApplyGameplayEffectSpecToSelf(*Calculation.Data).WasSuccessfullyApplied());
}

void UMythicGA_AbilityWindow::ApplyAbilityPayload(AActor *Target, FName Row, float Scalar) {
    const auto *Payload = Payloads.Find(Row);
    const auto &Bounds = GetDefault<UMythicCombatSettings>()->AbilityQueries;
    if (!IsWindowAuthority() || !bHasReactionLineage || !Payload || !IsValidAbilityTarget(Target, false, false)
        || !FMath::IsFinite(Scalar) || Scalar < 0.f || !Bounds.InReach(Origin, Target->GetActorLocation())) return;
    auto *Avatar = WindowAvatar.Get();
    auto Source = MakeEffectContext();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Source);
    if (!Context) return;
    const FGuid Serial = ActivationId;
    FMythicHarmScope Harm(*this, Avatar);
    if (Payload->Damage.DamageCalculationEffect && Payload->Damage.DamageApplicationEffect && Scalar > 0.f) {
        if (!FMythicHarmScope::Admit(*this, Avatar, Target)) return;
        Context->ActionFacets = Classification;
        FMythicHarmScope::Bind(*this, Source);
        Context->SourceRolls = FMythicHarmScope::ClaimHit(Source, Avatar, Target);
        Context->SetBonusDamageMultiplier(Scalar);
        auto *Owner = GetSkillComponent()->GetOwner();
        const auto *Affixes = Owner->FindComponentByClass<UMythicAffixApplicationComponent>();
        if (Affixes && !Affixes->ResolveHitBases(Classification, FGameplayTagContainer::EmptyContainer, Context->HitBases)) return;
        const FGuid Handle = FGuid::NewGuid();
        auto Group = MakeShared<FActionGroup>();
        Group->Activation = Serial;
        Group->Context = Source;
        Group->Profile.Damage = Payload->Damage;
        Group->ClaimedTargets.SetNum(Group->Profile.Shares.Num());
        if (!PrepareDamage(*Group) || Serial != ActivationId || !IsWindowAuthority()) return;
        ActionGroups.Add(Handle, Group);
        ApplyAbilityAction(Target, Handle, 0);
        ActionGroups.Remove(Handle);
    }
    if (Serial != ActivationId || !IsWindowAuthority() || !Payload->Status.IsValid() || !IsValidAbilityTarget(Target, false, false)) return;
    MythicCombat::ApplySkillStatus(*this, Avatar, Target, Payload->Status, FMath::Clamp(Payload->Chance, 0.f, 1.f),
        Payload->StatusDuration, Source);
}

void UMythicGA_AbilityWindow::EndAbilityAction(FGuid ActionHandle) {
    if (IsWindowAuthority()) ActionGroups.Remove(ActionHandle);
}

FMythicAbilityDamageResult UMythicGA_AbilityWindow::ApplyAbilityAction(AActor* Target,FGuid ActionHandle,int32 ShareIndex) {
    return ApplyActionToRecipient(FMythicAbilityRecipient(Target), ActionHandle, ShareIndex);
}

FMythicAbilityDamageResult UMythicGA_AbilityWindow::ApplyActionToRecipient(
        const FMythicAbilityRecipient &Recipient, FGuid ActionHandle, int32 ShareIndex) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ApplyAbilityAction);
    FMythicAbilityDamageResult Empty;
    AActor *Target;
    FVector Point;
    const auto ValidTarget = [&]() {
        return ValidateRecipient(Recipient, false, true, Target, Point)
            && GetDefault<UMythicCombatSettings>()->AbilityQueries.InReach(Origin, Point);
    };
    if (!IsWindowAuthority()) return Empty;
    const auto* Found=ActionGroups.Find(ActionHandle);
    const TSharedPtr<FActionGroup> Group=Found ? *Found : nullptr;
    if (!Group || Group->Activation!=ActivationId || Group->Profile.Work!=EMythicAbilityActionWork::Offensive || !Group->Profile.Shares.IsValidIndex(ShareIndex)) return Empty;
    auto &Claims = Group->ClaimedTargets[ShareIndex];
    const int32 Limit = Group->Profile.MaximumTargets;
    if ((Group->Profile.bOneTargetPerShare && !Claims.IsEmpty()) || (Limit > 0 && Claims.Num() >= Limit)
        || Claims.Contains(Recipient) || !ValidTarget()) return Empty;
    auto *SourceASC = SourceSystem();
    if (!SourceASC) return Empty;
    auto *Avatar = WindowAvatar.Get();
    auto *World = GetWorld();
    const auto Attacker = UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar);
    auto *Living = Recipient.IsMass() ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    auto *Mass = Living ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    const FMythicStrikeTarget Row(Recipient.Entity, Recipient.Id);
    if (!Target && (!Mass || !Group->Damage.Effect)) return Empty;
    const bool bObserved = UMythicAbilitySystemComponent::ObservesEvent(*SourceASC, GAS_EVENT_DMG_PRE);
    const auto *CastSource = FMythicGameplayEffectContext::ExtractEffectContext(Group->Context);
    if (!CastSource) return Empty;
    const float Share = Group->Profile.Shares[ShareIndex];
    const bool bShared = !Target && !bObserved && CastSource->ActionSnapshot && CastSource->ActionShare == Share;
    FGameplayEffectContextHandle Occurrence = bShared ? Group->Context : Group->Context.Duplicate();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Occurrence);
    TOptional<FMythicHarmScope> Harm;
    if (!bShared) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_PrepareActionHit);
        Harm.Emplace(*this, Avatar);
        FMythicHarmScope::Bind(*this, Occurrence);
        if (Target) {
            if (!FMythicHarmScope::Admit(*this, Avatar, Target)) return Empty;
            Context->HitRolls = Context->ActionSnapshot ? MythicCombat::ReserveHit(Avatar, Target) : Context->SourceRolls;
        } else {
            if (!FMythicHarmScope::Admit(*this, World, Attacker, Recipient.Id)) return Empty;
            Context->HitRolls = Living->MassCombat().Reserve(Mass->GetMutableEntityManager(), Attacker, Row);
            Context->MassTarget = Recipient.Id;
        }
        if (!Context->HitRolls.IsValid()) return Empty;
        Context->ActionOccurrenceId = FGuid::NewGuid();
        Context->ActionShare = Share;
        Context->ResolvedDamage = {};
        Context->ResolvedHealing = {};
        Context->OwnedShieldAbsorption.Reset();
        Context->SetShieldAbsorbed(0);
        Context->SetDodged(false);
        Context->bDamagePreDispatched = true;
    }
    // A pre-hit trigger may try to spend the same share again.
    Claims.Add(Recipient);
    const FGuid Serial = ActivationId;
    const auto Previous = CurrentReactions;
    CurrentReactions = Context->GetReactions();
    ON_SCOPE_EXIT { if (Serial == ActivationId && !bCleaned) CurrentReactions = Previous; };
    FHitResult Hit(Target, nullptr, Point, FVector::UpVector);
    MythicCombat::SetImpactPath(Hit, Origin);
    const auto StillValid = [&]() {
        return Group->Activation == ActivationId && IsWindowAuthority() && ActionGroups.Contains(ActionHandle) && ValidTarget();
    };
    if (Target || bObserved) Context->AddHitResult(Hit, true);
    if (bObserved) {
        FGameplayEventData Pre;
        Pre.EventTag = GAS_EVENT_DMG_PRE;
        Pre.Instigator = Avatar;
        Pre.Target = Target;
        Pre.ContextHandle = Occurrence;
        Pre.InstigatorTags = Context->ActionFacets;
        Pre.InstigatorTags.AddTag(GAS_ABILITY_TYPE_SKILL);
        Pre.TargetData.Add(new FGameplayAbilityTargetData_SingleTargetHit(Hit));
        MythicCombat::DispatchCombatEvent(*SourceASC, Pre, Target ? nullptr : &Row);
        // A trigger can cancel the cast, move the target or close the line of sight.
        if (!StillValid()) return Empty;
    }
    if (Target) {
        auto *TargetASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Target);
        if (!TargetASC) return Empty;
        auto &Application = Group->ActorApplication;
        if (!Application.IsValid()) {
            Application = SourceASC->MakeOutgoingSpec(Group->Profile.Damage.DamageApplicationEffect, Group->Level, Group->Context);
            if (!Application.IsValid()) return Empty;
            Application.Data->AppendDynamicAssetTags(Group->Damage.DynamicTags);
            // The first actor can arrive after earlier Mass hits have changed the cast's owner.
            Application.Data->CapturedSourceTags = Group->Damage.Tags;
        }
        FGameplayEffectSpec Spec(*Application.Data, Occurrence);
        SourceASC->ApplyGameplayEffectSpecToTarget(Spec, TargetASC);
    } else {
        FMythicAbilityDamageResult Outcome;
        const auto Key = MythicCombat::ApplyMassContact(Living->MassCombat(), Mass->GetMutableEntityManager(), {Row, Hit},
            Attacker, bShared ? MythicCombat::FHitRollKey{} : Context->HitRolls, *SourceASC, Occurrence, Group->Damage, nullptr, &Outcome);
        // Without a pre-hit event we reserve inside combat. A rejected target never spent the share.
        if (bShared && !Key.IsValid()) Claims.Remove(Recipient);
        return Outcome;
    }
    const auto Result = Context->ResolvedDamage;
    const auto &OnHit = Group->Damage.SkillStatus;
    if (!Result.bAccepted || Result.bDodged || Result.bKilled || OnHit.Definition.IsExplicitlyNull() || !StillValid()) return Result;
    auto *TargetASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Target);
    if (!TargetASC) return Result;
    const auto ReadSource = [&](const FGameplayAttribute &Attribute) {
        float Value = 1.f;
        UMythicStatusRegistry::TryReadApplierStat(Avatar, Attribute, Value, Occurrence);
        return Value;
    };
    const auto ReadTarget = [&](const FGameplayAttribute &Attribute) {
        return TargetASC->HasAttributeSetForAttribute(Attribute) ? TargetASC->GetNumericAttribute(Attribute) : 0.f;
    };
    TOptional<float> Gain;
    const auto *Status = OnHit.Resolve(Context->HitRolls, Context->ActionShare, ReadSource, ReadTarget, Gain);
    if (!Status) return Result;
    if (!Gain.IsSet()) {
        UMythicStatusRegistry::ApplyStatusEffect(TargetASC, Status, Avatar, Avatar, OnHit.Duration, Occurrence);
    } else if (Status->Meter != EMythicStatusMeter::Stagger) {
        if (auto *Defense = const_cast<UMythicAttributeSet_Defense *>(TargetASC->GetSet<UMythicAttributeSet_Defense>())) {
            Defense->ReceiveBuildup(Status->Meter, Gain.GetValue(), Occurrence);
        }
    }
    return Result;
}
