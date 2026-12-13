#include "MythicDeveloperSettings.h"

#include "GAS/MythicAbilityTagRelationshipMapping.h"
#include "Itemization/Inventory/ItemDefinition.h"

UMythicDeveloperSettings::UMythicDeveloperSettings() {
    // A rank costs roughly twice the practice the one before it did, so the first rank arrives in a fight or two
    // and the last is a campaign's worth of using that skill by choice.
    if (SkillLevelUseThresholds.Num() == 0) {
        SkillLevelUseThresholds = {10, 25, 50, 90, 150, 240, 370};
    }

    // The two families a player takes straight out of the world. Overridable in Project Settings.
    GatheredItemTypes.AddTag(FGameplayTag::RequestGameplayTag(FName("Itemization.Type.Farming"), false));
    GatheredItemTypes.AddTag(FGameplayTag::RequestGameplayTag(FName("Itemization.Type.Mining"), false));

    CurrencyItemDefinition = TSoftObjectPtr<UItemDefinition>(
        FSoftObjectPath(TEXT("/Game/Mythic/Itemization/ItemDefinitions/Currency/Gold.Gold")));
}

UItemDefinition *UMythicDeveloperSettings::GetCurrencyItemDefinition() const {
    return CurrencyItemDefinition.IsNull() ? nullptr : CurrencyItemDefinition.LoadSynchronous();
}

UMythicAbilityTagRelationshipMapping *UMythicDeveloperSettings::GetAbilityTagRelationshipMapping() const {
    return DefaultAbilityTagRelationshipMapping.Get();
}

void UMythicDeveloperSettings::GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const {
    if (!AbilityCameraDefinition.IsNull()) OutPaths.Add(AbilityCameraDefinition.ToSoftObjectPath());
    if (!DefaultAbilityTagRelationshipMapping.IsNull()) {
        OutPaths.Add(DefaultAbilityTagRelationshipMapping.ToSoftObjectPath());
    }
    if (!DefaultItemInputAbility.IsNull()) {
        OutPaths.Add(DefaultItemInputAbility.ToSoftObjectPath());
    }
    if (!DefaultAchievementSet.IsNull()) {
        OutPaths.Add(DefaultAchievementSet.ToSoftObjectPath());
    }
    if (!DefaultUnlockRuleSet.IsNull()) {
        OutPaths.Add(DefaultUnlockRuleSet.ToSoftObjectPath());
    }
    if (!DefaultCodexLibrary.IsNull()) {
        OutPaths.Add(DefaultCodexLibrary.ToSoftObjectPath());
    }
    if (!DefaultRenownTierTable.IsNull()) {
        OutPaths.Add(DefaultRenownTierTable.ToSoftObjectPath());
    }
    if (!DefaultTitleRegistry.IsNull()) {
        OutPaths.Add(DefaultTitleRegistry.ToSoftObjectPath());
    }
    if (!LivingWorldSettings.IsNull()) {
        OutPaths.Add(LivingWorldSettings.ToSoftObjectPath());
    }
    if (!DefaultMountClass.IsNull()) {
        OutPaths.Add(DefaultMountClass.ToSoftObjectPath());
    }
    if (!ActiveItemizationRuleset.IsNull()) {
        OutPaths.Add(ActiveItemizationRuleset.ToSoftObjectPath());
    }
    if (!CurrencyItemDefinition.IsNull()) {
        OutPaths.Add(CurrencyItemDefinition.ToSoftObjectPath());
    }
}
