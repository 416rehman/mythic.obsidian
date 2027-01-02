// Copyright Stellar Games. All Rights Reserved.

#include "UI/Widgets/MythicListEntry.h"

#include "UI/Controls/MythicUIActionRouter.h"
#include "CommonInputSubsystem.h"
#include "Components/Image.h"
#include "Components/ListView.h"
#include "Components/TileView.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/SizeBoxSlot.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Components/PanelWidget.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MVVMSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Settings/MythicUserSettings.h"
#include "View/MVVMView.h"
#include "UI/Widgets/MythicClothImage.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

int32 UMythicRowWindow::TileColumns(const UTileView &Tiles) {
    const float Width = Tiles.GetCachedGeometry().GetLocalSize().X;
    const float Pitch = Tiles.GetEntryWidth() + Tiles.GetHorizontalEntrySpacing();
    return FMath::Max(1, FMath::FloorToInt(Width / FMath::Max(1.f, Pitch)));
}

namespace {
class SMythicScrollRow final : public SBox {
public:
    TWeakObjectPtr<UWidget> FollowingRow;
    float RowGap = 0.f;

    int32 OnPaint(const FPaintArgs &Args, const FGeometry &Geometry, const FSlateRect &Clip,
                  FSlateWindowElementList &Elements, int32 Layer, const FWidgetStyle &Style, bool bEnabled) const override {
        const FSlateRect Bounds = Geometry.GetRenderBoundingRect();
        float Bottom = Clip.Bottom;
        if (const UWidget *Row = FollowingRow.Get(); Row && Row->IsVisible()) {
            const float Scale = Geometry.GetAccumulatedLayoutTransform().GetScale();
            Bottom -= (RowGap + Row->GetDesiredSize().Y * 0.5f) * Scale + (Bounds.Bottom - Bounds.Top) * 0.5f;
        }
        if (Bounds.Top >= Clip.Top && Bounds.Bottom <= Bottom) {
            return SBox::OnPaint(Args, Geometry, Clip, Elements, Layer, Style, bEnabled);
        }
        const float Middle = Bounds.GetCenter().Y;
        const float Inset = FMath::Min(Middle - Clip.Top, Bottom - Middle);
        if (Inset <= 0.f) return Layer;
        FWidgetStyle Ink(Style);
        const float Opacity = FMath::SmoothStep(0.f, Middle - Bounds.Top, Inset);
        return SBox::OnPaint(Args, Geometry, Clip, Elements, Layer, Ink.BlendOpacity(Opacity), bEnabled);
    }
};

class SMythicRowWindow final : public SBox {
public:
    FSimpleDelegate SizeChanged;
    mutable FVector2f LastSize = FVector2f::ZeroVector;
    float Extent = 0.f;
    EOrientation Axis = Orient_Vertical;
    float Gap = 0.f;

    void OnArrangeChildren(const FGeometry &Geometry, FArrangedChildren &Children) const override {
        FVector2f Size = Geometry.GetLocalSize();
        float &Space = Axis == Orient_Horizontal ? Size.X : Size.Y;
        if (Extent > 0.f && Space >= Extent) {
            const int32 Count = FMath::FloorToInt((Space + Gap) / (Extent + Gap));
            Space = Count * Extent + (Count - 1) * Gap;
        }
        SBox::OnArrangeChildren(Geometry.MakeChild(Size, FSlateLayoutTransform()), Children);
        if (!Size.Equals(LastSize) && Size.X > 0.f && Size.Y > 0.f) {
            LastSize = Size;
            SizeChanged.ExecuteIfBound();
        }
    }
};
}

void UMythicScrollRow::KeepWithNext(UWidget *FirstRow, float Spacing) {
    FollowingRow = FirstRow;
    RowGap = Spacing;
    if (auto Box = StaticCastSharedPtr<SMythicScrollRow>(MySizeBox)) {
        Box->FollowingRow = FollowingRow;
        Box->RowGap = RowGap;
        Box->Invalidate(EInvalidateWidgetReason::Paint);
    }
}

TSharedRef<SWidget> UMythicScrollRow::RebuildWidget() {
    auto Box = SNew(SMythicScrollRow);
    Box->FollowingRow = FollowingRow;
    Box->RowGap = RowGap;
    MySizeBox = Box;
    if (GetChildrenCount()) CastChecked<USizeBoxSlot>(GetContentSlot())->BuildSlot(MySizeBox.ToSharedRef());
    return MySizeBox.ToSharedRef();
}

TSharedRef<SWidget> UMythicRowWindow::RebuildWidget() {
    auto Window = SNew(SMythicRowWindow);
    MySizeBox = Window;
    if (!IsDesignTime()) Window->SizeChanged.BindUObject(this, &ThisClass::ReframeSelection);
    if (GetChildrenCount()) CastChecked<USizeBoxSlot>(GetContentSlot())->BuildSlot(MySizeBox.ToSharedRef());
    if (const auto *Grid = Cast<UTileView>(GetContent())) {
        if (Grid->GetOrientation() == Orient_Horizontal) FitEntries(Grid->GetEntryWidth(), Grid->GetHorizontalEntrySpacing(), Orient_Horizontal);
        else FitEntries(Grid->GetEntryHeight(), Grid->GetVerticalEntrySpacing(), Orient_Vertical);
    }
    return MySizeBox.ToSharedRef();
}

void UMythicRowWindow::FitRows(int32 ResultCount) {
    const auto *List = Cast<UListView>(GetContent());
    if (!List || List->GetOrientation() != Orient_Vertical || IsDesignTime()) return;
    int32 Rows = FMath::Max(1, ResultCount);
    if (const auto *Tiles = Cast<UTileView>(List)) {
        if (Tiles->GetCachedGeometry().GetLocalSize().X <= 0.f) return;
        Rows = FMath::DivideAndRoundUp(Rows, TileColumns(*Tiles));
    } else {
        // A short directory can be populated before its first recycled row reports a height.
        ReservedRows = Rows;
    }
    if (!MySizeBox) return;
    const auto &Window = static_cast<const SMythicRowWindow &>(*MySizeBox);
    if (Window.Extent <= 0.f) return;

    // Limit empty space below the final row without moving the search controls.
    UWidget *Area = this;
    while (Area->GetParent() && !Area->GetParent()->IsA<UVerticalBox>()) Area = Area->GetParent();
    auto *Column = Cast<UVerticalBox>(Area->GetParent());
    if (!Column) return;
    const auto Box = StaticCastSharedPtr<SVerticalBox>(Column->GetCachedWidget());
    if (!Box) return;
    const float Height = Rows * Window.Extent + (Rows - 1) * Window.Gap;
    Box->GetSlot(Column->GetChildIndex(Area)).SetMaxHeight(Height);
}

void UMythicRowWindow::ReframeSelection() {
    if (bReframing) return;
    bReframing = true;
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateUObject(this, &ThisClass::FinishLayout));
}

void UMythicRowWindow::FinishLayout() {
    bReframing = false;
    if (!MySizeBox) return;
    if (auto *Label = Cast<UTextBlock>(GetContent())) {
        // AutoWrap can paint a second line without updating a pooled row's measured height.
        const float Width = FMath::FloorToFloat(static_cast<const SMythicRowWindow &>(*MySizeBox).LastSize.X);
        if (Width > 0.f && Width != Label->GetWrapTextAt()) Label->SetWrapTextAt(Width);
        return;
    }
    auto *List = Cast<UListView>(GetContent());
    if (List && !List->GetCachedWidget()) return;
    OnReflow.Broadcast();
    if (!List) return;

    // Slate can restore the previous end offset while recycling the old rows.
    const int32 Index = List->GetIndexForItem(List->GetSelectedItem());
    if (Index == INDEX_NONE) {
        // An unfocused counter can keep an end offset from a different number of columns.
        const auto *Tiles = Cast<UTileView>(List);
        if (!Tiles || Tiles->GetOrientation() != Orient_Vertical || Tiles->GetScrollOffset() <= 0.f) return;
        const int32 Columns = TileColumns(*Tiles);
        List->SetScrollOffset(FMath::RoundToInt(Tiles->GetScrollOffset() / Columns) * Columns);
        return;
    }
    if (Index == 0) List->ScrollToTop();
    else if (Index == List->GetNumItems() - 1) List->ScrollToBottom();
    else List->ScrollIndexIntoView(Index);

    // A resized cell may now represent a different item. Only restore focus if the list still owns it.
    if (List->HasAnyUserFocus() || List->HasFocusedDescendants()) {
        const auto *Selected = List->GetEntryWidgetFromItem(List->GetSelectedItem());
        if (!Selected || (!Selected->HasAnyUserFocus() && !Selected->HasFocusedDescendants())) List->NavigateToIndex(Index);
    }
}

void UMythicRowWindow::FitEntries(float Extent, float Spacing, EOrientation Orientation) {
    if (!MySizeBox) return;
    auto &Box = static_cast<SMythicRowWindow &>(*MySizeBox);
    if (Box.Extent == Extent && Box.Gap == Spacing && Box.Axis == Orientation) return;
    Box.Extent = Extent;
    Box.Axis = Orientation;
    Box.Gap = FMath::Max(0.f, Spacing);
    if (ReservedRows != INDEX_NONE) FitRows(ReservedRows);
    Box.Invalidate(EInvalidateWidgetReason::Layout);
}

void UMythicListEntry::NativeOnListItemObjectSet(UObject *Object) {
    // The pictures and text let the pointer through. Slate needs the whole row for selection and drag.
    SetVisibility(ESlateVisibility::Visible);
    IUserObjectListEntry::NativeOnListItemObjectSet(Object);
    if (const auto *List = Cast<UListView>(GetOwningListView())) {
        if (auto *Window = Cast<UMythicRowWindow>(List->GetParent()); Window && !List->IsA<UTileView>()) {
            if (const auto *Cell = Cast<USizeBox>(GetRootWidget())) {
                if (List->GetOrientation() == Orient_Horizontal) {
                    Window->FitEntries(Cell->GetWidthOverride(), List->GetHorizontalEntrySpacing(), Orient_Horizontal);
                } else {
                    Window->FitEntries(Cell->GetHeightOverride(), List->GetVerticalEntrySpacing(), Orient_Vertical);
                }
            }
        }
    }
    // Designer-authored entry views use a manual source named for their model class.
    if (auto *View = UMVVMSubsystem::GetViewFromUserWidget(this); View && View->GetViewClass() && Object) {
        BoundSource = Object->GetClass()->GetFName();
        View->SetViewModel(BoundSource, TScriptInterface<INotifyFieldValueChanged>(Object));
    }
    ShowSelection(IsListItemSelected());
    Press(false);
}

void UMythicListEntry::NativeOnItemSelectionChanged(bool bSelected) {
    IUserObjectListEntry::NativeOnItemSelectionChanged(bSelected);
    // Slate reports the initial selection again after attaching a recycled row.
    if (bSelected == bShowingSelection) return;
    ShowSelection(bSelected);
    auto *List = GetOwningListView();
    if (bSelected && List && (List->HasAnyUserFocus() || List->HasFocusedDescendants())) {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
    }
}

void UMythicListEntry::ShowHover() {
    if (HoverLight->IsVisible() || IsListItemSelected()) return;
    UMythicUIManagerSubsystem::Transition(HoverLight, ESlateVisibility::HitTestInvisible);
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
}

void UMythicListEntry::NativeOnMouseEnter(const FGeometry &Geometry, const FPointerEvent &Pointer) {
    Super::NativeOnMouseEnter(Geometry, Pointer);
    if (UMythicUIActionRouter::IsPointerMoving(GetOwningLocalPlayer())) ShowHover();
}

FReply UMythicListEntry::NativeOnMouseWheel(const FGeometry &Geometry, const FPointerEvent &Pointer) {
    // The wheel can restore the system cursor without a move over this row.
    const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    if (Input && Input->GetCurrentInputType() == ECommonInputType::MouseAndKeyboard) ShowHover();
    return Super::NativeOnMouseWheel(Geometry, Pointer);
}

FReply UMythicListEntry::NativeOnMouseMove(const FGeometry &Geometry, const FPointerEvent &Pointer) {
    if (!Pointer.GetCursorDelta().IsNearlyZero() && UMythicUIActionRouter::IsPointerMoving(GetOwningLocalPlayer())) ShowHover();
    return Super::NativeOnMouseMove(Geometry, Pointer);
}

void UMythicListEntry::NativeOnMouseLeave(const FPointerEvent &Pointer) {
    Super::NativeOnMouseLeave(Pointer);
    UMythicUIManagerSubsystem::Transition(HoverLight, ESlateVisibility::Collapsed);
    Press(false);
}

void UMythicListEntry::PaintPocket(UImage &SurfaceImage, UPanelWidget &Badges, FLinearColor Color, int32 Marks,
                                   int32 Seed, bool bLoose, bool bOccupied) {
    const auto &Style = FMythicUIStyle::Get();
    const auto Hue = Color / FMath::Max(UE_SMALL_NUMBER, FMath::Max3(Color.R, Color.G, Color.B));
    const auto Dye = FMath::Lerp(Hue, Style.Ink, Style.RarityInkMix).CopyWithNewOpacity(1.f);
    if (auto *Surface = SurfaceImage.GetDynamicMaterial()) {
        const auto *Settings = UMythicUserSettings::Get();
        Surface->SetVectorParameterValue(TEXT("Pigment"), Hue.CopyWithNewOpacity(1.f));
        Surface->SetScalarParameterValue(TEXT("Richness"), float(Marks) / float(EItemRarity::Mythic));
        Surface->SetScalarParameterValue(TEXT("GrainOffset"), float(Seed));
        Surface->SetScalarParameterValue(TEXT("Loose"), bLoose ? 1.f : 0.f);

        Surface->SetScalarParameterValue(TEXT("Equipped"), bLoose && bOccupied ? 1.f : 0.f);
        Surface->SetScalarParameterValue(TEXT("Motion"), Settings && Settings->GetReducedInterfaceMotion() ? 0.f : 1.f);
    }
    for (int32 Index = 0; Index < Badges.GetChildrenCount(); ++Index) {
        auto *Mark = CastChecked<UImage>(Badges.GetChildAt(Index));
        Mark->SetVisibility(Index < Marks ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
        if (Index < Marks) Mark->SetColorAndOpacity(Dye);
    }
}

void UMythicListEntry::ShowSelection(bool bSelected) {
    bShowingSelection = bSelected;
    UMythicUIManagerSubsystem::Transition(HoverLight, ESlateVisibility::Collapsed);
    PaintSelection(bSelected);
}

void UMythicListEntry::PaintSelection(bool bSelected) {
    UMythicUIManagerSubsystem::Transition(SelectionMark,
        bSelected ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicListEntry::Press(bool bPressed) {
    if (auto *Cloth = Cast<UMythicClothImage>(SelectionMark)) Cloth->SetPressed(bPressed);
    if (bPressed) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Press);
}

FReply UMythicListEntry::NativeOnMouseButtonDown(const FGeometry &Geometry, const FPointerEvent &Event) {
    if (Event.GetEffectingButton() == EKeys::LeftMouseButton) Press(true);
    return Super::NativeOnMouseButtonDown(Geometry, Event);
}

FReply UMythicListEntry::NativeOnMouseButtonUp(const FGeometry &Geometry, const FPointerEvent &Event) {
    Press(false);
    return Super::NativeOnMouseButtonUp(Geometry, Event);
}

void UMythicListEntry::NativeOnEntryReleased() {
    Press(false);
    bShowingSelection = false;
    UMythicUIManagerSubsystem::CancelTransition(SelectionMark);
    UMythicUIManagerSubsystem::CancelTransition(HoverLight);
    SelectionMark->SetVisibility(ESlateVisibility::Collapsed);
    HoverLight->SetVisibility(ESlateVisibility::Collapsed);
    if (!BoundSource.IsNone()) {
        if (auto *View = UMVVMSubsystem::GetViewFromUserWidget(this); View && View->GetViewClass()) {
            View->SetViewModel(BoundSource, nullptr);
        }
        BoundSource = NAME_None;
    }
    IUserObjectListEntry::NativeOnEntryReleased();
}
