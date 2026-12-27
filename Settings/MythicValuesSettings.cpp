#include "Settings/MythicValuesSettings.h"

#if WITH_EDITOR
#include "GAS/Effects/MythicEffect.h"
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
    const auto Check = [&](const TSoftClassPtr<UMythicEffect> &Soft, const FText &Field, TFunctionRef<FText(const UMythicEffect &)> Unsupported) {
        if (Soft.IsNull()) return;
        const TSubclassOf<UMythicEffect> Class = Soft.LoadSynchronous();
        const auto *Effect = Class.GetDefaultObject();
        const auto Problem = Effect ? Unsupported(*Effect) : LOCTEXT("Missing", "It no longer exists.");
        if (Problem.IsEmpty()) return;
        Context.AddError(FText::Format(LOCTEXT("EffectProblem", "{0} ({1}): {2}"), Field, FText::FromString(Soft.GetAssetName()), Problem));
        Result = EDataValidationResult::Invalid;
    };
    const auto Need = MythicEffectTranslation::UnsupportedNeed;
    Check(SurvivalStarvingEffect, LOCTEXT("Starving", "Survival Starving Effect"), Need);
    Check(SurvivalWellFedEffect, LOCTEXT("WellFed", "Survival Well Fed Effect"), Need);
    Check(SurvivalDehydratedEffect, LOCTEXT("Dehydrated", "Survival Dehydrated Effect"), Need);
    Check(SurvivalColdEffect, LOCTEXT("Cold", "Survival Cold Effect"), Need);
    Check(CamaraderieEffect, LOCTEXT("Camaraderie", "Camaraderie Effect"),
        [](const UMythicEffect &Effect) { return MythicEffectTranslation::UnsupportedHold(Effect, true); });
    return Result;
}

#undef LOCTEXT_NAMESPACE
#endif
