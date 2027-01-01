// Copyright Stellar Games. All Rights Reserved.

#include "UI/ViewModels/MythicRuneDescriber.h"

#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "Progression/MythicAchievementDefinition.h"
#include "Progression/MythicAchievementSet.h"
#include "Progression/MythicUnlockRule.h"
#include "Progression/MythicUnlockRuleSet.h"
#include "Progression/Runes/MythicRuneComponent.h"
#include "Progression/Runes/MythicRuneDefinition.h"

FString UMythicRuneDescriber::SocketRuleId(int32 SlotIndex) {
    return FString::Printf(TEXT("Unlock.Rule.RuneSlot%d"), SlotIndex + 1);
}

FText UMythicRuneDescriber::DescribeBehaviour(const UMythicRuneDefinition *Rune, const UMythicRuneComponent *Owner) {
    if (!Rune) {
        return FText::GetEmpty();
    }
    if (Rune->Parameters.Num() == 0 || Rune->Description.IsEmpty()) {
        return Rune->Description;
    }

    FAbilityDefinition Definition;
    Definition.RichText = Rune->Description;
    FFormatNamedArguments Previews;
    TArray<FRolledTagSpec> Rolled;
    for (const auto &[Key, Roll] : Rune->Parameters) {
        if (!Key.IsValid()) continue;
        const FString Token = FAbilityDefinition::RollKey(Key);
        if (!Definition.RichText.ToString().Contains(TEXT("<") + Token + TEXT(">"))) continue;

        float Value;
        if (Owner && Owner->GetRolledRuneValue(Rune, Key, Value)) {
            Definition.ParameterRolls.Add(Key, Roll);
            Rolled.Emplace(Key, Value);
            continue;
        }

        // Before the first roll, the endpoints are the only values a player can see.
        const FText High = Roll.FormatForDisplay(Roll.Max, true);
        const FText Bounds = Roll.Min == Roll.Max ? High : FText::Format(
            NSLOCTEXT("MythicItems", "UnrolledBounds", "{0}–{1}"), Roll.FormatForDisplay(Roll.Min, false), High);
        Previews.Add(Token, FText::Format(INVTEXT("<Roll>{0}</>"), Bounds));
    }

    FText Drawn;
    return Definition.GetRichText(Drawn, Rolled, MoveTemp(Previews)) ? Drawn : Rune->Description;
}

FText UMythicRuneDescriber::DescribeSealedSocket(int32 SlotIndex, const UMythicUnlockRuleSet *Rules,
                                                 const UMythicAchievementSet *Achievements, FText &OutDeedName) {
    OutDeedName = FText::GetEmpty();
    const FString RuleId = SocketRuleId(SlotIndex);

    const UMythicUnlockRule *Rule = nullptr;
    if (Rules) {
        for (const UMythicUnlockRule *Candidate : Rules->Rules) {
            if (Candidate && Candidate->RuleId.IsValid() && Candidate->RuleId.ToString() == RuleId) {
                Rule = Candidate;
                break;
            }
        }
    }
    if (!Rule) {
        return {};
    }

    TArray<FGameplayTag> Wanted;
    Rule->Precondition.RequireAll.GetGameplayTagArray(Wanted);
    TArray<FGameplayTag> Any;
    Rule->Precondition.RequireAny.GetGameplayTagArray(Any);
    Wanted.Append(Any);
    if (Wanted.Num() == 0) {
        return {};
    }

    TArray<FText> Names;
    TArray<FText> Lines;
    for (const FGameplayTag &Tag : Wanted) {
        const UMythicAchievementDefinition *Deed = nullptr;
        if (Achievements) {
            for (const UMythicAchievementDefinition *Candidate : Achievements->Achievements) {
                if (Candidate && Candidate->AchievementTag == Tag) {
                    Deed = Candidate;
                    break;
                }
            }
        }
        if (!Deed || Deed->DisplayName.IsEmpty()) continue;
        const FText Name = Deed->DisplayName;
        const FText &Description = Deed->Description;
        Names.Add(Name);
        Lines.Add(Description.IsEmpty()
                      ? FText::Format(NSLOCTEXT("Mythic", "EarnRunePosition", "Earn {0}"), Name)
                      : FText::Format(NSLOCTEXT("Mythic", "UnlockRunePosition", "{0} · {1}"), Name, Description));
    }
    OutDeedName = FText::Join(NSLOCTEXT("Mythic", "RuneDeedSeparator", ", "), Names);
    return FText::Join(INVTEXT("\n"), Lines);
}
