#include "GAS/Effects/MythicStatusEffectDefinition.h"

#include "GAS/MythicTags_GAS.h"
#if WITH_EDITOR
#include "GameplayEffect.h"
#include "GAS/MythicEffectProjection.h"
#include "Misc/DataValidation.h"

#endif

bool UMythicStatusEffectDefinition::IsHeldByRune() const {
    return StatusType.MatchesTag(GAS_STATUS_RUNE);
}

#if WITH_EDITOR
#define LOCTEXT_NAMESPACE "MythicStatusEffectDefinition"

EDataValidationResult UMythicStatusEffectDefinition::IsDataValid(FDataValidationContext &Context) const {
    const auto Result = Super::IsDataValid(Context);
    const auto *Effect = EffectToApply.GetDefaultObject();
    FText Problem;
    if (!Effect) {
        Problem = LOCTEXT("MissingEffect", "Choose the Gameplay Effect this status applies.");
    } else if (bWorldExposure) {
        Problem = MythicEffectTranslation::UnsupportedExposure(*Effect);
    } else if (Meter != EMythicStatusMeter::None && !Effect->Modifiers.IsEmpty()) {
        Problem = LOCTEXT("StatChange", "Hits build this status up on NPCs, who would ignore its stat changes. Clear its modifiers, or set Meter to None and turn on World Exposure.");
    }
    FGameplayTagQuery Recipients;
    if (Problem.IsEmpty() && !IsHeldByRune()) Problem = MythicEffectTranslation::UnsupportedStatus(*Effect, Recipients);
    if (Problem.IsEmpty()) return CombineDataValidationResults(Result, EDataValidationResult::Valid);
    Context.AddError(FText::Format(LOCTEXT("EffectProblem", "Effect To Apply ({0}): {1}"), FText::FromString(GetNameSafe(Effect)), Problem));
    return EDataValidationResult::Invalid;
}

#undef LOCTEXT_NAMESPACE
#endif
