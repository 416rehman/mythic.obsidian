#include "Settings/MythicKnowledgeSettings.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

void UMythicKnowledgeSettings::GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const {
    if (!DefaultCodexLibrary.IsNull()) {
        OutPaths.Add(DefaultCodexLibrary.ToSoftObjectPath());
    }
    if (!Senses.LookAction.IsNull()) {
        OutPaths.Add(Senses.LookAction.ToSoftObjectPath());
    }
}

#if WITH_EDITOR
EDataValidationResult UMythicKnowledgeSettings::IsDataValid(FDataValidationContext &Context) const {
    TArray<FString> Errors;
    BirthTies.Validate(TEXT("Birth Ties in Mythic Knowledge"), Errors);
    if (BeliefMemory.HalfLifeSeconds <= 0.f || BeliefMemory.PersonalHalfLifeSeconds <= 0.f || PlaceMemorySeconds <= 0.f) {
        Errors.Add(TEXT("Belief Memory in Mythic Knowledge needs both half-lives and Place Memory Seconds above zero, or people forget everything at once."));
    }
    if (MinConfidenceToTell < BeliefMemory.BeliefPruneThreshold) {
        Errors.Add(TEXT("Min Confidence To Tell in Mythic Knowledge is below Belief Prune Threshold, so people would pass on what they no longer remember."));
    }
    Senses.FindProblems(Errors);
    for (const auto &Error : Errors) Context.AddError(FText::FromString(Error));
    return Errors.IsEmpty() ? CombineDataValidationResults(Super::IsDataValid(Context), EDataValidationResult::Valid) : EDataValidationResult::Invalid;
}
#endif
