// Copyright Stellar Games. All Rights Reserved.

#include "UI/Widgets/MythicSignalSample.h"

#include "Blueprint/UserWidgetPool.h"
#include "CommonTextBlock.h"
#include "UI/Widgets/MythicIllustration.h"
#include "Components/UniformGridPanel.h"
#include "Components/UniformGridSlot.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "UI/Inventory/MythicAffixRowWidget.h"
#include "UI/MythicDamageNumberSubsystem.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicListEntry.h"

#define LOCTEXT_NAMESPACE "MythicSignals"

void UMythicSignalSample::Present(FUserWidgetPool &Pool, UUniformGridPanel &Grid, TSubclassOf<UMythicSignalSample> Type,
                                  int32 Choice, bool bIncludeGrades) {
    using ERole = EMythicSignalRole;
    constexpr ERole Roles[] = {ERole::Harm, ERole::Recovery, ERole::Ward, ERole::Ally, ERole::Danger};
    constexpr int32 Columns = UE_ARRAY_COUNT(Roles);
    static_assert(EItemRarity::Mythic + 1 == Columns);
    if (!Type) return;
    const auto *Preview = FMythicSignalPalette::Find(Choice);
    const int32 Count = bIncludeGrades ? Columns * 2 : Columns;
    for (int32 Index = 0; Index < Count; ++Index) {
        auto *Sample = Cast<UMythicSignalSample>(Grid.GetChildAt(Index));
        if (!Sample) {
            Sample = Pool.GetOrCreateInstance<UMythicSignalSample>(Type);
            if (!Sample) return;
            // The default slot hugs its caption. Both rows need the same centre in each column.
            auto *Cell = Grid.AddChildToUniformGrid(Sample, Index / Columns, Index % Columns);
            if (!Cell) return;
            Cell->SetHorizontalAlignment(HAlign_Fill);
        }
        if (Index < Columns) Sample->ShowSignal(Roles[Index], Preview);
        else Sample->ShowRank(Index - Columns, Preview);
    }
    Grid.SetRenderOpacity(.72f);
    UMythicUIManagerSubsystem::Transition(&Grid, ESlateVisibility::HitTestInvisible);
}

void UMythicSignalSample::ShowSignal(EMythicSignalRole Role, const FMythicSignalPalette *Preview) {
    const auto &Style = FMythicUIStyle::Get();
    const auto *Numbers = Style.DamageNumberConfig.LoadSynchronous();
    FText Name;
    FLinearColor Ink;
    switch (Role) {
    case EMythicSignalRole::Harm:
        Name = LOCTEXT("Harm", "Harm");
        Ink = Numbers ? Numbers->DefaultColor : Style.Negative;
        break;
    case EMythicSignalRole::Recovery:
        Name = LOCTEXT("Recovery", "Recovery");
        Ink = Numbers ? Numbers->HealColor : Style.Positive;
        break;
    case EMythicSignalRole::Ward:
        Name = LOCTEXT("Ward", "Ward");
        Ink = Numbers ? Numbers->ShieldAbsorptionColor : Style.Mystery;
        break;
    case EMythicSignalRole::Ally:
        Name = LOCTEXT("Ally", "Ally");
        Ink = Style.Positive;
        break;
    case EMythicSignalRole::Danger:
        Name = LOCTEXT("Danger", "Danger");
        Ink = Style.Negative;
        break;
    default: return;
    }
    Caption->SetVisibility(ESlateVisibility::HitTestInvisible);
    Caption->SetText(Name);
    if (const auto *Art = Symbols.Find(Role)) Mark->SetBrush(*Art);
    Mark->SetColorAndOpacity(Preview ? Preview->Ink(Role, Ink) : Ink);
    Mark->SetVisibility(ESlateVisibility::HitTestInvisible);
    Pocket->SetVisibility(ESlateVisibility::Collapsed);
    TierMarks->SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicSignalSample::ShowRank(int32 Tier, const FMythicSignalPalette *Preview, const UItemDefinition *Pickup) {
    Caption->SetVisibility(Pickup ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    if (Pickup) {
        Mark->SetItem(Pickup);
    } else {
        Caption->SetText(UMythicItemIdentity::RarityName(Tier));
        if (!UMythicIllustration::Paint(Mark, GradeExample.ToSoftObjectPath())) Mark->SetBrush(FSlateBrush());
    }
    Mark->SetColorAndOpacity(FLinearColor::White);
    Mark->SetVisibility(ESlateVisibility::HitTestInvisible);
    Pocket->SetVisibility(ESlateVisibility::HitTestInvisible);
    TierMarks->SetVisibility(ESlateVisibility::HitTestInvisible);
    const FLinearColor Ink = UItemDefinition::GetRarityColor(static_cast<EItemRarity>(Tier));
    UMythicListEntry::PaintPocket(*Pocket, *TierMarks, Preview ? Preview->Grade(Tier, Ink) : Ink, Tier, Tier);
}

void UMythicSignalSample::ShowPickup(const UItemDefinition &Item) {
    ShowRank(Item.Rarity, FMythicSignalPalette::Find(FMythicSignalPalette::Selected()), &Item);
}

#undef LOCTEXT_NAMESPACE
