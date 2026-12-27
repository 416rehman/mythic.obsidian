#include "Settings/MythicDirectorSettings.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicDirectorSettings)

#define LOCTEXT_NAMESPACE "MythicDirectorSettings"

TArray<FText> UMythicDirectorSettings::FindMistakes() const {
    TArray<FText> Mistakes;
    const auto &Rules = EmergentQuests.Rules;
    for (int32 Index = 0; Index < Rules.Num(); ++Index) {
        const auto &Rule = Rules[Index];
        const FString Mistake = EmergentQuests.Find(Rule.Kind) == &Rule ? Rule.FindMistake()
            : TEXT("repeats a Kind that an earlier row has. Give each row its own Kind.");
        if (Mistake.IsEmpty()) continue;
        Mistakes.Add(FText::Format(LOCTEXT("Quest", "Emergent Quests row {0} ({1}): {2}"), Index + 1, FText::FromName(Rule.Kind.GetTagName()),
            FText::FromString(Mistake)));
    }
    for (int32 Index = 0; Index < WorldFlags.Num(); ++Index) {
        const auto &Rule = WorldFlags[Index];
        if (Rule.Flag.IsValid() && !Rule.RaisedBy.IsEmpty() && !Rule.RaisedBy.HasAnyExact(Rule.ClearedBy)) continue;
        Mistakes.Add(FText::Format(LOCTEXT("Flag", "World Flags row {0} ({1}): pick a Flag and at least one event in Raised By that is not in Cleared By."),
            Index + 1, FText::FromName(Rule.Flag.GetTagName())));
    }
    return Mistakes;
}

#if WITH_EDITOR
EDataValidationResult UMythicDirectorSettings::IsDataValid(FDataValidationContext &Context) const {
    const auto Mistakes = FindMistakes();
    for (const auto &Mistake : Mistakes) Context.AddError(Mistake);
    return CombineDataValidationResults(Super::IsDataValid(Context), Mistakes.IsEmpty() ? EDataValidationResult::Valid : EDataValidationResult::Invalid);
}
#endif

#undef LOCTEXT_NAMESPACE
