#include "MythicEffectBlueprintLibrary.h"

FText UMythicEffectBlueprintLibrary::GetEffectRichText(const FMythicEffectDisplayData &Data, UMythicCombatComponent *ASC, bool bShowContext) {
    if (ASC) {
        return Data.GetRichText(ASC, bShowContext);
    }
    return Data.GetRichText();
}

FText UMythicEffectBlueprintLibrary::GetModifierRichText(const FMythicEffectModifierDisplayData &Data, UMythicCombatComponent *ASC, bool bShowContext) {
    if (ASC) {
        return Data.GetRichText(ASC, bShowContext);
    }
    return Data.GetRichText();
}

FText UMythicEffectBlueprintLibrary::GetDurationRichText(const FMythicEffectDurationDisplayData &Data, UMythicCombatComponent *ASC, bool bShowContext) {
    if (ASC) {
        return Data.GetRichText(ASC, bShowContext);
    }
    return Data.GetRichText();
}

FText UMythicEffectBlueprintLibrary::GetStackingRichText(const FMythicEffectStackingDisplayData &Data) {
    return Data.GetRichText();
}
