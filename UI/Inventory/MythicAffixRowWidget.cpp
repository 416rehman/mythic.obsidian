// Copyright Stellar Games. All Rights Reserved.

#include "UI/Inventory/MythicAffixRowWidget.h"
#include "UI/Widgets/MythicGoldAmount.h"

#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/RichTextBlock.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "Components/ProgressBar.h"
#include "Engine/Texture2D.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/Fragments/Passive/MythicGemFragment.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicIllustration.h"
#include "CommonTextBlock.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "UI/Inventory/MythicItemComparisonPresentation.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIKit.h"

#define LOCTEXT_NAMESPACE "MythicItemRow"

// Display metadata on a byte enum is editor-only. Keep every tier readable in cooked builds.
FText UMythicItemIdentity::RarityName(int32 Tier) {
    switch (Tier) {
    case EItemRarity::Common: return LOCTEXT("Common", "Common");
    case EItemRarity::Rare: return LOCTEXT("Rare", "Rare");
    case EItemRarity::Epic: return LOCTEXT("Epic", "Epic");
    case EItemRarity::Legendary: return LOCTEXT("Legendary", "Legendary");
    case EItemRarity::Mythic: return LOCTEXT("Mythic", "Mythic");
    default: return FText();
    }
}

namespace {
FText ItemKind(const UItemDefinition &Definition) {
    const auto *Socketable = UItemDefinition::GetFragment<UMythicGemFragment>(&Definition);
    if (const auto *Kit = UMythicUIKit::Get()) {
        FGameplayTag Kind = Socketable ? Socketable->GetGemType() : Definition.ItemType;
        while (Kind.IsValid()) {
            if (const FText *Name = Kit->ItemKinds.Find(Kind)) return *Name;
            Kind = Kind.RequestDirectParent();
        }
    }
    return Socketable ? LOCTEXT("Gem", "Gem") : FText();
}

FLinearColor PigmentFor(const UItemDefinition &Definition) {
    const auto Color = FMythicSignalPalette::Rank(Definition.Rarity, UItemDefinition::GetRarityColor(Definition.Rarity));
    return (Color / FMath::Max(FMath::Max3(Color.R, Color.G, Color.B), UE_SMALL_NUMBER)).CopyWithNewOpacity(1.f);
}

void OptionalValue(UCommonTextBlock *Widget, const FText &Text) {
    Widget->SetText(Text);
    Widget->SetVisibility(Text.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}
} // namespace

FText UMythicItemIdentity::Category(const UItemDefinition &Definition) {
    const FText Rank = RarityName(Definition.Rarity);
    const FText Kind = ItemKind(Definition);
    return Kind.IsEmpty() ? Rank : FText::Format(LOCTEXT("TierTypeOnly", "{0} {1}"), Rank, Kind.ToLower());
}

FLinearColor UMythicItemIdentity::TitleInk(const UItemDefinition &Definition) {
    const auto &Style = FMythicUIStyle::Get();
    return Definition.Rarity == EItemRarity::Common ? Style.Ink
        : FMath::Lerp(PigmentFor(Definition), Style.Ink, Style.RarityInkMix).CopyWithNewOpacity(1.f);
}

void UMythicItemIdentity::SetJunkMark(bool bMarked) {
    if (JunkMark) UMythicUIManagerSubsystem::Transition(JunkMark,
        bMarked ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

// Auto-wrap learns its width after layout, too late to line up the first shared stat.
void UMythicItemIdentity::FitText(float Width) {
    const auto Inset = [](const UWidget &Child) {
        return CastChecked<UHorizontalBoxSlot>(Child.Slot)->GetPadding().GetTotalSpaceAlong<Orient_Horizontal>();
    };
    const auto Reserved = [&Inset](const UWidget &Child) -> float {
        return Child.IsVisible() ? Child.GetDesiredSize().X + Inset(Child) : 0.f;
    };
    const float SourceWidth = Width - Inset(*LocationLabel) - Reserved(*ItemLevel) - Reserved(*JunkMark);
    LocationLabel->SetWrapTextAt(FMath::Max(1.f, SourceWidth));
    ItemTitle->SetWrapTextAt(Width - Reserved(*Portrait->GetParent()));
    Tier->SetWrapTextAt(Width - Inset(*Tier));
}

void UMythicItemIdentity::Present(const UMythicItemInstance *Item, const FText &Location, bool bAlignPair) {
    const UItemDefinition *Def = Item ? Item->GetItemDefinition() : nullptr;
    SetVisibility(Def ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Portrait->SetItem(Def);
    if (!Def) {
        SetJunkMark(false);
        Painted.Reset();
        return;
    }

    // A matched pair shares a provenance line, even when only the worn item has a label.
    LocationLabel->SetText(Location);
    LocationLabel->SetVisibility(bAlignPair || !Location.IsEmpty()
        ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    ItemTitle->SetText(Def->Name);
    Tier->SetText(Category(*Def));
    ItemLevel->SetText(FText::Format(LOCTEXT("Level", "Level {0}"), FText::AsNumber(Item->GetItemLevel())));

    const auto &Style = FMythicUIStyle::Get();
    const bool bOrdinary = Def->Rarity == EItemRarity::Common;
    const auto Title = TitleInk(*Def);
    ItemTitle->SetColorAndOpacity(FSlateColor(Title));
    Tier->SetColorAndOpacity(FSlateColor(FMath::Lerp(Title, Style.Ink, Style.RarityInkMix).CopyWithNewOpacity(1.f)));

    RarityWash->SetVisibility(bOrdinary ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    if (!bOrdinary) {
        if (auto *Wash = RarityWash->GetDynamicMaterial()) {
            const auto *Settings = UMythicUserSettings::Get();
            Wash->SetVectorParameterValue(TEXT("Pigment"), PigmentFor(*Def));
            Wash->SetScalarParameterValue(TEXT("Richness"), float(Def->Rarity.GetValue()) / float(EItemRarity::Mythic));
            Wash->SetScalarParameterValue(TEXT("Motion"), Settings && Settings->GetReducedInterfaceMotion() ? 0.f : 1.f);
            if (Painted.Get() != Item) {
                Wash->SetScalarParameterValue(TEXT("TouchTime"), float(FPlatformTime::Seconds() - GStartTime));
            }
        }
    }
    Painted = Item;
}

void UMythicItemCondition::Present(const UMythicItemInstance *Item, TOptional<int32> Quote) {
    const auto *Definition = Item ? Item->GetItemDefinition() : nullptr;
    const auto *Condition = Item ? Item->GetFragment<UDurabilityFragment>() : nullptr;
    const bool bHasWear = Condition && Condition->GetMaxDurability() > 0;
    const bool bHasStack = Definition && Definition->StackSizeMax > 1;
    const int32 Amount = Definition ? Quote.Get(Definition->Value) : 0;
    Wear->SetVisibility(bHasWear ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (bHasWear) {
        const auto Current = Condition->GetCurrentDurability();
        const auto Max = Condition->GetMaxDurability();
        Integrity->SetPercent(FMath::Clamp(float(Current) / Max, 0.f, 1.f));
        Remaining->SetText(FText::Format(Current > 0 ? LOCTEXT("Wear", "{0} / {1}") : LOCTEXT("Broken", "Broken · {0} / {1}"),
                                         FText::AsNumber(Current), FText::AsNumber(Max)));
        const auto &Style = FMythicUIStyle::Get();
        Remaining->SetColorAndOpacity(FSlateColor(Current > 0 ? Style.Ink : Style.Negative));
    }
    OptionalValue(Stack, bHasStack ? FText::Format(LOCTEXT("Stack", "Stack {0} / {1}"), FText::AsNumber(Item->GetStacks()),
        FText::AsNumber(Definition->StackSizeMax)) : FText());
    Value->SetPrice(Amount);
    SetVisibility(bHasWear || Amount > 0 || bHasStack ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicItemValue::NativeOnInitialized() {
    Super::NativeOnInitialized();
    RollInk = Roll->GetColorAndOpacity();
    MeasureInk = Measure->GetColorAndOpacity();
}

void UMythicItemValue::Present(const FMythicItemFact &Fact, bool bEquipped, bool bCompare,
                               const FSlateBrush *GemArt, bool bCompact) {
    using ELine = EMythicItemLine;
    const bool bTalent = Fact.Kind == ELine::Talent;
    const auto &Title = bEquipped && (bTalent || !Fact.EquippedLabel.IsEmpty()) ? Fact.EquippedLabel : Fact.Label;
    const auto &Amount = bEquipped ? Fact.Equipped : Fact.Inspected;
    const auto &Range = bEquipped ? Fact.EquippedNote : Fact.InspectedNote;
    const auto &Icon = bEquipped ? Fact.EquippedIcon : Fact.InspectedIcon;
    const bool bMeasure = Fact.Kind == ELine::Measure && !Amount.IsEmpty();
    const bool bEffect = bTalent ? !Title.IsEmpty() : Fact.Kind == ELine::Power && !Amount.IsEmpty();
    const bool bNumber = !Amount.IsEmpty() && !bMeasure && !bEffect && Fact.Kind != ELine::Description;
    const auto Shown = ESlateVisibility::HitTestInvisible;
    const auto Hidden = ESlateVisibility::Collapsed;

    MeasureLine->SetVisibility(bMeasure ? Shown : Hidden);
    // A scale box retains its last measurement when only its contents disappear.
    Property->GetParent()->SetVisibility(bNumber ? Shown : Hidden);
    StoneGlyph->SetVisibility(GemArt ? Shown : Hidden);
    if (GemArt) {
        const auto Size = StoneGlyph->GetBrush().ImageSize;
        auto Painting = *GemArt;
        Painting.ImageSize = Size;
        StoneGlyph->SetBrush(Painting);
        FMythicUIStyle::Describe(*StoneGlyph, bEquipped ? Fact.EquippedGem : Fact.InspectedGem);
    }
    Strike->SetVisibility(bMeasure ? Shown : Hidden);
    OptionalValue(Measure, bMeasure ? Amount : FText());
    OptionalValue(Unit, bMeasure ? Title : FText());
    CompactLabel->SetVisibility(Hidden);
    const bool bLabelFirst = Fact.Kind == ELine::Attribute;
    OptionalValue(FactName, bNumber && bLabelFirst ? Title : FText());
    OptionalValue(Attribute, bNumber && !bLabelFirst ? Title : FText());
    OptionalValue(Roll, bNumber ? Amount : FText());
    OptionalValue(ForEquipment, bEquipped ? FText() : Fact.Destination);
    OptionalValue(RollRange, Range);
    PowerField->SetVisibility(bEffect ? Shown : Hidden);
    if (bEffect) {
        const bool bQuiet = bEquipped ? Fact.bEquippedSuppressed : Fact.bInspectedSuppressed;
        PowerField->SetRenderOpacity(bQuiet ? .62f : 1.f);
        OptionalValue(PowerName, Title);
        if (PowerSource) OptionalValue(PowerSource, bEquipped ? Fact.EquippedGem : Fact.InspectedGem);
        PowerWords->SetText(Amount);
        PowerWords->SetVisibility(Amount.IsEmpty() ? Hidden : Shown);
        MarkSize->SetVisibility(bTalent || !Icon.IsNull() ? Shown : Hidden);
        if (!Icon.IsNull()) PowerMark->SetIcon(Icon);
        else if (bTalent) PowerMark->SetBrush(DefaultPowerMark);
    }
    OptionalValue(Narrative, Fact.Kind == ELine::Description ? Amount : FText());
    const bool bPerfect = bEquipped ? Fact.bEquippedPerfect : Fact.bInspectedPerfect;
    Perfect->SetVisibility(bPerfect && bNumber ? Shown : Hidden);

    const bool bModifier = Fact.Kind == ELine::Modifier || Fact.bSocketBonus;
    const bool bSingle = bModifier && !Fact.IsShared();
    const bool bVerdict = bCompare && (bSingle || !bEquipped)
        && Fact.Verdict != EMythicComparisonVerdict::Neutral;
    const auto Colour = FMythicItemComparisonPresentation::ResolveOutcomeColor(Fact.Verdict);
    // The same entry can next show a different stat or the other side of a comparison.
    Roll->SetColorAndOpacity(bVerdict ? FSlateColor(Colour) : RollInk);
    Measure->SetColorAndOpacity(bVerdict ? FSlateColor(Colour) : MeasureInk);
    Modifier->SetVisibility(bModifier && bNumber && !GemArt && !bVerdict ? Shown : Hidden);
    RollDirection->SetVisibility(bVerdict && bNumber ? Shown : Hidden);
    if (bVerdict && bNumber) {
        // Use the attack inset for the arrow so the numbers stay under DPS.
        if (auto *Cell = Cast<UHorizontalBoxSlot>(RollDirection->Slot)) {
            auto Margins = Cell->GetPadding();
            Margins.Left = Fact.Kind == ELine::Attack ? -(RollDirection->GetBrush().ImageSize.X + Margins.Right) : 0.f;
            Cell->SetPadding(Margins);
        }
    }
    MeasureDirection->SetVisibility(bVerdict && bMeasure ? Shown : Hidden);
    if (bVerdict) {
        UImage *Direction = bMeasure ? MeasureDirection.Get() : RollDirection.Get();
        const bool bBetter = Fact.Verdict == EMythicComparisonVerdict::Better;
        Direction->SetRenderTransformAngle(bBetter ? -90.f : 90.f);
        Direction->SetColorAndOpacity(Colour);
        FMythicUIStyle::Describe(*Direction, bBetter ? LOCTEXT("Better", "Improves when equipped")
            : LOCTEXT("Worse", "Decreases in benefit when equipped"));
    }

    const bool bDelta = !bSingle && !bEquipped && !Fact.Difference.IsEmpty();
    OptionalValue(MeasureChange, bDelta && bMeasure ? Fact.Difference : FText());
    OptionalValue(InlineChange, bDelta && bNumber ? Fact.Difference : FText());
    if (bDelta) {
        auto *Delta = bMeasure ? MeasureChange.Get() : InlineChange.Get();
        Delta->SetColorAndOpacity(FSlateColor(Colour));
    }

    // Either the name or the change takes the remaining space, even when this row came from the pool.
    CastChecked<UHorizontalBoxSlot>(InlineChange->Slot)->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
    if (bCompact && Fact.Kind == ELine::Modifier && bNumber) SeparateLabel();
}

bool UMythicItemValue::NeedsOwnLine(float AvailableWidth) const {
    // A tool has its own value column. Moving its number to the left would break that column.
    return Attribute->IsVisible() && Property->GetParent()->GetDesiredSize().X > AvailableWidth;
}

void UMythicItemValue::SeparateLabel() {
    if (!Attribute->IsVisible()) return;
    OptionalValue(CompactLabel, Attribute->GetText());
    Attribute->SetVisibility(ESlateVisibility::Collapsed);
    CastChecked<UHorizontalBoxSlot>(InlineChange->Slot)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
}

#undef LOCTEXT_NAMESPACE
