// Copyright Stellar Games. All Rights Reserved.

#include "MythicHudNotice.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Player/Proficiency/ProficiencyDefinition.h"

FMythicHudNotice FMythicHudNotice::ForPickup(const UItemDefinition &Item, int32 Quantity, bool bGold) {
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Loot;
    Notice.Count = Quantity;
    if (bGold) {
        Notice.Gold = Quantity;
        Notice.StackKey = TEXT("Currency.Gold");
    } else {
        Notice.Pickup = &Item;
        Notice.Text = Item.Name;
        Notice.StackKey = Item.GetFName();
    }
    return Notice;
}

void FMythicHudNotice::SetLevels(UProficiencyDefinition &Trade, int32 Before, int32 After) {
    Kind = EMythicNoticeKind::Progression;
    Proficiency = &Trade;
    PreviousLevel = Before;
    NewLevel = After;
    Text = Trade.Name;

    TArray<FText> Titles;
    for (int32 Index = Trade.FirstMarkAt(Before); Index < Trade.KeyMilestones.Num(); ++Index) {
        const int32 Level = Trade.GetMilestoneLevel(Index);
        if (Level > After) break;
        const auto &Title = Trade.KeyMilestones[Index].Name;
        if (Before < Level && !Title.IsEmpty()) Titles.Add(Title);
    }
    TitleCount = Titles.Num();
    LatestTitle = Titles.IsEmpty() ? FText::GetEmpty() : Titles.Last();
    Detail = FText::Join(NSLOCTEXT("MythicProficiencies", "BetweenTitles", ", "), Titles);
}

FText FMythicHudNotice::BannerDetail(int32 TitleLimit) const {
    if (!Proficiency || TitleCount <= FMath::Max(1, TitleLimit)) return Detail;
    return FText::Format(NSLOCTEXT("MythicProficiencies", "OtherTitles", "{0}  ·  {1} more"),
        LatestTitle, FText::AsNumber(TitleCount - 1));
}

bool FMythicHudNotice::CombineLevels(const FMythicHudNotice &Other) {
    if (!Proficiency || Proficiency != Other.Proficiency) return false;
    SetLevels(*Proficiency, FMath::Min(PreviousLevel, Other.PreviousLevel), FMath::Max(NewLevel, Other.NewLevel));
    return true;
}

bool FMythicHudNotice::RetireReadLevels(FGameplayTag Track, int32 Through) {
    if (!Proficiency || Proficiency->TrackTag != Track) return false;
    if (NewLevel <= Through) return true;
    if (PreviousLevel < Through) SetLevels(*Proficiency, Through, NewLevel);
    return false;
}
