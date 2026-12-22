#include "Settings/MythicValuesSettings.h"

#if WITH_EDITOR
#include "GameplayEffect.h"
#include "GAS/MythicEffectProjection.h"
#include "Misc/DataValidation.h"
#endif

void UMythicValuesSettings::GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const {
    if (!DefaultAchievementSet.IsNull()) {
        OutPaths.Add(DefaultAchievementSet.ToSoftObjectPath());
    }
    if (!DefaultUnlockRuleSet.IsNull()) {
        OutPaths.Add(DefaultUnlockRuleSet.ToSoftObjectPath());
    }
}

#if WITH_EDITOR
#define LOCTEXT_NAMESPACE "MythicValuesSettings"

EDataValidationResult UMythicValuesSettings::IsDataValid(FDataValidationContext &Context) const {
    auto Result = CombineDataValidationResults(Super::IsDataValid(Context), EDataValidationResult::Valid);
    const auto Check = [&](const TSoftClassPtr<UGameplayEffect> &Soft, const FText &Field) {
        if (Soft.IsNull()) return;
        const TSubclassOf<UGameplayEffect> Class = Soft.LoadSynchronous();
        const auto *Effect = Class.GetDefaultObject();
        const auto Problem = Effect ? MythicEffectTranslation::UnsupportedNeed(*Effect) : LOCTEXT("Missing", "It no longer exists.");
        if (Problem.IsEmpty()) return;
        Context.AddError(FText::Format(LOCTEXT("NeedProblem", "{0} ({1}): {2}"), Field, FText::FromString(Soft.GetAssetName()), Problem));
        Result = EDataValidationResult::Invalid;
    };
    Check(SurvivalStarvingEffect, LOCTEXT("Starving", "Survival Starving Effect"));
    Check(SurvivalWellFedEffect, LOCTEXT("WellFed", "Survival Well Fed Effect"));
    Check(SurvivalDehydratedEffect, LOCTEXT("Dehydrated", "Survival Dehydrated Effect"));
    Check(SurvivalColdEffect, LOCTEXT("Cold", "Survival Cold Effect"));
    return Result;
}

#undef LOCTEXT_NAMESPACE
#endif
