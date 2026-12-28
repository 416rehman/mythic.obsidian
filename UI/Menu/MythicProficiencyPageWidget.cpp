// Copyright Stellar Games. All Rights Reserved.

#include "MythicProficiencyPageWidget.h"
#include "MythicMenuShell.h"

#include "CommonTextBlock.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/ListView.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "GAS/MythicStatComponent.h"
#include "GameFramework/PlayerState.h"
#include "ICommonInputModule.h"
#include "Input/CommonUIInputTypes.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Player/MythicPlayerController.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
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

FVector2D FMythicTradeDrawing::PointAt(float Distance) const {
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

void UMythicProficiencyVM::Refresh(const UProficiencyComponent &Owner) {
    Progress = Owner.GetSummary(RosterIndex);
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
    const auto &Style = FMythicUIStyle::Get();
    TrackName->SetStyle(bSelected ? SelectedFace : NormalFace);
    TrackName->SetColorAndOpacity(bSelected ? Style.Caution : Style.Ink);
    Rank->SetColorAndOpacity(bSelected ? Style.Caution : Style.InkSubtle);
    Tool->SetColorAndOpacity(bSelected ? Style.Caution : Style.Ink);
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

void UMythicMilestoneLine::Place(const FMythicLandmark &Drawing, TSoftObjectPtr<UTexture2D> TradeIcon) {
    const FVector2D Size = Drawing.Size;
    Plate->SetWidthOverride(Size.X);
    const double Width = FMath::Max(Size.X, double(LabelSpace->GetWidthOverride()));
    const FVector2D Area(Width, Size.Y + LabelSpace->GetHeightOverride());
    auto *Placement = CastChecked<UCanvasPanelSlot>(Slot);
    Placement->SetSize(Area);
    Placement->SetAlignment(FVector2D(.5, Size.Y / Area.Y));
    Impression->SetBrushFromSoftTexture(TradeIcon, false);
    bLooking = false;
    Seal->Reveal();
}

void UMythicMilestoneLine::ClearIllustration(FName PaintingParameter) {
    // A pooled button must not keep the last trade's painting resident.
    for (auto *Layer : { Illustration.Get(), WorkingPart.Get() }) {
        if (auto *Ink = Layer->GetDynamicMaterial()) Ink->SetTextureParameterValue(PaintingParameter, nullptr);
        Layer->SetVisibility(ESlateVisibility::Collapsed);
    }
    Detail->SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicMilestoneLine::Illustrate(UTexture2D &Painting, FName PaintingParameter, const FMythicLandmark &Drawing) {
    const auto Bounds = [](const FVector4 &V) { return FLinearColor(V.X, V.Y, V.Z, V.W); };
    auto Print = [&](UMythicClothImage &Layer, const FVector4 &Region) {
        if (auto *Ink = Layer.GetDynamicMaterial()) {
            Ink->SetTextureParameterValue(PaintingParameter, &Painting);
            Ink->SetVectorParameterValue(RegionParameter, Bounds(Region));
            Layer.SetVisibility(ESlateVisibility::HitTestInvisible);
            Layer.SetPressed(bLooking);
        }
    };
    Print(*Illustration, Drawing.Region);
    if (Drawing.Detail != EMythicPenDetail::None) {
        if (auto *Ink = Detail->GetDynamicMaterial()) {
            Ink->SetVectorParameterValue(DetailParameter, FLinearColor(Drawing.Origin.X, Drawing.Origin.Y,
                static_cast<uint8>(Drawing.Detail), Drawing.Size.X / Drawing.Size.Y));
            Detail->SetVisibility(ESlateVisibility::HitTestInvisible);
            Detail->SetPressed(bLooking);
        }
    }
    if (Drawing.Wheel.Z > 0 && Drawing.Wheel.W > 0) {
        if (auto *Ink = WorkingPart->GetDynamicMaterial()) Ink->SetVectorParameterValue(AxleParameter, Bounds(Drawing.Axle));
        Print(*WorkingPart, Drawing.Wheel);
    }
}

void UMythicMilestoneLine::Present(const FProficiencyMilestonePreview &Preview, int32 Current) {
    const bool bEarned = Preview.Level <= Current;
    for (auto *Layer : { Seal.Get(), Illustration.Get() }) {
        if (auto *Ink = Layer->GetDynamicMaterial()) Ink->SetScalarParameterValue(EarnedParameter, bEarned ? 1.f : 0.f);
    }
    Impression->SetColorAndOpacity(bEarned ? GiltTool : DryTool);
    Title->SetText(Preview.Name);
    Threshold->SetText(FText::AsNumber(Preview.Level));
    Threshold->SetColorAndOpacity(bEarned ? EarnedInk : FutureInk);
#if WITH_ACCESSIBILITY
    if (const auto Button = GetCachedWidget()) {
        Button->SetAccessibleBehavior(EAccessibleBehavior::Custom, FText::Format(
            bEarned ? LOCTEXT("Reached", "Earned, {0}, {1}. {2}") : LOCTEXT("Ahead", "{0}, {1}. {2}"),
            LevelLabel(Preview.Level), Preview.Name, Preview.Benefits.IsEmpty() ? Preview.RegularGain : Preview.Benefits));
    }
#endif
}

void UMythicMilestoneLine::ShowInspection(bool bReading, bool bFocused) {
    UMythicUIManagerSubsystem::Transition(Annotation, bReading ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Annotation->SetPressed(bFocused);
    if (bLooking == bReading) return;
    bLooking = bReading;
    Illustration->Reveal();
    Illustration->SetPressed(bLooking);
    Detail->Reveal();
    Detail->SetPressed(bLooking);
    WorkingPart->Reveal();
    WorkingPart->SetPressed(bLooking);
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
    Seal->SetPressed(false);
}

float UMythicProficiencyPageWidget::ReaderCentre() const {
    const float Shelf = CastChecked<UHorizontalBoxSlot>(Library->Slot)->GetSize().Value;
    const float Opening = CastChecked<UHorizontalBoxSlot>(BodySpace->Slot)->GetSize().Value;
    return Shelf + Opening * .5f;
}

void UMythicProficiencyPageWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    SealPool.ReleaseAllSlateResources();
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
    if (Stats.IsValid()) Stats->OnStatChanged.RemoveAll(this);
    if (Progression.IsValid()) Progression->OnRosterChanged.RemoveAll(this);
    if (PaintingLoad) PaintingLoad->CancelHandle();
    PaintingLoad.Reset();
    UMythicUIManagerSubsystem::CancelTransition(Leaves);
    UMythicMenuShell::ReleaseWhenHidden(*this, FSimpleDelegate::CreateWeakLambda(this, [this] {
        for (int32 I = 0; I < Stops->GetChildrenCount(); ++I) {
            CastChecked<UMythicMilestoneLine>(Stops->GetChildAt(I))->ClearIllustration(PaintingParameter);
        }
    }));
    UMythicUIManagerSubsystem::CancelTransition(Lettering);
    UMythicUIManagerSubsystem::CancelTransition(Reading);
    bInspecting = false;
    Stats.Reset();
    Progression.Reset();
    ByExperience.Reset();
    DisplayedTrade = {};
    Super::NativeOnDeactivated();
}

UWidget *UMythicProficiencyPageWidget::NativeGetDesiredFocusTarget() const {
    if (bInspecting) return Stops->GetChildAt(ChosenMark);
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
    Trades->SetListItems(Rows);
    Empty->SetVisibility(Rows.IsEmpty() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (Rows.IsEmpty()) {
        DisplayedTrade = {};
        bInspecting = false;
        OfferInspection(false);
        if (PaintingLoad) PaintingLoad->CancelHandle();
        PaintingLoad.Reset();
        UMythicUIManagerSubsystem::CancelTransition(Lettering);
        UMythicUIManagerSubsystem::CancelTransition(Reading);
        UMythicUIManagerSubsystem::Transition(Leaves, ESlateVisibility::Collapsed);
        return;
    }
    UMythicUIManagerSubsystem::Transition(Leaves, ESlateVisibility::SelfHitTestInvisible);
    auto *Pick = Kept ? *Kept : Rows[0];
    Trades->SetSelectedItem(Pick);
    Trades->RequestScrollItemIntoView(Pick);
    if (IsActivated()) RequestRefreshFocus();
}

void UMythicProficiencyPageWidget::SelectTrade(UObject *Object) {
    if (!Object || !IsActivated()) return;
    SelectedTrade = CastChecked<UMythicProficiencyVM>(Object)->Progress.TrackTag;
    bInspecting = false;
    if (!DisplayedTrade.IsValid()) {
        LeafShade->Reveal();
        Paper->Reveal();
        OpenTrade();
        return;
    }
    if (PaintingLoad) PaintingLoad->CancelHandle();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::LeafBack);
    UMythicUIManagerSubsystem::Transition(Lettering, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::OpenTrade));
}

void UMythicProficiencyPageWidget::OpenTrade() {
    const auto *Row = Trades->GetSelectedItem<UMythicProficiencyVM>();
    if (!Row || !IsActivated()) return;
    const auto &Progress = Row->Progress;
    DisplayedTrade = Progress.TrackTag;
    Emblem->SetBrushFromSoftTexture(Progress.Icon, false);
    Trade->SetText(Progress.Name);
    ShowProgress(Progress, true);
    ChangePainting();
    UMythicUIManagerSubsystem::Transition(Lettering, ESlateVisibility::SelfHitTestInvisible);
}

const FMythicTradeDrawing &UMythicProficiencyPageWidget::CurrentDrawing() const {
    const auto *Drawing = Drawings.Find(DisplayedTrade);
    return Drawing ? *Drawing : Unillustrated;
}

void UMythicProficiencyPageWidget::ChangePainting() {
    PaintingLoad.Reset();
    const auto *Drawing = &CurrentDrawing();
    if (auto *Pin = Tack->GetDynamicMaterial()) Pin->SetScalarParameterValue(HarvestParameter, Drawing->bHarvest ? 1.f : 0.f);
    Tack->Reveal();
    if (auto *Wash = Landscape->GetDynamicMaterial()) Wash->SetScalarParameterValue(ReservedParameter, Drawing->bCompass ? 0.f : 1.f);
    Landscape->Reveal();
    const bool bHasPath = !Drawing->Bends.IsEmpty() && Drawing->Bends.Num() == BendParameters.Num();
    for (auto *Layer : { Road.Get(), Pennant.Get() }) {
        Layer->SetVisibility(bHasPath ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
        auto *Ink = bHasPath ? Layer->GetDynamicMaterial() : nullptr;
        if (!Ink) continue;
        for (int32 Index = 0; Index < BendParameters.Num(); ++Index) {
            const auto &Bend = Drawing->Bends[Index];
            Ink->SetVectorParameterValue(BendParameters[Index], FLinearColor(Bend.X, Bend.Y, 0.f, 0.f));
        }
    }
    if (!bHasPath || Drawing->Painting.IsNull()) return;
    if (Drawing->Painting.IsValid()) {
        PaintLandscape();
        return;
    }
    PaintingLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(Drawing->Painting.ToSoftObjectPath(),
        FStreamableDelegate::CreateUObject(this, &ThisClass::PaintLandscape));
}

void UMythicProficiencyPageWidget::PaintLandscape() {
    const auto *Drawing = Drawings.Find(DisplayedTrade);
    if (!IsActivated() || DisplayedTrade != SelectedTrade || !Drawing || !Drawing->Painting.IsValid()) return;
    const int32 Count = FMath::Min(Drawing->Landmarks.Num(), Stops->GetChildrenCount());
    for (int32 Index = 0; Index < Count; ++Index) {
        auto *Line = CastChecked<UMythicMilestoneLine>(Stops->GetChildAt(Index));
        Line->Illustrate(*Drawing->Painting.Get(), PaintingParameter, Drawing->Landmarks[Index]);
    }
}

void UMythicProficiencyPageWidget::HandleStatChanged(const FMythicStat &Stat, float, float) {
    auto *Row = ByExperience.FindRef(Stat).Get();
    if (!Row || !Progression.IsValid()) return;
    Row->Refresh(*Progression);
    if (Row->Progress.TrackTag == DisplayedTrade && DisplayedTrade == SelectedTrade) {
        ShowProgress(Row->Progress, false);
        if (Row->Progress.Milestones.IsValidIndex(ReadingMark)) ShowDistance(Row->Progress.Milestones[ReadingMark]);
    }
}

void UMythicProficiencyPageWidget::ShowProgress(const FProficiencySummary &Progress, bool bNewTrade) {
    CurrentLevel->SetText(LevelLabel(Progress.Level));
    ProgressBar->SetPercent(Progress.ProgressFraction);
    if (Progress.bMastered) {
        Experience->SetText(LOCTEXT("Master", "Mastered"));
    } else {
        const int32 Earned = FMath::FloorToInt(Progress.CurrentXP - Progress.LevelXPStart);
        const int32 Cost = FMath::CeilToInt(Progress.LevelXPEnd - Progress.LevelXPStart);
        Experience->SetText(FText::Format(LOCTEXT("WithinRank", "{0} / {1} XP"), FText::AsNumber(Earned), FText::AsNumber(Cost)));
    }
    NextGain->SetVisibility(Progress.NextLevelGain.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    NextLevel->SetText(LevelLabel(Progress.Level + 1));
    Gain->SetText(Progress.NextLevelGain);

    const float Start = bNewTrade ? 0.f : Travelled;
    Travelled = Progress.bMastered ? 1.f : (Progress.Level + Progress.ProgressFraction) / Progress.MaxLevel;
    for (auto *Layer : { Road.Get(), Pennant.Get() }) {
        if (auto *Ink = Layer->GetDynamicMaterial()) {
            Ink->SetScalarParameterValue(PreviousParameter, Start);
            Ink->SetScalarParameterValue(DistanceParameter, Travelled);
            Layer->Reveal();
        }
    }

    const auto &Marks = Progress.Milestones;
    if (bNewTrade) {
        ChosenMark = INDEX_NONE;
        ReadingMark = INDEX_NONE;
        UMythicUIManagerSubsystem::CancelTransition(Reading);
        Reading->SetVisibility(ESlateVisibility::Collapsed);
    }
    if (!bInspecting) {
        const int32 Next = Marks.IndexOfByPredicate([&Progress](const auto &Mark) { return Mark.Level > Progress.Level; });
        ChosenMark = Next == INDEX_NONE ? Marks.Num() - 1 : Next;
    }
    if (!bNewTrade && Marks.ContainsByPredicate([&](const auto &Mark) {
        return Mark.Level <= Progress.Level && float(Mark.Level) / Progress.MaxLevel > Start;
    })) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Seal);
    PlaceSeals(Progress, bNewTrade);
    OfferInspection(!bInspecting && !Marks.IsEmpty());
    ReadMark(ChosenMark);
}

void UMythicProficiencyPageWidget::PlaceSeals(const FProficiencySummary &Progress, bool bNewTrade) {
    const auto &Marks = Progress.Milestones;
    while (Stops->GetChildrenCount() > Marks.Num()) {
        auto *Last = CastChecked<UMythicMilestoneLine>(Stops->GetChildAt(Stops->GetChildrenCount() - 1));
        Last->ClearIllustration(PaintingParameter);
        Last->OnPointerMove.Unbind();
        Last->OnHovered().RemoveAll(this);
        Last->OnUnhovered().RemoveAll(this);
        Last->OnClicked().RemoveAll(this);
        Last->RemoveFromParent();
        SealPool.Release(Last);
    }
    const auto *Drawing = &CurrentDrawing();
    for (int32 Index = 0; Index < Marks.Num(); ++Index) {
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

        if (bNewTrade) {
            Line->ClearIllustration(PaintingParameter);
            const float Distance = float(Marks[Index].Level) / Progress.MaxLevel;
            const bool bMapped = !Drawing->Bends.IsEmpty() && Drawing->Bends.Num() == BendParameters.Num();
            const FVector2D Point = bMapped ? Drawing->PointAt(Distance)
                : FVector2D(double(Index + 1) / (Marks.Num() + 1), .5);
            CastChecked<UCanvasPanelSlot>(Line->Slot)->SetAnchors(FAnchors(Point.X, Point.Y));
            if (Drawing->Landmarks.IsValidIndex(Index)) Line->Place(Drawing->Landmarks[Index], Progress.Icon);
            else if (!Unillustrated.Landmarks.IsEmpty()) Line->Place(Unillustrated.Landmarks[0], Progress.Icon);
        }
        Line->Present(Marks[Index], Progress.Level);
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
    const auto *Cell = CastChecked<UCanvasPanelSlot>(Stops->GetChildAt(ChosenMark)->Slot);
    const double LabelHeight = Cell->GetSize().Y * (1. - Cell->GetAlignment().Y);
    const double HalfLabel = (bVertical ? LabelHeight : Cell->GetSize().X) * .5;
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
        UMythicUIManagerSubsystem::CancelTransition(Lettering);
        OpenTrade();
    }
    if (ChosenMark == INDEX_NONE) return EntryOrList(Trades);
    int32 Index = ChosenMark;
    if (bInspecting) {
        Index = NearestMark(Direction);
        if (Index < 0 || Index >= Stops->GetChildrenCount()) {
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
    if (DisplayedTrade != SelectedTrade || !Stops->GetChildAt(Index)) return;
    const bool bEntering = !bInspecting;
    bInspecting = true;
    ChosenMark = Index;
    ReadMark(Index);
    OfferInspection(false);
    UMythicInterfaceAudioSubsystem::Respond(this, bEntering ? EMythicInterfaceSound::Seal : EMythicInterfaceSound::Stroke);
}

bool UMythicProficiencyPageWidget::TryHandleNestedBackAction() {
    if (!bInspecting) return false;
    bInspecting = false;
    ReadMark(ChosenMark);
    OfferInspection(true);
    EntryOrList(Trades)->SetUserFocus(GetOwningPlayer());
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Back);
    return true;
}

void UMythicProficiencyPageWidget::PointAt(int32 Index) {
    if (!UMythicUIActionRouter::IsPointerMoving(GetOwningLocalPlayer()) || ReadingMark == Index) return;
    ReadMark(Index);
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Stroke);
}

void UMythicProficiencyPageWidget::LeaveMark(int32 Index) {
    if (ReadingMark == Index && Index != ChosenMark) ReadMark(ChosenMark);
}

void UMythicProficiencyPageWidget::ReadMark(int32 Index) {
    if (DisplayedTrade != SelectedTrade) return;
    for (int32 I = 0; I < Stops->GetChildrenCount(); ++I) {
        auto *Line = CastChecked<UMythicMilestoneLine>(Stops->GetChildAt(I));
        Line->ShowInspection(Index == I, bInspecting && ChosenMark == I);
    }
    if (ReadingMark == Index) return;
    ReadingMark = Index;
    UMythicUIManagerSubsystem::Transition(Reading, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::ShowReward));
}

void UMythicProficiencyPageWidget::ShowReward() {
    const auto *Row = Trades->GetSelectedItem<UMythicProficiencyVM>();
    if (!IsActivated() || DisplayedTrade != SelectedTrade || !Row || !Row->Progress.Milestones.IsValidIndex(ReadingMark)) return;
    const auto &Preview = Row->Progress.Milestones[ReadingMark];
    const bool bTitleOnly = Preview.Benefits.IsEmpty();
    const auto &Icon = Preview.LearnedSkillIcon.IsNull() ? Row->Progress.Icon : Preview.LearnedSkillIcon;
    RewardIcon->SetBrushFromSoftTexture(Icon, false);
    RewardIcon->SetColorAndOpacity(Preview.LearnedSkillIcon.IsNull() ? ToolInk : FLinearColor::White);
    MilestoneName->SetText(Preview.Name);
    MilestoneLevel->SetText(LevelLabel(Preview.Level));
    if (bTitleOnly) {
        Benefits->SetText(Preview.RegularGain);
        ShowDistance(Preview);
    } else {
        Benefits->SetText(Preview.Benefits);
    }
    Description->SetVisibility(bTitleOnly ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Transcript->ScrollToStart();
    UMythicUIManagerSubsystem::Transition(Reading, ESlateVisibility::SelfHitTestInvisible);
}

void UMythicProficiencyPageWidget::ShowDistance(const FProficiencyMilestonePreview &Preview) {
    if (!Preview.Benefits.IsEmpty()) return;
    Description->SetText(Preview.RemainingXP > 0
        ? FText::Format(LOCTEXT("Distance", "Level gain  ·  {0} XP to go"), FText::AsNumber(Preview.RemainingXP))
        : LOCTEXT("EarnedGain", "Level gain earned"));
}

#undef LOCTEXT_NAMESPACE
