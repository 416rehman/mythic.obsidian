
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MythicEpitaph.generated.h"

USTRUCT(BlueprintType)
struct FMythicEpitaphTemplate {
    GENERATED_BODY()

    /** NPC role matched by this Cemetery epitaph template, where an empty tag acts as a wildcard for any role. Selecting a parent tag scores two specificity points across child roles while clearing it leaves a fallback line. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Epitaph", meta = (Categories = "NPC.Role"))
    FGameplayTag RoleTag;

    /** Faction affiliation matched by this Cemetery epitaph template, where an empty tag acts as a wildcard for any faction. Adding a faction tag awards one extra match point to specialize inscriptions engraved on headstones. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Epitaph")
    FGameplayTag Faction;

    /** Localizable inscription engraved onto Cemetery graves using optional {name}, {role}, {faction}, and {day} tokens supplied by the Clock. A line with {role} or {faction} is passed over for somebody who had none. Editing the wording changes newly spawned headstones and persisted grave text without affecting simulation rules. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Epitaph")
    FText BodyFormat;
};

struct FMythicEpitaph {
    static FString TagLeaf(const FGameplayTag &Tag) {
        if (!Tag.IsValid()) {
            return FString();
        }
        const FString Full = Tag.GetTagName().ToString();
        int32 DotIndex = INDEX_NONE;
        if (Full.FindLastChar(TEXT('.'), DotIndex)) {
            return Full.RightChop(DotIndex + 1);
        }
        return Full;
    }

    static FText Compose(const FMythicEpitaphTemplate &Template, const FString &Name, FGameplayTag Role, const FString &Faction, int32 WorldDay) {
        FString Result = Template.BodyFormat.ToString();
        Result = Result.Replace(TEXT("{name}"), *Name, ESearchCase::IgnoreCase);
        Result = Result.Replace(TEXT("{role}"), *TagLeaf(Role), ESearchCase::IgnoreCase);
        Result = Result.Replace(TEXT("{faction}"), *Faction, ESearchCase::IgnoreCase);
        Result = Result.Replace(TEXT("{day}"), *FString::FromInt(WorldDay), ESearchCase::IgnoreCase);
        return FText::FromString(Result);
    }

    static int32 SelectEpitaphTemplate(FGameplayTag Role, FGameplayTag Faction, TConstArrayView<FMythicEpitaphTemplate> Templates) {
        int32 BestIndex = -1;
        int32 BestScore = -1;
        for (int32 i = 0; i < Templates.Num(); ++i) {
            const FMythicEpitaphTemplate &T = Templates[i];
            const FString &Wording = T.BodyFormat.ToString();
            if ((!Role.IsValid() && Wording.Contains(TEXT("{role}"))) || (!Faction.IsValid() && Wording.Contains(TEXT("{faction}")))) {
                continue;
            }

            if (T.RoleTag.IsValid() && !(Role.IsValid() && Role.MatchesTag(T.RoleTag))) {
                continue;
            }
            if (T.Faction.IsValid() && !(Faction.IsValid() && Faction.MatchesTag(T.Faction))) {
                continue;
            }

            const int32 Score = (T.RoleTag.IsValid() ? 2 : 0) + (T.Faction.IsValid() ? 1 : 0);
            if (Score > BestScore) {
                BestScore = Score;
                BestIndex = i;
            }
        }
        return BestIndex;
    }
};
