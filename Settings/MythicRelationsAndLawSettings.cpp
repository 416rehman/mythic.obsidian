#include "Settings/MythicRelationsAndLawSettings.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#define LOCTEXT_NAMESPACE "MythicRelationsAndLaw"

const FMythicCrimeDefinition *UMythicRelationsAndLawSettings::FindCrimeFor(FGameplayTag Act) const {
    const FMythicCrimeDefinition *Best = nullptr;
    int32 Depth = 0;
    for (const auto &Row : Crimes) {
        for (const auto &Covered : Row.Acts) {
            if (!Act.MatchesTag(Covered)) continue;
            // The closest row wins, so one act of a family can have a price of its own.
            const int32 Levels = Covered.GetGameplayTagParents().Num();
            if (Levels <= Depth) continue;
            Depth = Levels;
            Best = &Row;
        }
    }
    return Best;
}

const FMythicCrimeDefinition *UMythicRelationsAndLawSettings::FindCrime(FGameplayTag Crime) const {
    return Crimes.FindByPredicate([Crime](const auto &Row) { return Row.Crime == Crime; });
}

const FMythicApproach *UMythicRelationsAndLawSettings::FindApproach(FGameplayTag Act) const {
    return Approaches.FindByPredicate([Act](const auto &Row) { return Row.Act == Act; });
}

const FMythicStandingWord &UMythicRelationsAndLawSettings::GetWord(float Standing) const {
    static const FMythicStandingWord None;
    const auto *Best = StandingWords.IsEmpty() ? &None : &StandingWords[0];
    for (const auto &Row : StandingWords) {
        if (Row.From <= Standing) Best = &Row;
    }
    return *Best;
}

const FMythicStandingWord *UMythicRelationsAndLawSettings::FindWord(FGameplayTag Word) const {
    return StandingWords.FindByPredicate([Word](const auto &Row) { return Row.Word == Word; });
}

float UMythicRelationsAndLawSettings::FindRegard(float Standing) const {
    const auto Stance = GetWord(Standing).Stance;
    if (Stance != EMythicStance::Neutral) return Stance == EMythicStance::Hostile ? -1.f : 1.f;
    const auto Full = [this](EMythicStance Side) {
        // The hostile words end where the first calmer one starts. The friendly ones start with their first.
        const auto *Edge = StandingWords.FindByPredicate([Side](const auto &Row) {
            return Side == EMythicStance::Friendly ? Row.Stance == Side : Row.Stance != Side;
        });
        return Edge ? FMath::Abs(Edge->From) : 0.f;
    };
    const float Most = Full(Standing < 0.f ? EMythicStance::Hostile : EMythicStance::Friendly);
    return Most > 0.f ? FMath::Clamp(Standing / Most, -1.f + UE_KINDA_SMALL_NUMBER, 1.f - UE_KINDA_SMALL_NUMBER) : 0.f;
}

FText UMythicRelationsAndLawSettings::NameDeed(const FMythicKnownDeed &Deed) const {
    if (const auto *Crime = FindCrime(Deed.Crime)) return Crime->Name;
    for (auto Act = Deed.Act; Act.IsValid(); Act = Act.RequestDirectParent()) {
        if (const auto *Name = DeedNames.Find(Act)) return *Name;
    }
    return {};
}

const FMythicStandingWord *UMythicRelationsAndLawSettings::FindRecruitWord() const {
    return StandingWords.FindByPredicate([](const auto &Row) { return Row.bMayRecruit; });
}

TArray<FText> UMythicRelationsAndLawSettings::FindMistakes() const {
    TArray<FText> Mistakes;
    const auto Report = [&Mistakes](const FText &Format, int32 Row, FGameplayTag Tag) {
        Mistakes.Add(FText::Format(Format, FText::AsNumber(Row + 1), FText::FromString(Tag.ToString())));
    };
    for (int32 I = 0; I < Crimes.Num(); ++I) {
        const auto &Row = Crimes[I];
        if (!Row.Crime.IsValid()) Report(LOCTEXT("CrimeTag", "Crimes row {0} has no crime tag. Pick or add one under Crime."), I, Row.Crime);
        if (Row.Name.IsEmpty()) Report(LOCTEXT("CrimeName", "Crimes row {0} ({1}) has no name for players to read."), I, Row.Crime);
        if (FindCrime(Row.Crime) != &Row) Report(LOCTEXT("CrimeTwice", "Crimes row {0} repeats {1}. Keep one row for each crime."), I, Row.Crime);
        for (const auto &Act : Row.Acts) {
            const bool bTaken = Crimes.ContainsByPredicate([&](const auto &Other) { return &Other != &Row && Other.Acts.HasTagExact(Act); });
            if (bTaken) Report(LOCTEXT("CrimeAct", "Crimes row {0}: another row already covers {1}. Remove the act from one of them."), I, Act);
        }
    }
    if (Law.ResistCrime.IsValid() && !FindCrime(Law.ResistCrime)) {
        Mistakes.Add(FText::Format(LOCTEXT("ResistCrime", "Law: Resist Crime names {0}, which has no row under Crimes. Add the row or pick another crime."),
            FText::FromString(Law.ResistCrime.ToString())));
    }
    if (StandingWords.IsEmpty()) Mistakes.Add(LOCTEXT("NoWords", "Standing Words is empty. Add at least one word, so that people know how to act."));
    for (int32 I = 0; I < StandingWords.Num(); ++I) {
        const auto &Row = StandingWords[I];
        if (!Row.Word.IsValid()) Report(LOCTEXT("WordTag", "Standing Words row {0} has no word tag. Pick one under Standing."), I, Row.Word);
        if (Row.Name.IsEmpty()) Report(LOCTEXT("WordName", "Standing Words row {0} ({1}) has no name for players to read."), I, Row.Word);
        if (I && Row.From <= StandingWords[I - 1].From) {
            Report(LOCTEXT("WordOrder", "Standing Words row {0} ({1}) starts no higher than the row above it. Raise From, or move the row up."), I, Row.Word);
        }
    }
    for (int32 I = 0; I < Sanctions.Num(); ++I) {
        const auto &Row = Sanctions[I];
        if (Row.Answer == EMythicSanction::Hunt) continue;
        if (Row.Action.IsNull()) Report(LOCTEXT("SanctionAction", "Sanctions row {0} ({1}) has no action, so no officer can carry it out."), I, Row.Act);
        if (!Row.Act.IsValid()) Report(LOCTEXT("SanctionAct", "Sanctions row {0} names no act, so nobody can remember it."), I, Row.Act);
        if (Row.Line.IsEmpty()) Report(LOCTEXT("SanctionLine", "Sanctions row {0} ({1}) has nothing for the officer to say."), I, Row.Act);
    }
    for (int32 I = 0; I < Approaches.Num(); ++I) {
        const auto &Row = Approaches[I];
        if (Row.Action.IsNull()) Report(LOCTEXT("ApproachAction", "Approaches row {0} ({1}) has no action, so nobody can use it."), I, Row.Act);
        if (!Row.Act.IsValid()) Report(LOCTEXT("ApproachAct", "Approaches row {0} names no act, so nobody can remember it."), I, Row.Act);
        else if (FindApproach(Row.Act) != &Row) Report(LOCTEXT("ApproachTwice", "Approaches row {0} repeats {1}. Give each row an act of its own."), I, Row.Act);
        if (Row.Says.IsEmpty()) Report(LOCTEXT("ApproachSays", "Approaches row {0} ({1}) has nothing for an NPC to say."), I, Row.Act);
    }
    const TPair<const TSoftObjectPtr<UMythicContextActionDefinition> *, const TCHAR *> Actions[] = {{&People.Call, TEXT("Call")}, {&People.Tell, TEXT("Tell")},
        {&People.Yield, TEXT("Yield")}, {&People.Spare, TEXT("Spare")}, {&People.Rob, TEXT("Rob")}, {&People.Hush, TEXT("Hush")}};
    for (const auto &[Action, Name] : Actions) {
        if (Action->IsNull()) Mistakes.Add(FText::Format(LOCTEXT("PeopleAction", "People: {0} has no action, so nobody can do it."), FText::FromString(Name)));
    }
    return Mistakes;
}

#if WITH_EDITOR
EDataValidationResult UMythicRelationsAndLawSettings::IsDataValid(FDataValidationContext &Context) const {
    const auto Mistakes = FindMistakes();
    for (const auto &Mistake : Mistakes) Context.AddError(Mistake);
    return CombineDataValidationResults(Super::IsDataValid(Context), Mistakes.IsEmpty() ? EDataValidationResult::Valid : EDataValidationResult::Invalid);
}
#endif

#undef LOCTEXT_NAMESPACE
