#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/Abilities/MythicAbilityIntentTargetData.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GameplayPrediction.h"
#include "Tests/Combat/MythicAbilityWindowTestProbe.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"

inline UMythicLifeComponent *FillAbilityTestStamina(UMythicAbilitySystemComponent &System, float Maximum) {
    auto *Life = UMythicLifeComponent::FindHealthComponent(System.GetAvatarActor());
    if (!Life) return nullptr;
    System.SetNumericAttributeBase(UMythicAttributeSet_Utility::GetMaxStaminaAttribute(), Maximum);
    return Life->AdjustStamina(Maximum) && Life->GetCurrentStamina() == Maximum ? Life : nullptr;
}

inline UMythicSkillDefinition* MakeAbilityWindowTestDefinition(UObject* Outer,FGameplayTag CooldownTag) {
    auto* Definition=NewObject<UMythicSkillDefinition>(Outer);
    Definition->Name=FText::FromString(TEXT("Automation action probe"));
    Definition->Description=FText::FromString(TEXT("Test fixture for production action admission."));
    Definition->Hint=FText::FromString(TEXT("Automation only"));
    Definition->Icon=FSoftObjectPath(TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    Definition->RuntimeAbility=UMythicAbilityWindowTestProbe::StaticClass();
    Definition->CooldownTag=CooldownTag; Definition->CooldownSeconds=10;
    Definition->bHasMasteryTrack=true; Definition->MasteryUseThresholds={10,25};
    FMythicAbilityActionProfile& Action=Definition->Actions.AddDefaulted_GetRef();
    Action.ActionId=TEXT("Probe"); Action.MinimumDamage=Action.MaximumDamage=10; Action.bScaleWithPrimaryStats=false;
    for (const auto* Tag:{TEXT("Ability.Action.Reach.Ranged"),TEXT("Ability.Action.Element.Physical"),TEXT("Ability.Action.Effect.Damage")})
        Action.Facets.AddTag(FGameplayTag::RequestGameplayTag(Tag));
    Action.Damage.DamageCalculationEffect=LoadClass<UGameplayEffect>(nullptr,TEXT("/Game/Mythic/GAS/Damage/GE_CalculateDamage.GE_CalculateDamage_C"));
    Action.Damage.DamageApplicationEffect=LoadClass<UGameplayEffect>(nullptr,TEXT("/Game/Mythic/GAS/Damage/GE_ApplyDamage.GE_ApplyDamage_C"));
    return Definition;
}

inline FGameplayAbilitySpec* FindAbilityTestSpec(UMythicAbilitySystemComponent* ASC,const UMythicSkillDefinition* Definition) {
    for (auto& Spec:ASC->GetActivatableAbilities()) if (Spec.SourceObject.Get()==Definition) return &Spec;
    return nullptr;
}

inline bool TryActivateTestWindow(UMythicAbilitySystemComponent& ASC, FGameplayAbilitySpecHandle Handle) {
    if (ASC.AbilityActorInfo->IsLocallyControlled()) return ASC.TryActivateAbility(Handle);

    // A dedicated test world has no client to send the aim and movement under the activation key.
    const auto* Pawn = Cast<APawn>(ASC.GetAvatarActor());
    const auto* Spec = ASC.FindAbilitySpecFromHandle(Handle);
    const auto* Window = Spec ? Cast<UMythicGA_AbilityWindow>(Spec->GetPrimaryInstance()) : nullptr;
    if (!Pawn || !Window) return false;
    const auto Key = FPredictionKey::CreateNewServerInitiatedKey(&ASC);
    if (!ASC.InternalTryActivateAbility(Handle, Key) || Window->IsWindowAuthority()) return false;
    auto* Intent = new FMythicAbilityIntentTargetData();
    Intent->AimDirection = Pawn->GetBaseAimRotation().Vector().GetSafeNormal();
    Intent->MovementDirection = Pawn->GetPendingMovementInputVector().GetSafeNormal2D();
    const FGameplayAbilityTargetDataHandle Data(Intent);
    ASC.CallServerSetReplicatedTargetData(Handle, Key, Data, FGameplayTag(), Key);
    return true;
}
#endif
