#include "Settings/MythicDecisionSettings.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"

EDataValidationResult UMythicDecisionSettings::IsDataValid(FDataValidationContext &Context) const {
    auto Result = CombineDataValidationResults(Super::IsDataValid(Context), EDataValidationResult::Valid);
    for (int32 Index = 0; Index < PressureChannelCount; ++Index) {
        const auto Feeling = static_cast<EMythicPressureChannel>(Index);
        if (Pressure.HalfLifeSeconds.FindRef(Feeling) > 0.f) continue;
        Context.AddError(FText::Format(NSLOCTEXT("MythicDecision", "NoHalfLife",
            "Pressure in Mythic Decision needs a Half Life Seconds row above zero for {0}, or people never get over it."), UEnum::GetDisplayValueAsText(Feeling)));
        Result = EDataValidationResult::Invalid;
    }
    return Result;
}
#endif
