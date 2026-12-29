// Copyright Stellar Games. All Rights Reserved.

#include "MythicProficiencyPageWidget.h"
#include "MythicMenuShell.h"

#include "CommonTextBlock.h"
#include "Algo/BinarySearch.h"
#include "Blueprint/WidgetTree.h"
#include "Components/VerticalBox.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/ListView.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "GAS/MythicStatComponent.h"
#include "GameFramework/PlayerState.h"
#include "ICommonInputModule.h"
#include "Input/CommonUIInputTypes.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Player/MythicPlayerController.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Widgets/MythicBarWidget.h"
#include "UI/Widgets/MythicClothImage.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

#define LOCTEXT_NAMESPACE "MythicProficiencies"

namespace {
FText LevelLabel(int32 Level) {
    return FText::Format(LOCTEXT("Level", "Level {0}"), FText::AsNumber(Level));
}
}

FVector2D FMythicTradeRoad::PointAt(TConstArrayView<FVector2D> Bends, float Distance) {
    if (Bends.Num() < 2) return Bends.IsEmpty() ? FVector2D::ZeroVector : Bends[0];

    // The ink material follows the same Catmull-Rom curve between the artist's bends.
    const int32 Last = Bends.Num() - 1;
    const float Segment = FMath::Clamp(Distance, 0.f, 1.f) * Last;
    const int32 I = FMath::Min(FMath::FloorToInt(Segment), Last - 1);
    const FVector2D Before = Bends[FMath::Max(0, I - 1)];
    const FVector2D After = Bends[FMath::Min(Last, I + 2)];
    return FMath::CubicInterp(Bends[I], (Bends[I + 1] - Before) * .5,
        Bends[I + 1], (After - Bends[I]) * .5, double(Segment - I));
}

void FMythicTradeRoad::Measure(TConstArrayView<FVector2D> Bends, FVector2D Extent) {
    // Equal time on a spline crowds the short bends. Walk in page units, then invert for the brush.
    Lengths.Reset();
    if (Bends.Num() < 2) return;
    double Longest = 0;
    for (int32 I = 1; I < Bends.Num(); ++I) {
        Longest = FMath::Max(Longest, ((Bends[I] - Bends[I - 1]) * Extent).Size());
    }
    const int32 Samples = FMath::CeilToInt(Longest) * (Bends.Num() - 1);
    Lengths.Reserve(Samples + 1);
    Lengths.Add(0.f);
    FVector2D Last = Bends[0];
    for (int32 I = 1; I <= Samples; ++I) {
        const FVector2D Point = PointAt(Bends, float(I) / Samples);
        const float Length = Lengths.Last() + ((Point - Last) * Extent).Size();
        Lengths.Add(Length);
        Last = Point;
    }
}

int32 FMythicTradeRoad::Capacity(float Spacing) const {
    return Lengths.Num() > 1 && Spacing > 0.f ? 1 + FMath::FloorToInt(Lengths.Last() / Spacing) : 0;
}

float FMythicTradeRoad::Spacing(const FProficiencySummary &Progress, float Stud, float Seal) {
    const float Share = float(Progress.MilestoneCount) / FMath::Max(Progress.MaxLevel, 1);
    return FMath::Lerp(Stud, FMath::Max(Stud, Seal), FMath::Clamp(Share, 0.f, 1.f));
}

float FMythicTradeRoad::AtFraction(float Fraction) const {
    if (Lengths.Num() < 2 || Fraction <= 0.f) return 0.f;
    if (Fraction >= 1.f) return 1.f;
    const float Target = Fraction * Lengths.Last();
    const int32 End = Algo::LowerBound(Lengths, Target);
    if (End < 1) return 0.f;
    const float Part = (Target - Lengths[End - 1]) / (Lengths[End] - Lengths[End - 1]);
    return (End - 1 + Part) / (Lengths.Num() - 1);
}

FMythicProficiencyLeaf FMythicProficiencyLeaf::ForLevel(int32 Level, int32 MaxLevel, int32 Capacity) {
    FMythicProficiencyLeaf Result;
    if (MaxLevel < 1 || Capacity < 1) return Result;
    Result.Total = 1 + (MaxLevel - 1) / Capacity;
    const int32 Short = MaxLevel / Result.Total;
    const int32 Extra = MaxLevel % Result.Total;
    const int32 Target = FMath::Clamp(Level, 1, MaxLevel) - 1;
    const int32 Longer = Extra ? Extra * (Short + 1) : 0;
    const int32 Page = Target < Longer ? Target / (Short + 1) : Extra + (Target - Longer) / Short;
    Result.First = 1 + Page * Short + FMath::Min(Page, Extra);
    Result.Count = Short + (Page < Extra);
    Result.Number = Page + 1;
    return Result;
}

float FMythicProficiencyLeaf::Fraction(float Level) const {
    if (Count <= 1) return Level >= First ? 1.f : 0.f;
    return FMath::Clamp((Level - First) / (Count - 1), 0.f, 1.f);
}

void UMythicProficiencyVM::Refresh(const UProficiencyComponent &Owner) {
    Progress = Owner.GetStanding(RosterIndex);
    UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Progress);
}

void UMythicProficiencyEntry::NativeOnListItemObjectSet(UObject *Object) {
    Super::NativeOnListItemObjectSet(Object);
    if (Model.IsValid()) Model->RemoveAllFieldValueChangedDelegates(this);
    auto *Entry = CastChecked<UMythicProficiencyVM>(Object);
    Model = Entry;
    const auto Field = UMythicProficiencyVM::FFieldNotificationClassDescriptor::Progress;
    Entry->AddFieldValueChangedDelegate(Field, INotifyFieldValueChanged::FFieldValueChangedDelegate::CreateUObject(
        this, &ThisClass::UpdateRank));
    GroupName->SetText(Entry->Heading);
    GroupName->SetVisibility(Entry->Heading.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    Tool->SetBrushFromSoftTexture(Entry->Progress.Icon, false);
    TrackName->SetText(Entry->Progress.Name);
    UpdateRank(Entry, Field);
}

void UMythicProficiencyEntry::NativeOnEntryReleased() {
    if (Model.IsValid()) Model->RemoveAllFieldValueChangedDelegates(this);
    Model.Reset();
    Super::NativeOnEntryReleased();
}

void UMythicProficiencyEntry::UpdateRank(UObject *Source, UE::FieldNotification::FFieldId) {
    Rank->SetText(FText::AsNumber(CastChecked<UMythicProficiencyVM>(Source)->Progress.Level));
    Highlight(IsListItemSelected());
}

void UMythicProficiencyEntry::NativeOnItemSelectionChanged(bool bSelected) {
    Super::NativeOnItemSelectionChanged(bSelected);
    Highlight(bSelected);
}

void UMythicProficiencyEntry::Highlight(bool bSelected) {
    TrackName->SetStyle(bSelected ? SelectedFace : NormalFace);
    TrackName->SetColorAndOpacity(bSelected ? SelectedInk : IndexInk);
    Rank->SetColorAndOpacity(bSelected ? SelectedInk : LevelInk);
    Tool->SetColorAndOpacity(bSelected ? SelectedInk : IndexInk);
#if WITH_ACCESSIBILITY
    const auto *List = Cast<UListView>(GetOwningListView());
    const auto Row = GetCachedWidget();
    if (List && Row && Model.IsValid()) {
        const auto &Progress = Model->Progress;
        Row->SetAccessibleBehavior(EAccessibleBehavior::Custom, FText::Format(
            bSelected ? LOCTEXT("SelectedTrade", "Selected. {0}, {1}. {2} of {3}. {4}")
                      : LOCTEXT("Trade", "{0}, {1}. {2} of {3}. {4}"),
            Progress.Name, LevelLabel(Progress.Level), FText::AsNumber(List->GetIndexForItem(Model.Get()) + 1),
            FText::AsNumber(List->GetNumItems()), Progress.Description));
    }
#endif
}

TSoftObjectPtr<UTexture2D> UMythicGrantLine::SymbolFor(const FProficiencyGrantPreview &Grant) const {
    if (!Grant.Icon.IsNull()) return Grant.Icon;
    for (UClass *Kind = Grant.Kind.Get(); Kind && Kind->IsChildOf<URewardBase>(); Kind = Kind->GetSuperClass()) {
        if (const auto *Symbol = Symbols.Find(Kind); Symbol && !Symbol->IsNull()) return *Symbol;
    }
    return {};
}

void UMythicGrantLine::Present(const FProficiencyGrantPreview &Grant) {
    // The previous reward can still be on this recycled line while the new drawing streams.
    Picture->SetBrushFromTexture(nullptr, false);
    Picture->SetBrushFromSoftTexture(SymbolFor(Grant), false);
    Wording->SetText(Grant.Description);
}

void UMythicMilestoneLine::Present(const FProficiencyMilestonePreview &Preview, TSoftObjectPtr<UTexture2D> Tool) {
    bLooking = false;
    const FText Level = FText::AsNumber(Preview.Level);
    Title->SetText(Preview.Name);
    Threshold->SetText(Level);
    Numeral->SetText(Level);
    Numeral->SetVisibility(Preview.bMilestone ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Impression->SetVisibility(ESlateVisibility::Collapsed);
    Impression->SetBrushFromSoftTexture(Preview.Icon.IsNull() ? Tool : Preview.Icon, false);
    LabelSpace->SetVisibility(ESlateVisibility::Collapsed);
    if (auto *Ink = Seal->GetDynamicMaterial()) {
        Ink->SetScalarParameterValue(MilestoneParameter, Preview.bMilestone ? 1.f : 0.f);
    }
    Seal->SetPressed(false);
    Seal->Reveal();
    Reading = FText::Format(LOCTEXT("SpokenStep", "{0}. {1} {2} {3}"), LevelLabel(Preview.Level), Preview.Name,
        Preview.RegularGain, Preview.Benefits);
    UMythicUIManagerSubsystem::CancelTransition(Annotation);
    Annotation->SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicMilestoneLine::NativeConstruct() {
    Super::NativeConstruct();
    Speak();
}

void UMythicMilestoneLine::ShowEarned(bool bReached) {
    if (auto *Ink = Seal->GetDynamicMaterial()) Ink->SetScalarParameterValue(EarnedParameter, bReached ? 1.f : 0.f);
    Impression->SetColorAndOpacity(bReached ? GiltTool : DryTool);
    Numeral->SetColorAndOpacity(bReached ? EarnedInk : FutureInk);
    bEarned = bReached;
    Speak();
}

void UMythicMilestoneLine::Speak() {
#if WITH_ACCESSIBILITY
    if (const auto Button = GetCachedWidget()) {
        Button->SetAccessibleBehavior(EAccessibleBehavior::Custom,
            bEarned ? FText::Format(LOCTEXT("Earned", "Earned. {0}"), Reading) : Reading);
    }
#endif
}

void UMythicMilestoneLine::PlaceLabel(FVector2D Centre, FVector2D Extent, TArray<FBox2D> &Occupied, bool bIsolated) {
    if (Title->GetText().IsEmpty()) return;
    LabelSpace->SetVisibility(ESlateVisibility::Collapsed);
    Numeral->SetVisibility(ESlateVisibility::HitTestInvisible);
    Impression->SetVisibility(ESlateVisibility::Collapsed);
    if (!bIsolated) return;

    const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    const float Width = Measure->Measure(Title->GetText(), Title->GetFont()).X
        + Measure->Measure(Threshold->GetText(), Threshold->GetFont()).X;
    if (Width * MinimumScale > LabelSpace->GetWidthOverride()) return;

    // A crowded seal can keep just its number because the note always has the full name.
    const FVector2D Half(LabelSpace->GetWidthOverride() * .5, LabelSpace->GetHeightOverride() * .5);
    const FVector2D Space = CastChecked<UCanvasPanelSlot>(Slot)->GetSize() * .5 + Half;
    const FBox2D Page(FVector2D::ZeroVector, Extent);
    const double Drop = Space.Y + Half.Y * .5;
    for (const FVector2D Offset : {FVector2D(0, Drop), FVector2D(Half.X * .5, Drop), FVector2D(-Half.X * .5, Drop),
            FVector2D(0, Space.Y), FVector2D(0, -Drop), FVector2D(Space.X, 0), FVector2D(-Space.X, 0)}) {
        const FBox2D Label(Centre + Offset - Half, Centre + Offset + Half);
        if (!Page.IsInsideOrOn(Label.Min) || !Page.IsInsideOrOn(Label.Max)) continue;
        if (Occupied.ContainsByPredicate([&](const FBox2D &Other) {
            return !Other.GetCenter().Equals(Centre, UE_KINDA_SMALL_NUMBER) && Label.Intersect(Other);
        })) continue;
        Occupied.Add(Label.ExpandBy(Half.Y));
        LabelSpace->SetRenderTranslation(Offset);
        LabelSpace->SetVisibility(ESlateVisibility::HitTestInvisible);
        Numeral->SetVisibility(ESlateVisibility::Collapsed);
        Impression->SetVisibility(ESlateVisibility::HitTestInvisible);
        return;
    }
}

void UMythicMilestoneLine::ShowInspection(bool bReading, bool bFocused) {
    UMythicUIManagerSubsystem::Transition(Annotation, bReading ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (bLooking != bReading) {
        bLooking = bReading;
        if (bReading) Annotation->Reveal();
        Seal->SetPressed(bLooking);
    }
    Annotation->SetPressed(bFocused);
}

FReply UMythicMilestoneLine::NativeOnMouseMove(const FGeometry &Geometry, const FPointerEvent &Event) {
    // The virtual cursor may already be over this stop when the player takes the mouse.
    if (!bLooking && !Event.GetCursorDelta().IsNearlyZero()) OnPointerMove.ExecuteIfBound();
    return Super::NativeOnMouseMove(Geometry, Event);
}

void UMythicMilestoneLine::NativeOnPressed() {
    Super::NativeOnPressed();
    Seal->SetPressed(true);
}

void UMythicMilestoneLine::NativeOnReleased() {
    Super::NativeOnReleased();
    Seal->SetPressed(bLooking);
}

void UMythicProficiencyPageWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    SealPool.ReleaseAllSlateResources();
    GrantPool.ReleaseAllSlateResources();
}

void UMythicProficiencyPageWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    Trades->OnItemSelectionChanged().AddUObject(this, &ThisClass::SelectTrade);
    Trades->OnItemClicked().AddWeakLambda(this, [this](UObject *) {
        if (bInspecting) TryHandleNestedBackAction();
    });
    FCustomWidgetNavigationDelegate ToRoad;
    ToRoad.BindDynamic(this, &ThisClass::FollowPath);
    Trades->SetNavigationRuleCustom(EUINavigation::Right, ToRoad);
    const auto BindTurn = [this](UMythicBoundActionButton &Button, const UInputAction *Action, const FText &Name, int32 Direction) {
        if (!Action) return;
        FBindUIActionArgs Args(Action, false, FSimpleDelegate::CreateUObject(this, &ThisClass::TurnLeaf, Direction));
        Args.InputMode = ECommonInputMode::Menu;
        auto Binding = RegisterUIActionBinding(Args);
        Binding.SetDisplayName(Name);
        Button.SetActionBarPromptOnly(false);
        Button.SetRepresentedAction(Binding);
        Button.SetGlyphEnhancedAction(Action);
        Button.SetIsFocusable(false);
    };
    BindTurn(*PreviousLeaf, PreviousPage, LOCTEXT("Previous", "Previous"), -1);
    BindTurn(*NextLeaf, NextPage, LOCTEXT("Next", "Next"), 1);
    LeafControls->SetVisibility(ESlateVisibility::Collapsed);
    if (const auto *Accept = ICommonInputModule::GetSettings().GetEnhancedInputClickAction()) {
        FBindUIActionArgs Args(Accept, false, FSimpleDelegate::CreateUObject(this, &ThisClass::Inspect));
        Args.InputMode = ECommonInputMode::Menu;
        auto InspectAction = RegisterUIActionBinding(Args);
        InspectAction.SetDisplayName(LOCTEXT("Inspect", "Inspect"));
        InspectButton->SetActionBarPromptOnly(false);
        InspectButton->SetRepresentedAction(InspectAction);
        InspectButton->SetIsFocusable(false);
        InspectButton->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UMythicProficiencyPageWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    if (const auto *Player = GetOwningPlayer<AMythicPlayerController>()) {
        Progression = Player->GetProficiencyComponent();
        Stats = UMythicStatComponent::Find(UMythicCombatComponent::Find(Player->PlayerState));
    }
    if (Progression.IsValid()) Progression->OnRosterChanged.AddUObject(this, &ThisClass::ReadRoster);
    if (Stats.IsValid()) Stats->OnStatChanged.AddUObject(this, &ThisClass::HandleStatChanged);
    ReadRoster();
}

void UMythicProficiencyPageWidget::NativeOnDeactivated() {
    RememberReading();
    if (Stats.IsValid()) Stats->OnStatChanged.RemoveAll(this);
    if (Progression.IsValid()) Progression->OnRosterChanged.RemoveAll(this);
    if (PaintingLoad) PaintingLoad->CancelHandle();
    PaintingLoad.Reset();
    UMythicUIManagerSubsystem::CancelTransition(Leaves);
    UMythicMenuShell::ReleaseWhenHidden(*this, FSimpleDelegate::CreateWeakLambda(this, [this] {
        if (auto *Paint = Landscape->GetDynamicMaterial()) {
            Paint->SetTextureParameterValue(PaintingParameter, nullptr);
            Paint->SetTextureParameterValue(PreviousPaintingParameter, nullptr);
        }
    }));
    for (UWidget *Layer : {Lettering.Get(), Headline.Get(), Field.Get(), ArtFit.Get(), Reading.Get()}) {
        UMythicUIManagerSubsystem::CancelTransition(Layer);
    }
    PendingLevel = 0;
    bKeepPlace = false;
    bInspecting = false;
    Stats.Reset();
    Progression.Reset();
    ByExperience.Reset();
    DisplayedTrade = {};
    Super::NativeOnDeactivated();
}

UWidget *UMythicProficiencyPageWidget::NativeGetDesiredFocusTarget() const {
    if (bInspecting && Leaf.Contains(ChosenLevel)) return Stops->GetChildAt(ChosenLevel - Leaf.First);
    if (Trades && Trades->GetNumItems()) return EntryOrList(Trades);
    return Super::NativeGetDesiredFocusTarget();
}

void UMythicProficiencyPageWidget::ReadRoster() {
    ByExperience.Reset();
    TArray<UMythicProficiencyVM *> Unplaced;
    auto *Component = Progression.Get();
    if (Component) {
        Unplaced.Reserve(Component->Proficiencies.Num());
        for (int32 Index = 0; Index < Component->Proficiencies.Num(); ++Index) {
            const auto &Track = Component->Proficiencies[Index];
            if (!Track.Definition) continue;
            auto *Row = NewObject<UMythicProficiencyVM>(this);
            Row->RosterIndex = Index;
            Row->Refresh(*Component);
            Unplaced.Add(Row);
            ByExperience.Add(Track.GetProgressAttribute(), Row);
        }
    }

    TArray<UMythicProficiencyVM *> Rows;
    Rows.Reserve(Unplaced.Num());
    for (const auto &Family : Families) {
        const int32 First = Rows.Num();
        for (const auto Tag : Family.Tracks) {
            const int32 Index = Unplaced.IndexOfByPredicate([Tag](const auto *Row) { return Row->Progress.TrackTag == Tag; });
            if (Index == INDEX_NONE) continue;
            if (Rows.Num() == First) Unplaced[Index]->Heading = Family.Label;
            Rows.Add(Unplaced[Index]);
            Unplaced.RemoveAt(Index, 1, EAllowShrinking::No);
        }
    }
    if (!Unplaced.IsEmpty() && !Rows.IsEmpty()) Unplaced[0]->Heading = LOCTEXT("Other", "Other pursuits");
    Rows.Append(Unplaced);
    const auto *Kept = Rows.FindByPredicate([this](const auto *Row) { return Row->Progress.TrackTag == SelectedTrade; });
    bKeepPlace = Kept && bInspecting && DisplayedTrade == SelectedTrade;
    Trades->SetListItems(Rows);
    Empty->SetVisibility(Rows.IsEmpty() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (Rows.IsEmpty()) {
        DisplayedTrade = {};
        bInspecting = false;
        OfferInspection(false);
        Leaf = {};
        PendingLevel = 0;
        ChosenLevel = 0;
        UMythicUIManagerSubsystem::CancelTransition(Field);
        UMythicUIManagerSubsystem::Transition(LeafControls, ESlateVisibility::Collapsed);
        if (PaintingLoad) PaintingLoad->CancelHandle();
        PaintingLoad.Reset();
        UMythicUIManagerSubsystem::CancelTransition(Lettering);
        UMythicUIManagerSubsystem::CancelTransition(Headline);
        UMythicUIManagerSubsystem::CancelTransition(ArtFit);
        UMythicUIManagerSubsystem::CancelTransition(Reading);
        Lettering->SetVisibility(ESlateVisibility::Collapsed);
        UMythicUIManagerSubsystem::Transition(Leaves, ESlateVisibility::SelfHitTestInvisible);
        return;
    }
    UMythicUIManagerSubsystem::Transition(Leaves, ESlateVisibility::SelfHitTestInvisible);
    auto *Pick = Kept ? *Kept : Rows[0];
    Trades->SetSelectedItem(Pick);
    if (IsActivated()) RequestRefreshFocus();
}

void UMythicProficiencyPageWidget::RememberReading() {
    // A quick turn can skip a trade before its name appears.
    if (DisplayedTrade.IsValid() && Progression.IsValid() && GetRenderOpacity() > 0.f
        && Lettering->IsVisible() && Lettering->GetRenderOpacity() > 0.f
        && Headline->IsVisible() && Headline->GetRenderOpacity() > 0.f) {
        Progression->OnTradeRead.Broadcast(DisplayedTrade, DisplayedLevel);
    }
}

void UMythicProficiencyPageWidget::SelectTrade(UObject *Object) {
    if (!Object || !IsActivated()) return;
    RememberReading();
    SelectedTrade = CastChecked<UMythicProficiencyVM>(Object)->Progress.TrackTag;
    bInspecting = bKeepPlace && SelectedTrade == DisplayedTrade;
    bKeepPlace = false;
    // A generated row can still be clipped below its group heading.
    if (bInspecting) Trades->RequestScrollItemIntoView(Object);
    else Trades->RequestNavigateToItem(Object);
    PendingLevel = 0;
    UMythicUIManagerSubsystem::CancelTransition(Field);
    if (!DisplayedTrade.IsValid()) {
        LeafShade->Reveal();
        Paper->Reveal();
        Landscape->SetVisibility(ESlateVisibility::Collapsed);
        OpenTrade();
        return;
    }
    if (PaintingLoad) PaintingLoad->CancelHandle();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::LeafBack);
    // The old painting stays visible while the next one loads.
    UMythicUIManagerSubsystem::Transition(Reading, ESlateVisibility::Collapsed);
    UMythicUIManagerSubsystem::Transition(ArtFit, ESlateVisibility::Collapsed);
    UMythicUIManagerSubsystem::Transition(Field, ESlateVisibility::Collapsed);
    UMythicUIManagerSubsystem::Transition(Headline, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::OpenTrade));
}

void UMythicProficiencyPageWidget::OpenTrade() {
    const auto *Row = Trades->GetSelectedItem<UMythicProficiencyVM>();
    if (!Row || !IsActivated()) return;
    const auto &Progress = Row->Progress;
    DisplayedTrade = Progress.TrackTag;
    Emblem->SetBrushFromSoftTexture(Progress.Icon, false);
    Trade->SetText(Progress.Name);
    if (bInspecting && Steps.IsValidIndex(ChosenLevel - Leaf.First) && Progression.IsValid()) {
        const FText &Title = Steps[ChosenLevel - Leaf.First].Name;
        if (!Title.IsEmpty()) {
            const auto &Track = Progression->Proficiencies[Row->RosterIndex];
            const auto &Marks = Track.Definition->KeyMilestones;
            const auto SameName = [&Title](const FMilestone &Mark) { return Mark.Name.EqualTo(Title); };
            // A title can move when the cap changes. A repeated title does not identify a particular stop.
            const int32 Key = Marks.IndexOfByPredicate(SameName);
            if (Key != INDEX_NONE && Key == Marks.FindLastByPredicate(SameName)) {
                ChosenLevel = Track.Definition->GetMilestoneLevel(Key);
            }
        }
    }
    TraceRoad(Progress);
    ShowProgress(Progress, true);
    ChangePainting();
    UMythicUIManagerSubsystem::Transition(Headline, ESlateVisibility::SelfHitTestInvisible);
    UMythicUIManagerSubsystem::Transition(Lettering, ESlateVisibility::SelfHitTestInvisible);
}

const FMythicTradeDrawing &UMythicProficiencyPageWidget::CurrentDrawing() const {
    const auto *Drawing = Drawings.Find(DisplayedTrade);
    return Drawing && !Drawing->Painting.IsNull() ? *Drawing : CommonLand;
}

TConstArrayView<FVector2D> UMythicProficiencyPageWidget::CurrentBends() const {
    const auto &Bends = CurrentDrawing().Bends;
    if (bLong) return LongRoad;
    return Bends.Num() >= 2 && Bends.Num() <= BendParameters.Num() ? Bends : CommonLand.Bends;
}

void UMythicProficiencyPageWidget::TraceRoad(const FProficiencySummary &Progress) {
    const FVector2D Extent(MapSize->GetWidthOverride(), MapSize->GetHeightOverride());
    const float Spacing = FMythicTradeRoad::Spacing(Progress, StepSpace, SealSpace);
    bLong = false;
    Course.Measure(CurrentBends(), Extent);
    Capacity = Course.Capacity(Spacing);
    if (Progress.MaxLevel > Capacity && LongRoad.Num() >= 2 && LongRoad.Num() <= BendParameters.Num()) {
        bLong = true;
        Course.Measure(CurrentBends(), Extent);
        Capacity = Course.Capacity(Spacing);
    }
    const auto Bends = CurrentBends();
    for (auto *Layer : { Road.Get(), Pennant.Get() }) {
        auto *Ink = Layer->GetDynamicMaterial();
        if (!Ink || Bends.Num() > BendParameters.Num()) continue;
        Ink->SetScalarParameterValue(BendCountParameter, Bends.Num());
        for (int32 Index = 0; Index < Bends.Num(); ++Index) {
            const auto &Bend = Bends[Index];
            Ink->SetVectorParameterValue(BendParameters[Index], FLinearColor(Bend.X, Bend.Y, 0.f, 0.f));
        }
    }
}

void UMythicProficiencyPageWidget::ChangePainting() {
    if (PaintingLoad) PaintingLoad->CancelHandle();
    PaintingLoad.Reset();
    const auto &Drawing = CurrentDrawing();
    if (auto *Pin = Tack->GetDynamicMaterial()) Pin->SetScalarParameterValue(HarvestParameter, Drawing.bHarvest ? 1.f : 0.f);
    Tack->Reveal();
    const auto &Area = Drawing.Tool;
    if (auto *Art = ToolStudy->GetDynamicMaterial()) {
        Art->SetVectorParameterValue(RegionParameter, FLinearColor(Area.X, Area.Y, Area.Z, Area.W));
    }
    ToolStudy->Reveal();
    MovingDetail.Reset();
    WorkingPart->SetVisibility(ESlateVisibility::Collapsed);
    Accents->SetVisibility(ESlateVisibility::Collapsed);
    if (Drawing.Painting.IsValid()) {
        PaintLandscape();
        return;
    }
    TArray<FSoftObjectPath> Images;
    if (!Drawing.Painting.IsNull()) Images.Add(Drawing.Painting.ToSoftObjectPath());
    if (!CommonLand.Painting.IsNull()) Images.AddUnique(CommonLand.Painting.ToSoftObjectPath());
    PaintingLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(Images,
        FStreamableDelegate::CreateUObject(this, &ThisClass::PaintLandscape));
}

void UMythicProficiencyPageWidget::PaintLandscape() {
    if (!IsActivated() || DisplayedTrade != SelectedTrade) return;
    const auto &Drawing = CurrentDrawing().Painting.IsValid() ? CurrentDrawing() : CommonLand;
    auto *Paint = Landscape->GetDynamicMaterial();
    if (!Paint || !Drawing.Painting.IsValid()) return;
    UTexture *Outgoing = Landscape->IsVisible() ? Paint->K2_GetTextureParameterValue(PaintingParameter) : nullptr;
    Paint->SetTextureParameterValue(PreviousPaintingParameter, Outgoing ? Outgoing : Drawing.Painting.Get());
    Paint->SetTextureParameterValue(PaintingParameter, Drawing.Painting.Get());
    Landscape->SetVisibility(ESlateVisibility::HitTestInvisible);
    Landscape->Reveal();
    const auto &Hub = Drawing.Hub;
    if (Hub.Z > 0 && Hub.W > 0) {
        if (auto *Wheel = WorkingPart->GetDynamicMaterial()) {
            Wheel->SetVectorParameterValue(AxleParameter, FLinearColor(Hub.X, Hub.Y, Hub.Z, Hub.W));
            WorkingPart->SetVisibility(ESlateVisibility::HitTestInvisible);
            WorkingPart->Reveal();
        }
    }
    int32 Used = 0;
    for (const auto &Detail : Drawing.Accents) {
        if (Detail.Kind == EMythicPenDetail::None || Detail.Size.GetMin() <= 0) continue;
        auto *Layer = Cast<UMythicClothImage>(Accents->GetChildAt(Used));
        if (!Layer) {
            Layer = WidgetTree->ConstructWidget<UMythicClothImage>();
            Layer->SetBrushFromMaterial(DetailBrush);
            auto *Spot = Accents->AddChildToCanvas(Layer);
            Spot->SetAlignment(FVector2D(.5, .5));
            Spot->SetPosition(FVector2D::ZeroVector);
        }
        ++Used;
        auto *Spot = CastChecked<UCanvasPanelSlot>(Layer->Slot);
        Spot->SetAnchors(FAnchors(Detail.Centre.X, Detail.Centre.Y));
        Spot->SetSize(Detail.Size);
        if (auto *Ink = Layer->GetDynamicMaterial()) {
            Ink->SetVectorParameterValue(DetailParameter, FLinearColor(.5f, .5f,
                static_cast<uint8>(Detail.Kind), Detail.Size.X / Detail.Size.Y));
        }
        Layer->SetVisibility(ESlateVisibility::HitTestInvisible);
        Layer->Reveal();
    }
    for (int32 Index = Used; Index < Accents->GetChildrenCount(); ++Index) {
        Accents->GetChildAt(Index)->SetVisibility(ESlateVisibility::Collapsed);
    }
    Accents->SetVisibility(ESlateVisibility::HitTestInvisible);
    StirLandscape(ReadingMark);
}

void UMythicProficiencyPageWidget::StirLandscape(int32 Index) {
    if (!Steps.IsValidIndex(Index) || !Landscape->IsVisible()) return;
    const auto *Cell = CastChecked<UCanvasPanelSlot>(Stops->GetChildAt(Index)->Slot);
    const FVector2D Extent(MapSize->GetWidthOverride(), MapSize->GetHeightOverride());
    const FVector2D At = Cell->GetAnchors().Minimum;
    UMythicClothImage *Near = nullptr;
    double Best = TNumericLimits<double>::Max();
    auto Consider = [&](UMythicClothImage *Layer, FVector2D Centre, FVector2D Size) {
        if (!Layer->IsVisible()) return;
        const FVector2D Reach = Size * .5 + Cell->GetSize();
        const double Distance = ((At - Centre) * Extent / Reach).SizeSquared();
        if (Distance < Best && Distance <= 1.) {
            Near = Layer;
            Best = Distance;
        }
    };
    const auto &Hub = CurrentDrawing().Hub;
    if (WorkingPart->IsVisible()) Consider(WorkingPart, FVector2D(Hub.X, Hub.Y), Extent * FVector2D(Hub.Z, Hub.W));
    for (int32 I = 0; I < Accents->GetChildrenCount(); ++I) {
        auto *Layer = CastChecked<UMythicClothImage>(Accents->GetChildAt(I));
        auto *Spot = CastChecked<UCanvasPanelSlot>(Layer->Slot);
        Consider(Layer, Spot->GetAnchors().Minimum, Spot->GetSize());
    }
    if (MovingDetail.Get() == Near) return;
    if (MovingDetail.IsValid()) MovingDetail->SetPressed(false);
    MovingDetail = Near;
    if (Near) {
        Near->Reveal();
        Near->SetPressed(true);
    }
}

void UMythicProficiencyPageWidget::HandleStatChanged(const FMythicStat &Stat, float, float) {
    auto *Row = ByExperience.FindRef(Stat).Get();
    if (!Row || !Progression.IsValid()) return;
    Row->Refresh(*Progression);
    if (Row->Progress.TrackTag == DisplayedTrade && DisplayedTrade == SelectedTrade) {
        ShowProgress(Row->Progress, false);
        if (Steps.IsValidIndex(ReadingMark)) ShowDistance(Steps[ReadingMark]);
    }
}

void UMythicProficiencyPageWidget::ShowProgress(const FProficiencySummary &Progress, bool bNewTrade) {
    const int32 Previous = DisplayedLevel;
    DisplayedLevel = Progress.Level;
    CurrentLevel->SetText(LevelLabel(DisplayedLevel));
    ProgressBar->SetPercent(Progress.ProgressFraction);
    if (Progress.bMastered) {
        Experience->SetText(LOCTEXT("Master", "Mastered"));
    } else {
        const double Earned = FMath::FloorToDouble(Progress.CurrentXP - Progress.LevelXPStart);
        const double Cost = FMath::CeilToDouble(Progress.LevelXPEnd - Progress.LevelXPStart);
        Experience->SetText(FText::Format(LOCTEXT("WithinRank", "{0} / {1} XP"), FText::AsNumber(Earned), FText::AsNumber(Cost)));
    }
    NextGain->SetVisibility(Progress.NextLevelGain.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    NextLevel->SetText(LevelLabel(Progress.Level + 1));
    Gain->SetText(Progress.NextLevelGain);

    if (Capacity < 1) return;
    const auto Here = FMythicProficiencyLeaf::ForLevel(Progress.Level, Progress.MaxLevel, Capacity);
    if (!bInspecting) {
        ChosenLevel = Here.Contains(Progress.NextMilestoneLevel)
            ? Progress.NextMilestoneLevel : FMath::Min(Progress.Level + 1, Here.Last());
    }
    if (bNewTrade) {
        PendingLevel = FMath::Clamp(ChosenLevel, 1, Progress.MaxLevel);
        OpenLeaf();
        return;
    }
    if (Steps.ContainsByPredicate([&](const auto &Step) {
        return Step.bMilestone && Previous < Step.Level && Step.Level <= Progress.Level;
    })) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Seal);

    if (!bInspecting && (!Leaf.Contains(ChosenLevel) || PendingLevel)) {
        GoToLevel(ChosenLevel, false);
        return;
    }
    MoveFlag(Progress, false);
    if (Previous != Progress.Level) {
        for (int32 Index = 0; Index < Steps.Num(); ++Index) {
            const auto &Step = Steps[Index];
            if ((Step.Level > Previous) != (Step.Level > Progress.Level)) {
                CastChecked<UMythicMilestoneLine>(Stops->GetChildAt(Index))->ShowEarned(Step.Level <= Progress.Level);
            }
        }
        WriteLabels(Progress);
        if (!bInspecting) ReadMark(ChosenLevel - Leaf.First);
    }
}

void UMythicProficiencyPageWidget::MoveFlag(const FProficiencySummary &Progress, bool bFresh) {
    const float Start = bFresh ? 0.f : Travelled;
    const float Position = Progress.Level + (Progress.bMastered ? 0.f : Progress.ProgressFraction);
    Travelled = Course.AtFraction(Leaf.Fraction(Position));
    Pennant->SetVisibility(Leaf.Contains(Progress.Level) ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    for (auto *Layer : { Road.Get(), Pennant.Get() }) {
        if (auto *Ink = Layer->GetDynamicMaterial()) {
            Ink->SetScalarParameterValue(PreviousParameter, Start);
            Ink->SetScalarParameterValue(DistanceParameter, Travelled);
            Layer->Reveal();
        }
    }
}

void UMythicProficiencyPageWidget::RefreshControls() {
    OfferInspection(!bInspecting && !Steps.IsEmpty());
    UMythicUIManagerSubsystem::Transition(LeafControls,
        Leaf.Total > 1 ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    if (Leaf.Total <= 1) return;
    Folio->SetText(FText::Format(LOCTEXT("Leaves", "{0} / {1}"), FText::AsNumber(Leaf.Number), FText::AsNumber(Leaf.Total)));
    PreviousLeaf->SetIsInteractionEnabled(Leaf.Number > 1);
    NextLeaf->SetIsInteractionEnabled(Leaf.Number < Leaf.Total);
}

void UMythicProficiencyPageWidget::TurnLeaf(int32 Direction) {
    const auto *Row = Trades->GetSelectedItem<UMythicProficiencyVM>();
    if (!Row || DisplayedTrade != SelectedTrade || Leaf.Total <= 1) return;
    const int32 Last = Row->Progress.MaxLevel;
    const auto From = PendingLevel ? FMythicProficiencyLeaf::ForLevel(PendingLevel, Last, Capacity) : Leaf;
    if (Direction > 0) {
        if (From.Last() < Last) GoToLevel(From.Last() + 1, true);
    } else if (From.First > 1) {
        GoToLevel(From.First - 1, true);
    }
}

void UMythicProficiencyPageWidget::GoToLevel(int32 Level, bool bManual) {
    if (bManual) bInspecting = true;
    PendingLevel = Level;
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::LeafBack);
    UMythicUIManagerSubsystem::Transition(Reading, ESlateVisibility::Collapsed);
    UMythicUIManagerSubsystem::Transition(Field, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::OpenLeaf));
}

void UMythicProficiencyPageWidget::OpenLeaf() {
    const auto *Row = Trades->GetSelectedItem<UMythicProficiencyVM>();
    if (!IsActivated() || !Row || !Progression.IsValid() || DisplayedTrade != SelectedTrade || !PendingLevel) return;
    const auto &Progress = Row->Progress;
    ChosenLevel = PendingLevel;
    PendingLevel = 0;
    Leaf = FMythicProficiencyLeaf::ForLevel(ChosenLevel, Progress.MaxLevel, Capacity);
    Progression->ReadLevels(Row->RosterIndex, Leaf.First, Leaf.Count, Progress.CurrentXP, Steps);
    UMythicUIManagerSubsystem::CancelTransition(Reading);
    Reading->SetVisibility(ESlateVisibility::Collapsed);
    ReadingMark = INDEX_NONE;
    PlaceSeals(Progress);
    MoveFlag(Progress, true);
    RefreshControls();
    ReadMark(ChosenLevel - Leaf.First);
    UMythicUIManagerSubsystem::Transition(Field, ESlateVisibility::SelfHitTestInvisible);
    if (!bInspecting) return;
    // The menu shell owns CommonUI focus. Wait for the new seals to enter its focus path.
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this] {
        if (!IsActivated() || !bInspecting || PendingLevel || DisplayedTrade != SelectedTrade) return;
        if (UWidget *Target = NativeGetDesiredFocusTarget()) Target->SetUserFocus(GetOwningPlayer());
    }));
}

void UMythicProficiencyPageWidget::PlaceSeals(const FProficiencySummary &Progress) {
    while (Stops->GetChildrenCount() > Steps.Num()) {
        auto *Last = CastChecked<UMythicMilestoneLine>(Stops->GetChildAt(Stops->GetChildrenCount() - 1));
        Last->OnPointerMove.Unbind();
        Last->OnHovered().RemoveAll(this);
        Last->OnUnhovered().RemoveAll(this);
        Last->OnClicked().RemoveAll(this);
        Last->RemoveFromParent();
        SealPool.Release(Last);
    }
    const auto Bends = CurrentBends();
    for (int32 Index = 0; Index < Steps.Num(); ++Index) {
        auto *Line = Cast<UMythicMilestoneLine>(Stops->GetChildAt(Index));
        if (!Line) {
            Line = SealPool.GetOrCreateInstance<UMythicMilestoneLine>(MilestoneClass);
            auto *Placement = Stops->AddChildToCanvas(Line);
            Placement->SetAutoSize(false);
            Placement->SetPosition(FVector2D::ZeroVector);
            Line->OnPointerMove.BindUObject(this, &ThisClass::PointAt, Index);
            Line->OnHovered().AddUObject(this, &ThisClass::PointAt, Index);
            Line->OnUnhovered().AddUObject(this, &ThisClass::LeaveMark, Index);
            Line->OnClicked().AddUObject(this, &ThisClass::EnterRoad, Index);
            FCustomWidgetNavigationDelegate Navigate;
            Navigate.BindDynamic(this, &ThisClass::FollowPath);
            Line->SetNavigationRuleCustom(EUINavigation::Left, Navigate);
            Line->SetNavigationRuleCustom(EUINavigation::Right, Navigate);
            Line->SetNavigationRuleCustom(EUINavigation::Up, Navigate);
            Line->SetNavigationRuleCustom(EUINavigation::Down, Navigate);
            Line->SetNavigationRuleCustom(EUINavigation::Next, Navigate);
            Line->SetNavigationRuleCustom(EUINavigation::Previous, Navigate);
        }

        const auto &Step = Steps[Index];
        const float Distance = Course.AtFraction(Leaf.Fraction(Step.Level));
        const FVector2D Point = FMythicTradeRoad::PointAt(Bends, Distance);
        auto *Cell = CastChecked<UCanvasPanelSlot>(Line->Slot);
        Cell->SetAlignment(FVector2D(.5, .5));
        Cell->SetAnchors(FAnchors(Point.X, Point.Y));
        Cell->SetSize(FVector2D(StepSpace, StepSpace));
        Line->Present(Step, Progress.Icon);
        Line->ShowEarned(Step.Level <= Progress.Level);
    }
    WriteLabels(Progress);
}

void UMythicProficiencyPageWidget::WriteLabels(const FProficiencySummary &Progress) {
    const FVector2D Extent(MapSize->GetWidthOverride(), MapSize->GetHeightOverride());
    TArray<FBox2D> Occupied;
    Occupied.Reserve(Steps.Num() + FMath::Min(Progress.MilestoneCount, Steps.Num()));
    // The ordinary button keeps the same hit target as a seal. Its dot leaves more room for lettering.
    for (int32 Index = 0; Index < Steps.Num(); ++Index) {
        auto *Cell = CastChecked<UCanvasPanelSlot>(Stops->GetChildAt(Index)->Slot);
        const FVector2D Centre = Cell->GetAnchors().Minimum * Extent;
        const FVector2D Radius = Cell->GetSize() * (Steps[Index].bMilestone ? .5 : .25);
        Occupied.Emplace(Centre - Radius, Centre + Radius);
    }
    if (Leaf.Contains(Progress.Level)) {
        const int32 Here = Progress.Level - Leaf.First;
        const auto &Start = Occupied[Here];
        const auto &Next = Occupied[FMath::Min(Here + 1, Steps.Num() - 1)];
        FBox2D Sweep = Start + Next;
        Sweep.Min -= FlagRoom * Extent;
        Occupied.Add(Sweep);
    }
    const auto &Hub = CurrentDrawing().Hub;
    if (Hub.Z > 0 && Hub.W > 0) {
        const FVector2D Centre = Extent * FVector2D(Hub.X, Hub.Y);
        const FVector2D Radius = Extent * FVector2D(Hub.Z, Hub.W) * .5;
        Occupied.Emplace(Centre - Radius, Centre + Radius);
    }
    for (int32 Index = 0; Index < Steps.Num(); ++Index) {
        if (!Steps[Index].bMilestone) continue;
        auto *Line = CastChecked<UMythicMilestoneLine>(Stops->GetChildAt(Index));
        const bool bIsolated = (Index == 0 || !Steps[Index - 1].bMilestone)
            && (Index + 1 == Steps.Num() || !Steps[Index + 1].bMilestone);
        Line->PlaceLabel(Occupied[Index].GetCenter(), Extent, Occupied, bIsolated);
    }
}

void UMythicProficiencyPageWidget::OfferInspection(bool bAvailable) {
    UMythicUIManagerSubsystem::Transition(InspectButton, bAvailable ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
}

void UMythicProficiencyPageWidget::Inspect() {
    if (bInspecting) return;
    if (UWidget *Target = FollowPath(EUINavigation::Right)) Target->SetUserFocus(GetOwningPlayer());
}

int32 UMythicProficiencyPageWidget::NearestMark(EUINavigation Direction) const {
    const int32 ChosenMark = ChosenLevel - Leaf.First;
    if (Direction == EUINavigation::Next) return ChosenMark + 1;
    if (Direction == EUINavigation::Previous) return ChosenMark - 1;

    // Use the seals as targets. Longer names and taller drawings move the button centres.
    const FVector2D Extent = Stops->GetCachedGeometry().GetLocalSize();
    const auto Position = [&](int32 I) {
        return CastChecked<UCanvasPanelSlot>(Stops->GetChildAt(I)->Slot)->GetAnchors().Minimum * Extent;
    };
    const FVector2D From = Position(ChosenMark);
    const bool bVertical = Direction == EUINavigation::Up || Direction == EUINavigation::Down;
    const bool bNegative = Direction == EUINavigation::Up || Direction == EUINavigation::Left;
    const double HalfLabel = StepSpace * .5;
    int32 Best = INDEX_NONE;
    double Least = TNumericLimits<double>::Max();
    for (int32 I = 0; I < Stops->GetChildrenCount(); ++I) {
        const FVector2D Delta = Position(I) - From;
        const double Along = bVertical ? Delta.Y : Delta.X;
        const double Forward = bNegative ? -Along : Along;
        if (Forward <= HalfLabel) continue;
        const double Cost = Delta.SizeSquared() / Forward;
        if (Cost < Least) {
            Least = Cost;
            Best = I;
        }
    }
    return Best;
}

UWidget *UMythicProficiencyPageWidget::FollowPath(EUINavigation Direction) {
    // Input can beat the transition to the next trade.
    if (DisplayedTrade != SelectedTrade) {
        UMythicUIManagerSubsystem::CancelTransition(Headline);
        OpenTrade();
    }
    if (PendingLevel) return NativeGetDesiredFocusTarget();
    if (!Leaf.Contains(ChosenLevel)) return EntryOrList(Trades);
    const int32 ChosenMark = ChosenLevel - Leaf.First;
    int32 Index = ChosenMark;
    if (bInspecting) {
        Index = NearestMark(Direction);
        if (Index < 0 || Index >= Stops->GetChildrenCount()) {
            const bool bForward = Direction == EUINavigation::Next && Leaf.Number < Leaf.Total;
            if (bForward || (Direction == EUINavigation::Previous && Leaf.Number > 1)) {
                TurnLeaf(bForward ? 1 : -1);
                return Stops->GetChildAt(ChosenMark);
            }
            if (Direction == EUINavigation::Left || Direction == EUINavigation::Previous || Direction == EUINavigation::Next) {
                TryHandleNestedBackAction();
                return EntryOrList(Trades);
            }
            return Stops->GetChildAt(ChosenMark);
        }
    }
    EnterRoad(Index);
    return Stops->GetChildAt(Index);
}

void UMythicProficiencyPageWidget::EnterRoad(int32 Index) {
    if (PendingLevel || DisplayedTrade != SelectedTrade || !Steps.IsValidIndex(Index)) return;
    const bool bEntering = !bInspecting;
    bInspecting = true;
    ChosenLevel = Leaf.First + Index;
    ReadMark(Index);
    OfferInspection(false);
    UMythicInterfaceAudioSubsystem::Respond(this, bEntering ? EMythicInterfaceSound::Seal : EMythicInterfaceSound::Stroke);
}

bool UMythicProficiencyPageWidget::TryHandleNestedBackAction() {
    if (!bInspecting) return false;
    bInspecting = false;
    if (const auto *Row = Trades->GetSelectedItem<UMythicProficiencyVM>()) {
        ShowProgress(Row->Progress, false);
        if (!PendingLevel) ReadMark(ChosenLevel - Leaf.First);
    }
    OfferInspection(true);
    EntryOrList(Trades)->SetUserFocus(GetOwningPlayer());
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Back);
    return true;
}

void UMythicProficiencyPageWidget::PointAt(int32 Index) {
    if (PendingLevel || !UMythicUIActionRouter::IsPointerMoving(GetOwningLocalPlayer()) || ReadingMark == Index) return;
    ReadMark(Index);
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Stroke);
}

void UMythicProficiencyPageWidget::LeaveMark(int32 Index) {
    if (!PendingLevel && ReadingMark == Index && Index != ChosenLevel - Leaf.First) ReadMark(ChosenLevel - Leaf.First);
}

void UMythicProficiencyPageWidget::ReadMark(int32 Index) {
    if (DisplayedTrade != SelectedTrade || !Steps.IsValidIndex(Index)) return;
    if (Index != ReadingMark && Steps.IsValidIndex(ReadingMark)) {
        if (Steps[Index].Icon != Steps[ReadingMark].Icon) {
            UMythicUIManagerSubsystem::Transition(ArtFit, ESlateVisibility::Collapsed);
        }
        CastChecked<UMythicMilestoneLine>(Stops->GetChildAt(ReadingMark))->ShowInspection(false, false);
    }
    CastChecked<UMythicMilestoneLine>(Stops->GetChildAt(Index))->ShowInspection(
        true, bInspecting && ChosenLevel == Leaf.First + Index);
    if (ReadingMark == Index) return;
    ReadingMark = Index;
    StirLandscape(Index);
    UMythicUIManagerSubsystem::Transition(Reading, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::ShowReward));
}

void UMythicProficiencyPageWidget::ShowReward() {
    const auto *Row = Trades->GetSelectedItem<UMythicProficiencyVM>();
    if (!IsActivated() || DisplayedTrade != SelectedTrade || PendingLevel || !Row || !Steps.IsValidIndex(ReadingMark)) return;
    auto &Preview = Steps[ReadingMark];
    const bool bStudy = Preview.Icon.IsNull() && CurrentDrawing().Tool.Z > 0;
    ToolStudy->SetVisibility(bStudy ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    RewardIcon->SetVisibility(bStudy ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    if (!bStudy) {
        RewardIcon->SetBrushFromSoftTexture(Preview.Icon.IsNull() ? Row->Progress.Icon : Preview.Icon, false);
        RewardIcon->SetColorAndOpacity(Preview.Icon.IsNull() ? ToolInk : FLinearColor::White);
    }
    MilestoneName->SetText(Preview.Name.IsEmpty() ? LevelLabel(Preview.Level) : Preview.Name);
    MilestoneLevel->SetText(LevelLabel(Preview.Level));
    MilestoneLevel->SetVisibility(Preview.Name.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    Grants->ClearChildren();
    GrantPool.ReleaseAll();
    for (const auto &Grant : Preview.Grants) {
        auto *Line = GrantPool.GetOrCreateInstance<UMythicGrantLine>(GrantClass);
        Grants->AddChild(Line);
        Line->Present(Grant);
    }
    Benefits->SetText(Preview.Level == 1 ? Row->Progress.Description : Preview.RegularGain);
    Benefits->SetVisibility(Benefits->GetText().IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    ShowDistance(Preview);
    Transcript->ScrollToStart();
    UMythicUIManagerSubsystem::Transition(ArtFit, ESlateVisibility::HitTestInvisible);
    UMythicUIManagerSubsystem::Transition(Reading, ESlateVisibility::SelfHitTestInvisible);
}

void UMythicProficiencyPageWidget::ShowDistance(FProficiencyMilestonePreview &Preview) {
    const auto *Row = Trades->GetSelectedItem<UMythicProficiencyVM>();
    if (!Row) return;
    Preview.UpdateDistance(Row->Progress.CurrentXP);
    Description->SetText(Preview.RemainingXP > 0
        ? FText::Format(LOCTEXT("Distance", "{0} XP to go"), FText::AsNumber(Preview.RemainingXP))
        : LOCTEXT("Reached", "Reached"));
}

#undef LOCTEXT_NAMESPACE
