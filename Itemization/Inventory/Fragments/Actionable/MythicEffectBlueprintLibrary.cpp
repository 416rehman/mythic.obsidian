#include "MythicEffectBlueprintLibrary.h"

FText UMythicEffectBlueprintLibrary::GetEffectRichText(const FMythicEffectDisplayData &Data, const UMythicCombatComponent *) {
    return Data.GetRichText();
}

FText UMythicEffectBlueprintLibrary::GetModifierRichText(const FMythicEffectModifierDisplayData &Data) {
    return Data.GetRichText();
}

FText UMythicEffectBlueprintLibrary::GetDurationRichText(const FMythicEffectDurationDisplayData &Data) {
    return Data.GetFormattedText();
}

FText UMythicEffectBlueprintLibrary::GetStackingRichText(const FMythicEffectStackingDisplayData &Data) {
    return Data.GetRichText();
}
