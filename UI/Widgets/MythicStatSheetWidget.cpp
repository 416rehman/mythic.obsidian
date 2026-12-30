// Copyright Stellar Games. All Rights Reserved.

#include "MythicStatSheetWidget.h"
#include "UI/MythicSignalPalette.h"

#include "UI/Widgets/MythicSectionHeader.h"
#include "UI/Widgets/MythicListEntry.h"
#include "GAS/MythicCombatComponent.h"
#include "Components/OverlaySlot.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "UnrealClient.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicMenuFrame.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "UI/Widgets/MythicIllustration.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Components/PanelWidget.h"
#include "Components/ScrollBox.h"
#include "Components/VerticalBoxSlot.h"
#include "CommonTextBlock.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "UI/ViewModels/MythicStatSheetViewModel.h"

namespace {
const FName Sheet_Bar_Percent(TEXT("Percent"));
const FName Sheet_Bar_ChipPercent(TEXT("ChipPercent"));
const FName Sheet_Bar_ChipAlpha(TEXT("ChipAlpha"));
const FName Sheet_Bar_FillStart(TEXT("FillColorStart"));
const FName Sheet_Bar_FillEnd(TEXT("FillColorEnd"));
const FName Sheet_Bar_Background(TEXT("BackgroundColor"));
}

void UMythicStatReading::SetColumns(const FText &Bonus, bool bReserveBonus, bool bCapacity) {
    const auto &Style = FMythicUIStyle::Get();
    Amount->SetMinDesiredWidth(Style.StatValueWidth);
    Change->SetVisibility(bReserveBonus ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (bReserveBonus) {
        Change->SetMinDesiredWidth(bCapacity ? CapacityChangeWidth : Style.StatBonusWidth);
        Change->SetText(Bonus);
    }
}

void UMythicStatReading::SetGauge(float Fraction) {
    if (Fraction < 0.f) {
        Gauge->SetVisibility(ESlateVisibility::Collapsed);
        return;
    }
    Gauge->SetVisibility(ESlateVisibility::HitTestInvisible);
    if (auto *MID = Gauge->GetDynamicMaterial()) {
        const auto &Style = FMythicUIStyle::Get();
        MID->SetScalarParameterValue(Sheet_Bar_Percent, Fraction);
        MID->SetScalarParameterValue(Sheet_Bar_ChipPercent, Fraction);
        MID->SetScalarParameterValue(Sheet_Bar_ChipAlpha, 0.f);
        // The soft paint edge still covers a fragment at zero.
        MID->SetVectorParameterValue(Sheet_Bar_FillStart, Fraction > 0.f ? Style.Accent : Style.Trough);
        MID->SetVectorParameterValue(Sheet_Bar_FillEnd, Fraction > 0.f ? Style.AccentBright : Style.Trough);
        MID->SetVectorParameterValue(Sheet_Bar_Background, Style.Trough);
    }
}

void UMythicStatReading::Present(const FMythicStatLine &Line, bool bReserveBonus) {
    const auto &Style = FMythicUIStyle::Get();
    const auto Trend = Line.BonusTrend();
    const FLinearColor Colour = Trend == EMythicStatTrend::Better ? FMythicSignalPalette::Signal(EMythicSignalRole::Recovery, Style.ComparisonBetter)
        : Trend == EMythicStatTrend::Worse ? FMythicSignalPalette::Signal(EMythicSignalRole::Harm, Style.ComparisonWorse) : Style.Ink;
    const bool bTotalOnly = Line.IsAllBonus();
    Branch->SetVisibility(ESlateVisibility::Collapsed);
    Caption->SetText(Line.Label);
    FMythicUIStyle::Describe(*Caption, Line.Description.IsEmpty() ? Line.Label :
        FText::Format(NSLOCTEXT("Mythic", "StatLabelHelp", "{0}. {1}"), Line.Label, Line.Description));
    Caption->SetFont(Line.bEmphasizeRow ? PrimaryFace : LabelFace);
    Caption->SetColorAndOpacity(FSlateColor(Line.bEmphasizeRow ? Style.Ink : Style.InkSubtle));
    Amount->SetText(Line.Value);
    Amount->SetFont(Line.bEmphasizeRow ? PrimaryFace : AmountFace);
    Amount->SetColorAndOpacity(FSlateColor(bTotalOnly ? Colour : Style.Ink));
    Change->SetColorAndOpacity(FSlateColor(Colour));
    SetColumns(bTotalOnly ? FText::GetEmpty() : Line.BonusText, bReserveBonus, Line.PairedStatTag.IsValid());
    SetGauge(Line.BarPercent);
}

void UMythicStatReading::PresentContribution(const FMythicStatContributionLine &Effect, bool bReserveBonus) {
    const auto &Style = FMythicUIStyle::Get();
    Branch->SetVisibility(ESlateVisibility::HitTestInvisible);
    Caption->SetText(Effect.bDiminished
        ? FText::Format(NSLOCTEXT("MythicStats", "ReducedEffect", "{0} (diminished)"), Effect.Label)
        : Effect.Label);
    FMythicUIStyle::Describe(*Caption, Caption->GetText());
    Caption->SetFont(EffectFace);
    Caption->SetColorAndOpacity(FSlateColor(Style.InkSubtle));
    Amount->SetText(Effect.Value);
    Amount->SetFont(EffectFace);
    Amount->SetColorAndOpacity(FSlateColor(Style.Ink));
    SetColumns(FText::GetEmpty(), bReserveBonus);
    Gauge->SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicStatSheetWidget::NativeConstruct() {
    Super::NativeConstruct();
    FViewport::ViewportResizedEvent.AddUObject(this, &ThisClass::OnViewportResized);
    if (auto *Settings = UMythicUserSettings::Get()) {
        Settings->OnInterfaceChanged.AddUObject(this, &ThisClass::RefreshColumns);
    }
    BindIfVisible();
}

void UMythicStatSheetWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    BindIfVisible();
}

void UMythicStatSheetWidget::NativeOnDeactivated() {
    Unbind();
    Super::NativeOnDeactivated();
}

void UMythicStatSheetWidget::SetVisibility(ESlateVisibility InVisibility) {
    Super::SetVisibility(InVisibility);
    if (InVisibility == ESlateVisibility::Collapsed || InVisibility == ESlateVisibility::Hidden) {
        Unbind();
    }
    else {
        BindIfVisible();
    }
}

void UMythicStatSheetWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    SheetPool.ReleaseAllSlateResources();
}

void UMythicStatSheetWidget::NativeDestruct() {
    FViewport::ViewportResizedEvent.RemoveAll(this);
    if (auto *Settings = UMythicUserSettings::Get()) Settings->OnInterfaceChanged.RemoveAll(this);
    Unbind();
    Super::NativeDestruct();
}

void UMythicStatSheetWidget::BindIfVisible() {
    if (bBound) {
        return;
    }
    const ESlateVisibility Vis = GetVisibility();
    if (Vis == ESlateVisibility::Collapsed || Vis == ESlateVisibility::Hidden) {
        return;
    }

    APlayerController *PC = GetOwningPlayer();
    if (!PC) {
        return;
    }
    UMythicCombatComponent *ASC = nullptr;
    if (APlayerState *PS = PC->PlayerState) {
        ASC = UMythicCombatComponent::Find(PS);
    }
    if (!ASC) {
        if (APawn *Pawn = PC->GetPawn()) {
            ASC = UMythicCombatComponent::Find(Pawn);
        }
    }
    if (!ASC) {
        return;
    }

    if (!ViewModel) {
        ViewModel = NewObject<UMythicStatSheetViewModel>(this);
    }

    const INotifyFieldValueChanged::FFieldValueChangedDelegate Delegate =
        INotifyFieldValueChanged::FFieldValueChangedDelegate::CreateUObject(this, &UMythicStatSheetWidget::HandleFieldChanged);
    using FDesc = UMythicStatSheetViewModel::FFieldNotificationClassDescriptor;
    ViewModel->AddFieldValueChangedDelegate(FDesc::Sections, Delegate);
    ViewModel->AddFieldValueChangedDelegate(FDesc::Summaries, Delegate);

    ViewModel->InitializeForASC(ASC);
    bBound = true;
    Rebuild();
}

void UMythicStatSheetWidget::Unbind() {
    bRebuildScheduled = false;
    if (!bBound) {
        return;
    }
    if (ViewModel) {
        ViewModel->RemoveAllFieldValueChangedDelegates(this);
        ViewModel->Shutdown();
    }
    bBound = false;
}

void UMythicStatSheetWidget::HandleFieldChanged(UObject *Object, UE::FieldNotification::FFieldId FieldId) {
    ScheduleRebuild();
}

void UMythicStatSheetWidget::ScheduleRebuild() {
    if (bRebuildScheduled || !bBound) return;
    bRebuildScheduled = true;
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this] {
        if (!bRebuildScheduled) return;
        bRebuildScheduled = false;
        if (bBound) Rebuild();
    }));
}

UMythicStatReading *UMythicStatSheetWidget::GetOrCreateRow(int32 Index) {
    if (RowPool.IsValidIndex(Index)) return RowPool[Index];
    auto *Reading = SheetPool.GetOrCreateInstance<UMythicStatReading>(ReadingClass);
    if (Reading) RowPool.Add(Reading);
    return Reading;
}

UMythicSectionHeader *UMythicStatSheetWidget::GetOrCreateHeader(int32 Index) {
    if (HeaderPool.IsValidIndex(Index)) {
        return HeaderPool[Index].Get();
    }
    if (!SectionHeaderClass || !GetOwningPlayer()) {
        return nullptr;
    }
    UMythicSectionHeader *Header = SheetPool.GetOrCreateInstance<UMythicSectionHeader>(SectionHeaderClass);
    HeaderPool.Add(Header);
    return Header;
}

void UMythicStatSheetWidget::PresentSummary(UPanelWidget &Host) {
    if (!SummaryCards || SummaryCards->GetParent() == &Host) return;
    if (auto *Cell = Cast<UOverlaySlot>(Host.AddChild(SummaryCards))) {
        Cell->SetHorizontalAlignment(HAlign_Fill);
        Cell->SetVerticalAlignment(VAlign_Center);
    }
}

bool UMythicStatSheetWidget::ScrollBy(float Amount) {
    if (!StatScroll || !FMath::IsFinite(Amount)) return false;
    const float End = StatScroll->GetScrollOffsetOfEnd();
    if (End <= 0.f) return false;
    const float Offset = FMath::Clamp(StatScroll->GetScrollOffset(), 0.f, End);
    StatScroll->SetScrollOffset(FMath::Clamp(Offset + Amount, 0.f, End));
    return true;
}

void UMythicStatSheetWidget::OpenBreakdown() {
    StatScroll->ScrollToStart();
    bReading = true;
    Rebuild();
    SetIsFocusable(true);
    SetUserFocus(GetOwningPlayer());
}

FReply UMythicStatSheetWidget::NativeOnKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) {
    if (Event.GetKey() == EKeys::Home || Event.GetKey() == EKeys::End) {
        if (Event.GetKey() == EKeys::Home) StatScroll->ScrollToStart();
        else StatScroll->ScrollToEnd();
        return FReply::Handled();
    }
    const auto Direction = FSlateApplication::Get().GetNavigationDirectionFromKey(Event);
    if (Direction == EUINavigation::Up || Direction == EUINavigation::Down) {
        const float Step = StatScroll->GetCachedGeometry().GetLocalSize().Y * .35f;
        ScrollBy(Direction == EUINavigation::Down ? Step : -Step);
        return FReply::Handled();
    }
    return Super::NativeOnKeyDown(Geometry, Event);
}

bool UMythicStatSheetWidget::CanSplit() const {
    return UMythicMenuFrame::MeasureWidth(GetOwningLocalPlayer()) * .5 >= SplitWidth;
}

void UMythicStatSheetWidget::OnViewportResized(FViewport *Viewport, uint32) {
    const auto *Player = GetOwningLocalPlayer();
    if (Player && Player->ViewportClient && Player->ViewportClient->Viewport == Viewport) RefreshColumns();
}

void UMythicStatSheetWidget::RefreshColumns() {
    if (bReading && CanSplit() != bSplit) ScheduleRebuild();
}

UWidget *UMythicStatSheetWidget::FirstReadingInView() const {
    const auto Clip = StatScroll->GetCachedGeometry().GetRenderBoundingRect();
    for (auto *Column : {StatList.Get(), OtherStats.Get()}) {
        for (int32 i = 0; i < Column->GetChildrenCount(); ++i) {
            UWidget *Child = Column->GetChildAt(i);
            const auto Bounds = Child->GetCachedGeometry().GetRenderBoundingRect();
            if (Bounds.Bottom > Bounds.Top && Bounds.Top >= Clip.Top && Bounds.Bottom <= Clip.Bottom) return Child;
        }
    }
    return nullptr;
}

void UMythicStatSheetWidget::ReorderIfShapeChanged(const TArray<int32> &NewShape) {
    const bool bTwoColumns = CanSplit() && NewShape.Num() > 1;
    if (Shape == NewShape && bSplit == bTwoColumns) {
        return;
    }
    // Reflow an open sheet at the same reading instead of carrying over a stale pixel offset.
    const float Offset = StatScroll->GetScrollOffset();
    const bool bReflow = Shape == NewShape && Offset > 0.f;
    const bool bAtEnd = bReflow && Offset >= StatScroll->GetScrollOffsetOfEnd() - 1.f;
    UWidget *Anchor = bReflow && !bAtEnd ? FirstReadingInView() : nullptr;
    Shape = NewShape;
    bSplit = bTwoColumns;
    OtherStats->SetVisibility(bSplit ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);

    const float Gap = FMythicUIStyle::Get().StatRowGap;
    StatList->ClearChildren();
    OtherStats->ClearChildren();
    // Split at a group boundary. Include a heading in each group's height estimate.
    int32 Total = 0;
    for (int32 Count : NewShape) Total += Count + 1;
    int32 Left = 0;
    int32 Split = NewShape.Num();
    for (int32 Index = 0; bSplit && Index + 1 < NewShape.Num(); ++Index) {
        const int32 Next = Left + NewShape[Index] + 1;
        if (Index && FMath::Abs(Next * 2 - Total) >= FMath::Abs(Left * 2 - Total)) break;
        Left = Next;
        Split = Index + 1;
    }
    int32 RowIndex = 0;
    for (int32 Section = 0; Section < NewShape.Num(); ++Section) {
        UPanelWidget *Column = Section < Split ? StatList.Get() : OtherStats.Get();
        if (UMythicSectionHeader *Header = GetOrCreateHeader(Section)) {
            if (UVerticalBoxSlot *HeaderSlot = Cast<UVerticalBoxSlot>(Column->AddChild(Header))) {
                const float Leading = Section == 0 || Section == Split ? 0.f : Gap * 4.f;
                HeaderSlot->SetPadding(FMargin(0.f, Leading, 0.f, Gap));
            }
            if (auto *Band = Cast<UMythicScrollRow>(Header->GetRootWidget())) {
                Band->KeepWithNext(RowPool[RowIndex], Gap * 2.f);
            }
        }
        for (int32 i = 0; i < NewShape[Section]; ++i) {
            if (auto *Cell = Cast<UVerticalBoxSlot>(Column->AddChild(RowPool[RowIndex++]))) {
                Cell->SetPadding(FMargin(0.f, Gap, 0.f, 0.f));
            }
        }
    }
    if (bAtEnd) StatScroll->ScrollToEnd();
    else if (Anchor) StatScroll->ScrollWidgetIntoView(Anchor, false, EDescendantScrollDestination::TopOrLeft);
}

void UMythicPrimaryMeasure::Present(const FMythicStatSummaryLine &Line) {
    Caption->SetText(Line.Label);
    Amount->SetText(Line.Value);
    FMythicUIStyle::Describe(*Caption, Line.Description.IsEmpty() ? Line.Label :
        FText::Format(NSLOCTEXT("Mythic", "StatLabelHelp", "{0}. {1}"), Line.Label, Line.Description));
    if (!Line.Icon.IsNull()) Mark->SetIcon(Line.Icon);
    Mark->SetVisibility(Line.Icon.IsNull() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}

void UMythicPrimaryMeasure::SetAutoWrapText(bool bWrap) {
    Caption->SetAutoWrapText(bWrap);
}

void UMythicStatSheetWidget::EnsureSummaryCards(int32 Count) {
    CardPool.Reserve(Count);
    while (CardPool.Num() < Count) {
        auto *Measure = SheetPool.GetOrCreateInstance<UMythicPrimaryMeasure>(MeasureClass);
        if (!Measure) break;
        Measure->SetAutoWrapText(true);
        if (auto *MeasureSlot = Cast<UHorizontalBoxSlot>(SummaryCards->AddChild(Measure))) {
            MeasureSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        }
        CardPool.Add(Measure);
    }
}

void UMythicStatSheetWidget::ApplySummaries() {
    if (!SummaryCards || !MeasureClass || !ViewModel) return;
    const auto &Summaries = ViewModel->GetSummaries();
    EnsureSummaryCards(Summaries.Num());
    const int32 Count = Summaries.Num();
    SummaryCards->SetVisibility(Count ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    for (int32 Index = 0; Index < CardPool.Num(); ++Index) {
        auto *Reading = CardPool[Index].Get();
        if (Index < Count) Reading->Present(Summaries[Index]);
        Reading->SetVisibility(Index < Count ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
}

void UMythicStatSheetWidget::Rebuild() {
    if (!ViewModel || !StatList) {
        return;
    }

    ApplySummaries();
    if (!bReading || !ReadingClass) return;

    TArray<int32> NewShape;
    int32 RowIndex = 0;
    for (const auto &Section : ViewModel->GetSections()) {
        if (Section.Lines.IsEmpty()) continue;
        if (auto *Header = GetOrCreateHeader(NewShape.Num())) {
            Header->SetHeader(Section.Heading, FText(), nullptr);
            Header->SetCollapsible(false);
            Header->SetEmblem(CategoryMarks.Find(Section.CategoryTag));
            Header->SetVisibility(ESlateVisibility::HitTestInvisible);
        }
        const bool bHasBonusColumn = Section.Lines.ContainsByPredicate([](const FMythicStatLine &Line) {
            return Line.bHasBonus && !Line.IsAllBonus();
        });
        const int32 Start = RowIndex;
        for (const auto &Line : Section.Lines) {
            auto *Reading = GetOrCreateRow(RowIndex++);
            if (!Reading) return;
            Reading->Present(Line, bHasBonusColumn);
            if (!ViewModel->SupportsContributionDrilldown(Line)) continue;
            for (const auto &Effect : ViewModel->GetContributionsFor(Line.Attribute)) {
                auto *Detail = GetOrCreateRow(RowIndex++);
                if (!Detail) return;
                Detail->PresentContribution(Effect, bHasBonusColumn);
            }
        }
        NewShape.Add(RowIndex - Start);
    }
    ReorderIfShapeChanged(NewShape);
}
