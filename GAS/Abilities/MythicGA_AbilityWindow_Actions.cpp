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
#include "GAS/Executions/MythicDamageCalculation.h"
#include "Progression/Skills/MythicSkillDefinition.h"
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
    if (bCleaned || !CurrentActorInfo || !CurrentActorInfo->IsNetAuthority() || !WindowAvatar.IsValid()
        || WindowAvatar.Get()!=CurrentActorInfo->AvatarActor.Get() || !CheckTargetIncarnation(WindowAvatar.Get())) return false;
    auto* ASC=CurrentActorInfo->AbilitySystemComponent.Get();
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
    return true;
}

FGuid UMythicGA_AbilityWindow::BeginAbilityAction(FName ActionId) {
    if (!IsWindowAuthority() || !bHasReactionLineage) return {};
    const auto* Profile=ActionProfiles.Find(ActionId);
    const auto* PerActionSource=ActionSources.Find(ActionId);
    if (!Profile || !PerActionSource || Profile->Shares.Num() != 1) return {};
    auto* ASC=CurrentActorInfo->AbilitySystemComponent.Get();
    const FGuid Serial=ActivationId;
    const FGuid GroupId=FGuid::NewGuid();
    auto Group=MakeShared<FActionGroup>();
    Group->Activation=Serial; Group->Profile=*Profile;
    Group->ClaimedTargets.SetNum(Profile->Shares.Num());
    auto Snapshot=MakeShared<FMythicAbilityActionSnapshot>();
    Snapshot->Source=*PerActionSource; Snapshot->ActionId=ActionId; Snapshot->Facets=Profile->Facets;
    Group->Context=MakeEffectContext(CurrentSpecHandle,CurrentActorInfo);
    auto* Context=FMythicGameplayEffectContext::ExtractEffectContext(Group->Context);
    if (!Context) return {};
    Context->ActionSnapshot=Snapshot; Context->ActionId=ActionId; Context->ActionGroupId=GroupId;
    Context->ActionFacets=Snapshot->Facets; Context->DamageOrigin=GAS_HIT_SKILL;
    if (Profile->Work==EMythicAbilityActionWork::Utility) {
        ActionGroups.Add(GroupId,Group); return GroupId;
    }
    // A cast can open a group before any contact. All its targets share the server's group roll.
    Context->SourceRolls = {GroupId};
    const MythicCombat::FHitRolls Rolls(Context->SourceRolls);
    Group->bStatusIntent = MythicCombat::RollSucceeds(Profile->StatusChance, Rolls.Roll(MythicCombat::ERollLane::SkillStatus));
    Snapshot->RolledDamage = Rolls.Damage(Profile->MinimumDamage, Profile->MaximumDamage);
    Snapshot->bScaleWithPrimaryStats = Profile->bScaleWithPrimaryStats;
    if (!FMath::IsFinite(Snapshot->RolledDamage) || Snapshot->RolledDamage<0) return {};
    FGameplayTagContainer WorkTags = Snapshot->Facets;
    WorkTags.AddTag(GAS_ABILITY_TYPE_SKILL);
    Group->Level = GetAbilityLevel();
    const auto MakeWork = [&](TSubclassOf<UGameplayEffect> Effect) {
        auto Spec = ASC->MakeOutgoingSpec(Effect, Group->Level, Group->Context);
        if (Spec.IsValid()) Spec.Data->AppendDynamicAssetTags(WorkTags);
        return Spec;
    };
    const auto Application = Profile->Damage.DamageApplicationEffect;
    if (!Application) return {};
    if (!Group->Damage.Capture(Application.GetDefaultObject(), Group->Context, WorkTags)) {
        Group->ActorApplication = MakeWork(Application);
        if (!Group->ActorApplication.IsValid()) return {};
    }
    const auto CalculationEffect = Profile->Damage.DamageCalculationEffect;
    if (UMythicDamageCalculation::CanResolveSourceDirectly(*ASC, CalculationEffect.GetDefaultObject())) {
        UMythicDamageCalculation::ResolveActionIntents(*Context, nullptr, UMythicStatusRegistry::OnHitFor(ASC));
    } else {
        const auto Calculation = MakeWork(CalculationEffect);
        if (!Calculation.IsValid() || !ASC->ApplyGameplayEffectSpecToSelf(*Calculation.Data).WasSuccessfullyApplied()) {
            return {};
        }
    }
    if (Serial!=ActivationId || !IsWindowAuthority()) return {};
    ActionGroups.Add(GroupId,Group);
    return GroupId;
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
    if (!IsWindowAuthority() || !ValidTarget()) return Empty;
    const auto* Found=ActionGroups.Find(ActionHandle);
    const TSharedPtr<FActionGroup> Group=Found ? *Found : nullptr;
    if (!Group || Group->Activation!=ActivationId || Group->Profile.Work!=EMythicAbilityActionWork::Offensive || !Group->Profile.Shares.IsValidIndex(ShareIndex)) return Empty;
    auto &Claims = Group->ClaimedTargets[ShareIndex];
    const int32 Limit = Group->Profile.MaximumTargets;
    if ((Group->Profile.bOneTargetPerShare && !Claims.IsEmpty()) || (Limit > 0 && Claims.Num() >= Limit)
        || Claims.Contains(Recipient)) return Empty;
    auto *SourceASC = CurrentActorInfo->AbilitySystemComponent.Get();
    if (!SourceASC) return Empty;
    auto *Avatar = WindowAvatar.Get();
    auto *World = GetWorld();
    const auto Attacker = UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar);
    auto *Living = Recipient.IsMass() ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    auto *Mass = Living ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    const FMythicStrikeTarget Row(Recipient.Entity, Recipient.Id);
    FMythicHarmScope Harm(*this, Avatar);
    FGameplayEffectContextHandle Occurrence = Group->Context.Duplicate();
    FMythicHarmScope::Bind(*this, Occurrence);
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Occurrence);
    if (Target) {
        if (!FMythicHarmScope::Admit(*this, Avatar, Target)) return Empty;
        Context->HitRolls = MythicCombat::ReserveHit(Avatar, Target);
    } else {
        if (!Mass || !Group->Damage.Effect
            || !FMythicHarmScope::Admit(*this, World, Attacker, Recipient.Id)) return Empty;
        Context->HitRolls = Living->MassCombat().Reserve(Mass->GetMutableEntityManager(), Attacker, Row);
        Context->MassTarget = Recipient.Id;
    }
    if (!Context->HitRolls.IsValid()) return Empty;
    // A pre-hit trigger may try to spend the same share again.
    Claims.Add(Recipient);
    Context->ActionOccurrenceId=FGuid::NewGuid(); Context->ActionShare=Group->Profile.Shares[ShareIndex];
    Context->ResolvedDamage={}; Context->ResolvedHealing={}; Context->OwnedShieldAbsorption.Reset();
    Context->SetShieldAbsorbed(0); Context->SetDodged(false);
    const FGuid Serial = ActivationId;
    const auto Previous = CurrentReactions;
    CurrentReactions = Context->GetReactions();
    ON_SCOPE_EXIT { if (Serial == ActivationId && !bCleaned) CurrentReactions = Previous; };
    FHitResult Hit(Target, nullptr, Point, FVector::UpVector);
    MythicCombat::SetImpactPath(Hit, Origin);
    Context->AddHitResult(Hit,true);
    FGameplayEventData Pre;
    Pre.EventTag=GAS_EVENT_DMG_PRE; Pre.Instigator=WindowAvatar.Get(); Pre.Target=Target; Pre.ContextHandle=Occurrence;
    Pre.InstigatorTags=Context->ActionFacets; Pre.InstigatorTags.AddTag(GAS_ABILITY_TYPE_SKILL);
    auto* TargetData=new FGameplayAbilityTargetData_SingleTargetHit(Hit); Pre.TargetData.Add(TargetData);
    Context->bDamagePreDispatched = true;
    DispatchCombatEvent(*SourceASC, Pre, Target ? nullptr : &Row);
    const auto StillValid = [&]() {
        return Group->Activation == ActivationId && IsWindowAuthority() && ActionGroups.Contains(ActionHandle) && ValidTarget();
    };
    if (!StillValid()) return Empty;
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
    } else if (Mass) {
        ApplyMassContact(Living->MassCombat(), Mass->GetMutableEntityManager(), {Row, Hit}, Attacker,
            Context->HitRolls, *SourceASC, Occurrence, Group->Damage);
    }
    const FMythicAbilityDamageResult Result=Context->ResolvedDamage;
    if (!Result.bAccepted || Result.bDodged || !Group->bStatusIntent || Group->Profile.StatusApplication==EMythicAbilityStatusApplication::None
        || !StillValid()) return Result;
    const auto &Profile = Group->Profile;
    TOptional<float> Gain;
    if (Profile.StatusApplication == EMythicAbilityStatusApplication::Buildup) {
        float Multiplier = 1.f;
        UMythicStatusRegistry::TryReadApplierStat(Avatar, UMythicAttributeSet_Offense::GetStatusBuildupMultiplierAttribute(),
            Multiplier, Occurrence);
        Gain = UMythicDamageApplication::ComputeBuildupPerProc(Profile.BuildupAmount, Multiplier) * Context->ActionShare;
    }
    if (!Target) {
        if (Mass) ApplyMassStatus(Living->MassCombat(), Mass->GetMutableEntityManager(), Row, Attacker, Context->HitRolls,
            *SourceASC, *Context, Profile.StatusType, Profile.StatusDuration, Gain);
        return Result;
    }
    auto *TargetASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Target);
    if (!TargetASC) return Result;
    const auto *GI = World->GetGameInstance();
    const auto* Registry=GI ? GI->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    const auto* Status=Registry ? Registry->FindStatus(Group->Profile.StatusType) : nullptr;
    if (!Status) return Result;
    const float Resistance=Status->ResistanceAttribute.IsValid() && TargetASC->HasAttributeSetForAttribute(Status->ResistanceAttribute)
        ? TargetASC->GetNumericAttribute(Status->ResistanceAttribute) : 0;
    const float Survive=1-MythicCombat::ClampProbability(Resistance,GetDefault<UMythicCombatSettings>()->MaxStatusResistance);
    const MythicCombat::FHitRolls Rolls(Context->HitRolls);
    if (!MythicCombat::RollSucceeds(Survive, Rolls.Roll(MythicCombat::ERollLane::ResistSkillStatus))) return Result;
    if (!Gain.IsSet()) {
        UMythicStatusRegistry::ApplyStatusEffect(TargetASC,Status,WindowAvatar.Get(),WindowAvatar.Get(),Group->Profile.StatusDuration,Occurrence);
    } else {
        auto Buildup=SourceASC->MakeOutgoingSpec(Group->Profile.BuildupEffect,GetAbilityLevel(),Occurrence.Duplicate());
        if (Buildup.IsValid()) {
            Buildup.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Gain.GetValue());
            Buildup.Data->AppendDynamicAssetTags(Context->ActionFacets);
            SourceASC->ApplyGameplayEffectSpecToTarget(*Buildup.Data.Get(),TargetASC);
        }
    }
    return Result;
}
