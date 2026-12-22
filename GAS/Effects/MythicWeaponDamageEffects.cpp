#include "GAS/Effects/MythicWeaponDamageEffects.h"

#include "AbilitySystemComponent.h"
#include "GameplayEffectComponent.h"
#include "GAS/Combat/MythicCombatDispatchTrace.h"
#include "GAS/Combat/MythicStrikeTarget.h"
#include "GAS/MythicAbilitySourceInterface.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "Itemization/Inventory/Fragments/Actionable/WeaponSecondaryAttackFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicTags_Inventory.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Settings/MythicCombatSettings.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWeaponDamageEffects)

namespace {
template <typename TExecution>
void ConfigureExactInstantExecution(UGameplayEffect &Effect) {
    Effect.DurationPolicy = EGameplayEffectDurationType::Instant;
    Effect.Modifiers.Reset();
    Effect.Executions.Reset();

    FGameplayEffectExecutionDefinition &Execution =
        Effect.Executions.AddDefaulted_GetRef();
    Execution.CalculationClass = TExecution::StaticClass();
}
}

UMythicGE_WeaponDamageCalculation::UMythicGE_WeaponDamageCalculation() {
    ConfigureExactInstantExecution<UMythicDamageCalculation>(*this);
    GameplayCues.Reset();
}

bool UMythicGE_WeaponDamageCalculation::IsIntentOnly() const {
    return DurationPolicy == EGameplayEffectDurationType::Instant && Modifiers.IsEmpty() && GameplayCues.IsEmpty()
        && GEComponents.IsEmpty() && GetGrantedTags().IsEmpty() && GetBlockedAbilityTags().IsEmpty()
        && Executions.Num() == 1 && Executions[0].CalculationClass == UMythicDamageCalculation::StaticClass()
        && Executions[0].ConditionalGameplayEffects.IsEmpty() && Executions[0].CalculationModifiers.IsEmpty()
        && Executions[0].PassedInTags.IsEmpty();
}

UMythicGE_WeaponDamageApplication::UMythicGE_WeaponDamageApplication() {
    ConfigureExactInstantExecution<UMythicDamageApplication>(*this);
    GameplayCues.Reset();
    GameplayCues.Emplace(TAG_GameplayCue_Damage_Hit, 0.0f, 0.0f);
}

TSubclassOf<UGameplayEffect> MythicWeaponDamage::GetCalculationEffectClass() {
    return UMythicGE_WeaponDamageCalculation::StaticClass();
}

TSubclassOf<UGameplayEffect> MythicWeaponDamage::GetApplicationEffectClass() {
    return UMythicGE_WeaponDamageApplication::StaticClass();
}

bool MythicWeaponDamage::CanApplyToMass(const UGameplayEffect *Effect) {
    if (!Effect || Effect->DurationPolicy != EGameplayEffectDurationType::Instant || !Effect->Modifiers.IsEmpty()
        || Effect->Executions.Num() != 1 || Effect->FindComponent<UGameplayEffectComponent>()
        || !Effect->GetGrantedTags().IsEmpty() || !Effect->GetBlockedAbilityTags().IsEmpty()) return false;
    const auto &Execution = Effect->Executions[0];
    if (Execution.CalculationClass != UMythicDamageApplication::StaticClass() || !Execution.ConditionalGameplayEffects.IsEmpty()
        || !Execution.CalculationModifiers.IsEmpty() || !Execution.PassedInTags.IsEmpty()) return false;
    if (Effect->GameplayCues.Num() != 1) return false;
    const auto &Tags = Effect->GameplayCues[0].GameplayCueTags;
    return Tags.Num() == 1 && Tags.HasTagExact(TAG_GameplayCue_Damage_Hit);
}

FMythicDamageContainer MythicWeaponDamage::MakeDamageContainer() {
    FMythicDamageContainer Container;
    Container.DamageCalculationEffect = GetCalculationEffectClass();
    Container.DamageApplicationEffect = GetApplicationEffectClass();
    return Container;
}

bool MythicWeaponDamage::ApplyHits(const UObject &Action, UAbilitySystemComponent &System, const UAttackFragment &Attack,
        const TArray<FHitResult> &Hits, TConstArrayView<FMythicMassContact> MassHits, bool &bWearPaid) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ApplyDamageContainer);
#if WITH_DEV_AUTOMATION_TESTS && UE_MEMORY_TAGS_TRACE_ENABLED && UE_TRACE_ENABLED
    const auto Sample = FMythicCombatDispatchTrace::Begin();
#endif
    auto *Avatar = System.GetAvatarActor();
    if (!IsValid(Avatar) || !Avatar->HasAuthority() || (Hits.IsEmpty() && MassHits.IsEmpty())
        || !MythicWeaponAction::IsEquippedSource(&Attack, System.AbilityActorInfo.Get())) return false;
    const auto *Item = Attack.GetOwningItemInstance();
    if (!Item->HasTypeTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON) || Item->HasTypeTag(ITEMIZATION_TYPE_EQUIPMENT_TOOL)) return false;
    auto Handle = System.MakeEffectContext();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context) return false;
    Context->AddSourceObject(&Attack);
    Context->SetAbilitySource(Cast<IMythicAbilitySourceInterface>(&Attack), 0.f);
    Context->DamageOrigin = MythicEffectOrigin::Classify(nullptr, &Attack);
    if (const auto *Heavy = Cast<UWeaponSecondaryAttackFragment>(&Attack)) {
        Context->SetBonusDamageMultiplier(Heavy->DamageMultiplier);
    }

    // Harvest and every sample of this swing share one wear payment.
    if (!bWearPaid) {
        if (!FMythicDamageAction::TryWear(&Attack, GetDefault<UMythicCombatSettings>()->WeaponWearPerHit)) return false;
        bWearPaid = true;
    }
    TOptional<FMythicHarmScope> LocalHarm;
    if (!FMythicHarmScope::Pending(Action)) LocalHarm.Emplace(Action, Avatar);

    FGameplayTagContainer Tags;
    Item->AppendTypeTags(Tags, ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
    const FMythicDamageAction Damage{Action, System, Tags};
    using EDispatch = FMythicDamageAction::EDispatch;
    auto Spec = Damage.Prepare(MakeDamageContainer(), Handle, Handle.GetAbilityLevel(),
        Hits.IsEmpty() ? EDispatch::MassOnly : EDispatch::Immediate);
    Spec.AddTargets(Hits, {}, &Action, Avatar);
    Damage.Apply(Spec, MassHits);
    return true;
}
