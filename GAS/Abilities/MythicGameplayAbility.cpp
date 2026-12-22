

#include "MythicGameplayAbility.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "AI/NPCs/MythicNpcCombat.h"
#include "GAS/Combat/MythicStrikeTarget.h"
#include "MythicGA_Rune.h"
#include "MythicGA_Skill.h"
#include "Progression/Skills/MythicSkillComponent.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "AbilitySystemLog.h"
#include "Animation/AnimMontage.h"
#include "Mythic.h"
#include "MythicAbilityCost.h"
#include "MythicDamageContainer.h"
#include "GAS/MythicAbilitySourceInterface.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicAbilityTagRelationshipMapping.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Settings/MythicCombatSettings.h"
#include "GAS/MythicTags_GAS.h"
#include "Physics/PhysicalMaterialWithTags.h"
#include "Player/MythicPlayerController.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/Fragments/ItemFragment.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GameplayEffect.h"
#include "Engine/World.h"
#include "Engine/OverlapResult.h"
#include "MythicChargeState.h"
#include "TimerManager.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "Player/MythicPlayerState.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/GameStateBase.h"
#include "GenericTeamAgentInterface.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "GAS/Combat/MythicCombatDispatchTrace.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicGameplayAbility)

#define ENSURE_ABILITY_IS_INSTANTIATED_OR_RETURN(FunctionName, ReturnValue)																				\
{																																						\
    if (!ensure(IsInstantiated()))																														\
    {																																					\
        ABILITY_LOG(Error, TEXT("%s: " #FunctionName " cannot be called on a non-instanced ability. Check the instancing policy."), *GetPathName());	\
        return ReturnValue;																																\
    }																																					\
}
class UMythicTargetType;

UMythicGameplayAbility::UMythicGameplayAbility(const FObjectInitializer &ObjectInitializer) {
    ReplicationPolicy = EGameplayAbilityReplicationPolicy::ReplicateNo;
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
    NetSecurityPolicy = EGameplayAbilityNetSecurityPolicy::ClientOrServer;

    ActivationPolicy = EMythicAbilityActivationPolicy::OnInputTriggered;
    ActivationGroup = EMythicAbilityActivationGroup::Independent;
}

bool UMythicGameplayAbility::CanRemainGrantedWhilePooled() const {
    // Strike slots block event triggers while parked. Owned-tag triggers and charges carry occupant state.
    if (IsActive() || bIsAbilityEnding || FMythicHarmScope::Find(*this) || AreChargesEnabled()
        || ActivationPolicy == EMythicAbilityActivationPolicy::OnSpawn) return false;
    if (!bHasGrantHooks.IsSet()) {
        const auto *Type = GetClass();
        bHasGrantHooks = AbilityTriggers.ContainsByPredicate([](const FAbilityTriggerData &Trigger) {
            return Trigger.TriggerSource != EGameplayAbilityTriggerSource::GameplayEvent;
        }) || Type->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UMythicGameplayAbility, K2_OnAbilityAdded))
            || Type->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UMythicGameplayAbility, K2_OnAbilityRemoved))
            || Type->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UMythicGameplayAbility, K2_OnAvatarSet));
    }
    return !bHasGrantHooks.GetValue();
}

void UMythicGameplayAbility::TryActivateAbilityOnSpawn(const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilitySpec &Spec) const {
    if (ActorInfo && !Spec.IsActive() && (ActivationPolicy == EMythicAbilityActivationPolicy::OnSpawn)) {
        UAbilitySystemComponent *ASC = ActorInfo->AbilitySystemComponent.Get();
        const AActor *AvatarActor = ActorInfo->AvatarActor.Get();

        if (ASC && AvatarActor && !AvatarActor->GetTearOff() && (AvatarActor->GetLifeSpan() <= 0.0f)) {
            const bool bIsLocalExecution = (NetExecutionPolicy == EGameplayAbilityNetExecutionPolicy::LocalPredicted) || (NetExecutionPolicy ==
                EGameplayAbilityNetExecutionPolicy::LocalOnly);
            const bool bIsServerExecution = (NetExecutionPolicy == EGameplayAbilityNetExecutionPolicy::ServerOnly) || (NetExecutionPolicy ==
                EGameplayAbilityNetExecutionPolicy::ServerInitiated);

            const bool bClientShouldActivate = ActorInfo->IsLocallyControlled() && bIsLocalExecution;
            const bool bServerShouldActivate = ActorInfo->IsNetAuthority() && bIsServerExecution;

            if (bClientShouldActivate || bServerShouldActivate) {
                ASC->TryActivateAbility(Spec.Handle);
            }
        }
    }
}

void UMythicGameplayAbility::OnAvatarSet(const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilitySpec &Spec) {
    Super::OnAvatarSet(ActorInfo, Spec);

    TryActivateAbilityOnSpawn(ActorInfo, Spec);

    K2_OnAvatarSet();
}

FMythicDamageContainerSpec UMythicGameplayAbility::MakeDamageContainerSpec(const FMythicDamageContainer &Container, int32 OverrideGameplayLevel) {
    return PrepareDamage(Container, OverrideGameplayLevel, EDamageDispatch::Stored);
}

FMythicDamageAction UMythicGameplayAbility::DamageAction(UAbilitySystemComponent &System, FGameplayTagContainer &Scratch) const {
    return {*this, System, GetCachedAbilityContextTags(Scratch), GetAssetTags()};
}

FMythicDamageContainerSpec UMythicGameplayAbility::PrepareDamage(
        const FMythicDamageContainer &Container, int32 Level, EDamageDispatch Dispatch) {
    auto *System = GetAbilitySystemComponentFromActorInfo();
    const auto *Info = GetCurrentActorInfo();
    if (!System || !Info || !CurrentSpecHandle.IsValid()) return {};

    auto Handle = MakeEffectContext(CurrentSpecHandle, Info);
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context) return {};
    if (GetCurrentSourceObject() == Info->AvatarActor.Get() && Context->DamageOrigin != GAS_HIT_NATURALATTACK) {
        if (const auto *Weapon = FMythicNpcCombat::AttackWeapon(GetCurrentSourceObject(), GetClass())) {
            Handle.AddSourceObject(Weapon);
        }
    }
    if (!Context->ActionSnapshot && !Cast<UAttackFragment>(Handle.GetSourceObject())) {
        if (const auto *Skill = Cast<UMythicGA_Skill>(this)) Context->ActionFacets.AppendTags(Skill->GetSkillClassification());
    }
    FGameplayTagContainer Scratch;
    const auto Damage = DamageAction(*System, Scratch);
    return Damage.Prepare(Container, Handle, Level == INDEX_NONE ? GetAbilityLevel() : Level, Dispatch);
}

TArray<FActiveGameplayEffectHandle> UMythicGameplayAbility::ApplyDamageContainerSpec(const FMythicDamageContainerSpec &Spec) {
    return ApplyConfirmedDamage(Spec, {});
}

TArray<FActiveGameplayEffectHandle> UMythicGameplayAbility::ApplyConfirmedDamage(
        const FMythicDamageContainerSpec &Spec, TConstArrayView<FMythicMassContact> MassContacts) {
    auto *System = GetAbilitySystemComponentFromActorInfo();
    if (!System || !CurrentActorInfo || !CurrentActorInfo->IsNetAuthority()) return {};
    FGameplayTagContainer Scratch;
    const auto Damage = DamageAction(*System, Scratch);
    return Damage.Apply(Spec, MassContacts, [this](const FGameplayAbilityTargetData &Target) {
        return CanApplyDamageContainerTarget(Target);
    });
}

TArray<FActiveGameplayEffectHandle> UMythicGameplayAbility::ApplyDamageContainer(const FMythicDamageContainer &Container, const TArray<FHitResult> &HitResults,
                                                                                 const TArray<AActor *> &TargetActors,
                                                                                 int32 OverrideGameplayLevel) {
    return ApplyDamageContainerNative(Container, HitResults, TargetActors,
                                      OverrideGameplayLevel, true);
}

TArray<FActiveGameplayEffectHandle> UMythicGameplayAbility::ApplyDamageContainerNative(
    const FMythicDamageContainer &Container,
    const TArray<FHitResult> &HitResults,
    const TArray<AActor *> &TargetActors,
    const int32 OverrideGameplayLevel,
    const bool bApplySourceWear,
    TConstArrayView<FMythicMassContact> MassContacts) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ApplyDamageContainer);
#if WITH_DEV_AUTOMATION_TESTS && UE_MEMORY_TAGS_TRACE_ENABLED && UE_TRACE_ENABLED
    const auto Sample = FMythicCombatDispatchTrace::Begin();
#endif
    TArray<FActiveGameplayEffectHandle> AllEffects;

    if (!CurrentActorInfo || !CurrentActorInfo->IsNetAuthority()) {
        return AllEffects;
    }

    const bool bConnected = !TargetActors.IsEmpty() || !HitResults.IsEmpty() || !MassContacts.IsEmpty();
    if (!bConnected) return AllEffects;
    if (bApplySourceWear) {
        auto *Source = GetCurrentSourceObject();
        const auto *Fragment = Source == CurrentActorInfo->AvatarActor.Get()
            ? FMythicNpcCombat::AttackWeapon(Source, GetClass()) : Cast<UItemFragment>(Source);
        if (!FMythicDamageAction::TryWear(Fragment, GetDefault<UMythicCombatSettings>()->WeaponWearPerHit)) return {};
    }

    TOptional<FMythicHarmScope> LocalHarm;
    if (!FMythicHarmScope::Pending(*this)) {
        LocalHarm.Emplace(*this, GetAvatarActorFromActorInfo());
    }
    const auto Dispatch = HitResults.IsEmpty() && TargetActors.IsEmpty() ? EDamageDispatch::MassOnly : EDamageDispatch::Immediate;
    auto Spec = PrepareDamage(Container, OverrideGameplayLevel, Dispatch);
    AddTargetsToDamageContainerSpec(Spec, HitResults, TargetActors);
    return MassContacts.IsEmpty() ? ApplyDamageContainerSpec(Spec) : ApplyConfirmedDamage(Spec, MassContacts);
}

void UMythicGameplayAbility::AddTargetsToDamageContainerSpec(FMythicDamageContainerSpec &ContainerSpec, const TArray<FHitResult> &HitResults,
                                                             const TArray<AActor *> &TargetActors) {
    ContainerSpec.AddTargets(HitResults, TargetActors, this, GetAvatarActorFromActorInfo());
}

bool UMythicGameplayAbility::CanChangeActivationGroup(EMythicAbilityActivationGroup NewGroup) const {
    if (!IsInstantiated() || !IsActive()) {
        return false;
    }

    if (ActivationGroup == NewGroup) {
        return true;
    }

    auto ASC = GetMythicAbilitySystemComponentFromActorInfo();
    check(ASC);

    if ((ActivationGroup != EMythicAbilityActivationGroup::Exclusive_Blocking) && ASC->IsActivationGroupBlocked(NewGroup)) {
        return false;
    }

    if ((NewGroup == EMythicAbilityActivationGroup::Exclusive_Replaceable) && !CanBeCanceled()) {
        return false;
    }

    return true;
}

bool UMythicGameplayAbility::ChangeActivationGroup(EMythicAbilityActivationGroup NewGroup) {
    ENSURE_ABILITY_IS_INSTANTIATED_OR_RETURN(ChangeActivationGroup, false);

    if (!CanChangeActivationGroup(NewGroup)) {
        return false;
    }

    if (ActivationGroup != NewGroup) {
        auto MythicASC = GetMythicAbilitySystemComponentFromActorInfo();
        check(MythicASC);

        MythicASC->RemoveAbilityFromActivationGroup(ActivationGroup, this);
        MythicASC->AddAbilityToActivationGroup(NewGroup, this);

        ActivationGroup = NewGroup;
    }

    return true;
}

bool UMythicGameplayAbility::CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                                const FGameplayTagContainer *SourceTags, const FGameplayTagContainer *TargetTags,
                                                FGameplayTagContainer *OptionalRelevantTags) const {
    if (!ActorInfo || !ActorInfo->AbilitySystemComponent.IsValid()) {
        return false;
    }

    if (const auto *Husk = Cast<AMythicNpcHusk>(ActorInfo->AvatarActor.Get()); Husk && !Husk->AllowsAbility(Handle)) return false;
    if (!Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags, OptionalRelevantTags)) {
        return false;
    }

    auto MythicASC = CastChecked<UMythicAbilitySystemComponent>(ActorInfo->AbilitySystemComponent.Get());
    if (MythicASC->IsActivationGroupBlocked(ActivationGroup)) {
        return false;
    }

    if (AreChargesEnabled() && CurrentCharges <= 0) {
        if (OptionalRelevantTags) {
            OptionalRelevantTags->AddTag(UAbilitySystemGlobals::Get().ActivateFailCooldownTag);
        }
        return false;
    }

    return true;
}

void UMythicGameplayAbility::SetCanBeCanceled(bool bCanBeCanceled) {
    if (!bCanBeCanceled && (ActivationGroup == EMythicAbilityActivationGroup::Exclusive_Replaceable)) {
        UE_LOG(Myth, Error, TEXT("SetCanBeCanceled: Ability [%s] can not block canceling because its activation group is replaceable."), *GetName());
        return;
    }

    Super::SetCanBeCanceled(bCanBeCanceled);
}

void UMythicGameplayAbility::PreActivate(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                         const FGameplayAbilityActivationInfo ActivationInfo,
                                         FOnGameplayAbilityEnded::FDelegate *OnGameplayAbilityEndedDelegate,
                                         const FGameplayEventData *TriggerEventData) {
    InvalidateCachedContextTags();
    if (IsInstantiated()) StaminaPaid = 0.f;
    Super::PreActivate(Handle, ActorInfo, ActivationInfo, OnGameplayAbilityEndedDelegate, TriggerEventData);
}

void UMythicGameplayAbility::OnGiveAbility(const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilitySpec &Spec) {
    InvalidateCachedContextTags();
    Super::OnGiveAbility(ActorInfo, Spec);

    InitializeCharges();

    K2_OnAbilityAdded();

    TryActivateAbilityOnSpawn(ActorInfo, Spec);
}

void UMythicGameplayAbility::OnRemoveAbility(const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilitySpec &Spec) {
    InvalidateCachedContextTags();
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(ChargeRechargeTimer);
    }
    if (AreChargesEnabled()) {
        SetCategoryBlock(false);
    }

    K2_OnAbilityRemoved();

    Super::OnRemoveAbility(ActorInfo, Spec);
}


void UMythicGameplayAbility::InitializeCharges() {
    CurrentCharges = FMath::Max(1, MaxCharges);
}

void UMythicGameplayAbility::ConsumeChargeOnActivation() {
    if (!AreChargesEnabled()) {
        return;
    }
    if (CurrentCharges > 0) {
        --CurrentCharges;
    }
    if (CurrentCharges <= 0) {
        SetCategoryBlock(true);
    }
    EnsureRechargeTimer();
}

void UMythicGameplayAbility::EnsureRechargeTimer() {
    if (!AreChargesEnabled() || CurrentCharges >= MaxCharges || RechargeSeconds <= 0.0f) {
        return;
    }
    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    if (World->GetTimerManager().IsTimerActive(ChargeRechargeTimer)) {
        return;
    }
    World->GetTimerManager().SetTimer(ChargeRechargeTimer, this, &UMythicGameplayAbility::HandleChargeRecharge, RechargeSeconds, false);
}

void UMythicGameplayAbility::HandleChargeRecharge() {
    const bool bWasEmpty = (CurrentCharges <= 0);
    CurrentCharges = FMythicChargeState::ComputeChargesAfterElapsed(CurrentCharges, MaxCharges, RechargeSeconds, RechargeSeconds);
    ChargeRechargeTimer.Invalidate();

    if (bWasEmpty && CurrentCharges > 0) {
        SetCategoryBlock(false);
    }
    if (CurrentCharges < MaxCharges) {
        EnsureRechargeTimer();
    }
}

void UMythicGameplayAbility::SetCategoryBlock(bool bBlocked) {
    if (!CooldownCategoryTag.IsValid()) {
        return;
    }
    UAbilitySystemComponent *ASC = GetAbilitySystemComponentFromActorInfo();
    if (!ASC || !CurrentActorInfo || !CurrentActorInfo->IsNetAuthority()) {
        return;
    }
    if (bBlocked) {
        ASC->AddLooseGameplayTag(CooldownCategoryTag, 1, EGameplayTagReplicationState::CountToOwner);
    }
    else {
        ASC->RemoveLooseGameplayTag(CooldownCategoryTag, 1, EGameplayTagReplicationState::CountToOwner);
    }
}

bool UMythicGameplayAbility::QuoteCosts(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo &Info,
                                        FMythicAbilityPayment &Price, bool bIncludeHitCosts, FGameplayTagContainer *Failure) const {
    const auto *System = Info.AbilitySystemComponent.Get();
    const auto *Spec = System ? System->FindAbilitySpecFromHandle(Handle) : nullptr;
    if (!Spec) return false;
    Price.Life = UMythicLifeComponent::FindHealthComponent(Info.AvatarActor.Get());
    Price.Owner = Info.PlayerController.IsValid() ? static_cast<AActor *>(Info.PlayerController.Get()) : Info.OwnerActor.Get();
    Price.Ability = this;
    Price.Source = Spec->SourceObject.Get();
    Price.Level = Spec->Level;
    return Price.Collect(AdditionalCosts, bIncludeHitCosts, Failure);
}

bool UMythicGameplayAbility::CheckCost(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                       FGameplayTagContainer *OptionalRelevantTags) const {
    if (!ActorInfo || !Super::CheckCost(Handle, ActorInfo, OptionalRelevantTags)) return false;
    if (AdditionalCosts.IsEmpty()) return true;
    FMythicAbilityPayment Price;
    return QuoteCosts(Handle, *ActorInfo, Price, true, OptionalRelevantTags) && Price.CanPay(OptionalRelevantTags);
}

double UMythicGameplayAbility::SecondsUntilCostChanges(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo) const {
    FMythicAbilityPayment Price;
    return ActorInfo && !AdditionalCosts.IsEmpty() && QuoteCosts(Handle, *ActorInfo, Price, true) ? Price.SecondsUntilChange() : 0.;
}

void UMythicGameplayAbility::ApplyCost(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                       const FGameplayAbilityActivationInfo ActivationInfo) const {
    Super::ApplyCost(Handle, ActorInfo, ActivationInfo);
    TryPayCosts(Handle, ActorInfo, ActivationInfo);
}

bool UMythicGameplayAbility::TryPayCosts(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                         FGameplayAbilityActivationInfo ActivationInfo) const {
    if (!ActorInfo || !ActorInfo->IsNetAuthority() || (AreChargesEnabled() && CurrentCharges <= 0)) return false;

    if (!AdditionalCosts.IsEmpty()) {
        bool bHit = false;
        if (AdditionalCosts.ContainsByPredicate([](const auto &Part) { return Part && Part->ShouldOnlyApplyCostOnHit(); })) {
            if (auto *ASC = Cast<UMythicAbilitySystemComponent>(ActorInfo->AbilitySystemComponent.Get())) {
                FGameplayAbilityTargetDataHandle Targets;
                ASC->GetAbilityTargetData(Handle, ActivationInfo, Targets);
                for (int32 Index = 0; Index < Targets.Num(); ++Index) {
                    if (UAbilitySystemBlueprintLibrary::TargetDataHasHitResult(Targets, Index)) {
                        bHit = true;
                        break;
                    }
                }
            }
        }
        FMythicAbilityPayment Price;
        float Paid = 0.f;
        if (!QuoteCosts(Handle, *ActorInfo, Price, bHit) || !Price.Pay(IsInstantiated() ? StaminaPaid : Paid)) return false;
    }
    if (AreChargesEnabled()) const_cast<UMythicGameplayAbility *>(this)->ConsumeChargeOnActivation();
    return true;
}

void UMythicGameplayAbility::ApplyCooldown(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                           const FGameplayAbilityActivationInfo ActivationInfo) const {
    const float Mult = 1.f - UMythicLifeComponent::EffectiveCooldownReduction(ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr);

    if (Mult >= 1.0f) {
        Super::ApplyCooldown(Handle, ActorInfo, ActivationInfo);
        return;
    }

    UGameplayEffect *CooldownGE = GetCooldownGameplayEffect();
    if (!CooldownGE) {
        return;
    }
    if (!HasAuthorityOrPredictionKey(ActorInfo, &ActivationInfo)) {
        return;
    }
    FGameplayEffectSpecHandle SpecHandle = MakeOutgoingGameplayEffectSpec(Handle, ActorInfo, ActivationInfo, CooldownGE->GetClass(), GetAbilityLevel(Handle, ActorInfo));
    if (!SpecHandle.IsValid()) {
        return;
    }
    const float BaseDuration = SpecHandle.Data->GetDuration();
    if (BaseDuration > 0.0f) {
        SpecHandle.Data->SetDuration(BaseDuration * Mult, true);
    }
    ApplyGameplayEffectSpecToOwner(Handle, ActorInfo, ActivationInfo, SpecHandle);
}

FGameplayEffectContextHandle UMythicGameplayAbility::MakeEffectContext(const FGameplayAbilitySpecHandle Handle,
                                                                       const FGameplayAbilityActorInfo *ActorInfo) const {
    FGameplayEffectContextHandle ContextHandle = Super::MakeEffectContext(Handle, ActorInfo);

    FMythicGameplayEffectContext *EffectContext = FMythicGameplayEffectContext::ExtractEffectContext(ContextHandle);
    check(EffectContext);

    check(ActorInfo);

    AActor *EffectCauser = nullptr;
    const IMythicAbilitySourceInterface *AbilitySource = nullptr;
    float SourceLevel = 0.0f;
    GetAbilitySource(Handle, ActorInfo, SourceLevel, AbilitySource, EffectCauser);

    UObject *SourceObject = GetSourceObject(Handle, ActorInfo);

    AActor *Instigator = ActorInfo ? ActorInfo->OwnerActor.Get() : nullptr;

    EffectContext->SetAbilitySource(AbilitySource, SourceLevel);
    EffectContext->AddInstigator(Instigator, EffectCauser);
    EffectContext->AddSourceObject(SourceObject);
    EffectContext->DamageOrigin = MythicEffectOrigin::Classify(this, SourceObject);

    return ContextHandle;
}

void UMythicGameplayAbility::GetAbilitySource(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo, float &OutSourceLevel,
                                              const IMythicAbilitySourceInterface *&OutAbilitySource, AActor *&OutEffectCauser) const {
    OutSourceLevel = 0.0f;
    OutAbilitySource = nullptr;
    OutEffectCauser = nullptr;

    OutEffectCauser = ActorInfo->AvatarActor.Get();

    UObject *SourceObject = GetSourceObject(Handle, ActorInfo);

    OutAbilitySource = Cast<IMythicAbilitySourceInterface>(SourceObject);
}

void UMythicGameplayAbility::ApplyAbilityTagsToGameplayEffectSpec(FGameplayEffectSpec &Spec, FGameplayAbilitySpec *AbilitySpec) const {
    Super::ApplyAbilityTagsToGameplayEffectSpec(Spec, AbilitySpec);

    if (const FHitResult *HitResult = Spec.GetContext().GetHitResult()) {
        if (const auto PhysMatWithTags = Cast<const UPhysicalMaterialWithTags>(HitResult->PhysMaterial.Get())) {
            Spec.CapturedTargetTags.GetSpecTags().AppendTags(PhysMatWithTags->Tags);
        }
    }
}

void UMythicGameplayAbility::ResolveActivationTags(const UMythicAbilityTagRelationshipMapping *Mapping,
                                                    FGameplayTagContainer &Required, FGameplayTagContainer &Blocked) const {
    Required = ActivationRequiredTags;
    Blocked = ActivationBlockedTags;
    if (Mapping) Mapping->GetRequiredAndBlockedActivationTags(GetAssetTags(), &Required, &Blocked);
}

bool UMythicGameplayAbility::DoesAbilitySatisfyTagRequirements(const UAbilitySystemComponent &AbilitySystemComponent, const FGameplayTagContainer *SourceTags,
                                                               const FGameplayTagContainer *TargetTags, FGameplayTagContainer *OptionalRelevantTags) const {
    bool bBlocked = false;
    bool bMissing = false;

    UAbilitySystemGlobals &AbilitySystemGlobals = UAbilitySystemGlobals::Get();
    const FGameplayTag &BlockedTag = AbilitySystemGlobals.ActivateFailTagsBlockedTag;
    const FGameplayTag &MissingTag = AbilitySystemGlobals.ActivateFailTagsMissingTag;

    if (AbilitySystemComponent.AreAbilityTagsBlocked(GetAssetTags())) {
        bBlocked = true;
    }

    const auto *MythicASC = Cast<UMythicAbilitySystemComponent>(&AbilitySystemComponent);
    static FGameplayTagContainer AllRequiredTags;
    static FGameplayTagContainer AllBlockedTags;
    ResolveActivationTags(MythicASC ? MythicASC->AbilityTagRelationshipMapping.Get() : nullptr, AllRequiredTags, AllBlockedTags);

    if (AllBlockedTags.Num() || AllRequiredTags.Num()) {
        static FGameplayTagContainer AbilitySystemComponentTags;

        AbilitySystemComponentTags.Reset();
        AbilitySystemComponent.GetOwnedGameplayTags(AbilitySystemComponentTags);

        if (AbilitySystemComponentTags.HasAny(AllBlockedTags)) {
            if (OptionalRelevantTags && AbilitySystemComponentTags.HasTag(GAS_STATE_DEAD)) {
                OptionalRelevantTags->AddTag(NOTIFY_ABILITY_ACTIVATION_FAILED_ISDEAD);
            }

            bBlocked = true;
        }

        if (!AbilitySystemComponentTags.HasAll(AllRequiredTags)) {
            bMissing = true;
        }
    }

    if (SourceTags != nullptr) {
        if (SourceBlockedTags.Num() || SourceRequiredTags.Num()) {
            if (SourceTags->HasAny(SourceBlockedTags)) {
                bBlocked = true;
            }

            if (!SourceTags->HasAll(SourceRequiredTags)) {
                bMissing = true;
            }
        }
    }

    if (TargetTags != nullptr) {
        if (TargetBlockedTags.Num() || TargetRequiredTags.Num()) {
            if (TargetTags->HasAny(TargetBlockedTags)) {
                bBlocked = true;
            }

            if (!TargetTags->HasAll(TargetRequiredTags)) {
                bMissing = true;
            }
        }
    }

    if (bBlocked) {
        if (OptionalRelevantTags && BlockedTag.IsValid()) {
            OptionalRelevantTags->AddTag(BlockedTag);
        }
        UE_LOG(Myth, Verbose, TEXT("Ability %s blocked by tags."), *GetName());
        return false;
    }
    if (bMissing) {
        if (OptionalRelevantTags && MissingTag.IsValid()) {
            OptionalRelevantTags->AddTag(MissingTag);
        }
        UE_LOG(Myth, Verbose, TEXT("Ability %s missing required tags."), *GetName());
        return false;
    }

    return true;
}


UMythicAbilitySystemComponent *UMythicGameplayAbility::GetMythicAbilitySystemComponentFromActorInfo() const {
    return CurrentActorInfo ? Cast<UMythicAbilitySystemComponent>(CurrentActorInfo->AbilitySystemComponent.Get()) : nullptr;
}

bool UMythicGameplayAbility::AdjustOwnerStamina(float Delta) {
    if (!IsActive() || !CurrentActorInfo || !CurrentActorInfo->IsNetAuthority()) return false;
    auto *Life = UMythicLifeComponent::FindHealthComponent(CurrentActorInfo->AvatarActor.Get());
    return Life && Life->AdjustStamina(Delta);
}

AController *UMythicGameplayAbility::GetControllerFromActorInfo() const {
    return CurrentActorInfo ? Cast<AController>(CurrentActorInfo->PlayerController.Get()) : nullptr;
}

AMythicPlayerController *UMythicGameplayAbility::GetMythicPlayerControllerFromActorInfo() const {
    return CurrentActorInfo ? Cast<AMythicPlayerController>(CurrentActorInfo->PlayerController.Get()) : nullptr;
}

float UMythicGameplayAbility::GetClampedAttackSpeedPlayRate() const {
    const auto *System = GetAbilitySystemComponentFromActorInfo();
    const auto *Offense = System ? System->GetSet<UMythicAttributeSet_Offense>() : nullptr;
    return GetDefault<UMythicCombatSettings>()->AttackPlayRate(Offense ? Offense->GetAttackSpeed() : 0.f);
}

FName UMythicGameplayAbility::SelectAttackMontageSection(
    const UAttackFragment *AttackFragment) const {
    TArray<FName> SectionNames;
    if (!AttackFragment
        || !AttackFragment->GetRuntimeAttackSectionNames(SectionNames)
        || SectionNames.IsEmpty()) {
        return NAME_None;
    }

    const FPredictionKey &PredictionKey =
        GetCurrentActivationInfo().GetActivationPredictionKey();
    int32 SectionIndex = INDEX_NONE;
    if (PredictionKey.IsValidKey()) {
        FRandomStream PredictionStream(static_cast<int32>(GetTypeHash(PredictionKey)));
        SectionIndex = PredictionStream.RandRange(0, SectionNames.Num() - 1);
    }
    else {
        SectionIndex = FMath::RandHelper(SectionNames.Num());
    }
    return SectionNames.IsValidIndex(SectionIndex)
        ? SectionNames[SectionIndex]
        : NAME_None;
}

const FGameplayTagContainer &UMythicGameplayAbility::GetCachedAbilityContextTags(
    FGameplayTagContainer &FallbackScratch) const {
    if (!IsInstantiated()) {
        FallbackScratch = BuildAbilityContextTags();
        return FallbackScratch;
    }
    const FObjectKey CurrentSource(GetCurrentSourceObject());
    if (!bCachedContextTagsValid || CachedContextSpecHandle != CurrentSpecHandle || CachedContextSourceObject != CurrentSource) {
        CachedContextTags = BuildAbilityContextTags();
        CachedContextSpecHandle = CurrentSpecHandle;
        CachedContextSourceObject = CurrentSource;
        bCachedContextTagsValid = true;
    }
    return CachedContextTags;
}

FGameplayTagContainer UMythicGameplayAbility::BuildAbilityContextTags() const {
    FGameplayTagContainer Out = GetAssetTags();
    if (const auto *Skill = Cast<UMythicGA_Skill>(this)) {
        Out.AppendTags(Skill->GetSkillClassification());
        Out.AddTag(GAS_ABILITY_TYPE_SKILL);
    }

    if (UObject *Src = GetCurrentSourceObject()) {
        if (UItemFragment *SrcFragment = Cast<UItemFragment>(Src)) {
            if (UMythicItemInstance *WeaponInst = SrcFragment->GetOwningItemInstance()) {
                WeaponInst->AppendTypeTags(Out, ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
            }
        }
    }

    return Out;
}

float UMythicGameplayAbility::ResolveRolledValue(const FGameplayTag &Parameter, float Fallback) const {
    const auto *Spec = Parameter.IsValid() ? GetCurrentAbilitySpec() : nullptr;
    const auto *Value = Spec ? Spec->SetByCallerTagMagnitudes.Find(Parameter) : nullptr;
    return Value ? *Value : Fallback;
}
