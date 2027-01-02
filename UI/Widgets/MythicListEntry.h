// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "Blueprint/IUserObjectListEntry.h"
#include "CommonUserWidget.h"
#include "Components/SizeBox.h"
#include "MythicListEntry.generated.h"

class UImage;
class UTileView;

/** Fit complete grid rows, strip entries or a wrapped label to the space its parent assigned. */
UCLASS()
class MYTHIC_API UMythicRowWindow : public USizeBox {
    GENERATED_BODY()

public:
    static int32 TileColumns(const UTileView &Tiles);
    void FitEntries(float Extent, float Spacing, EOrientation Orientation);
    void ReframeSelection();
    void FitRows(int32 ResultCount);
    FSimpleMulticastDelegate OnReflow;

protected:
    virtual TSharedRef<SWidget> RebuildWidget() override;

private:
    void FinishLayout();
    bool bReframing = false;
    int32 ReservedRows = INDEX_NONE;
};

/** A variable-height line fades at the clipping edge of its scroll box. */
UCLASS()
class MYTHIC_API UMythicScrollRow : public USizeBox {
    GENERATED_BODY()

public:
    /** Do not bring a heading into view until its first row is readable. */
    void KeepWithNext(UWidget *FirstRow, float Spacing = 0.f);

protected:
    virtual TSharedRef<SWidget> RebuildWidget() override;

private:
    TWeakObjectPtr<UWidget> FollowingRow;
    float RowGap = 0.f;
};

/** Recycled rows share pointer and selection states. The containing list owns navigation and activation. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicListEntry : public UCommonUserWidget, public IUserObjectListEntry {
    GENERATED_BODY()

public:
    static void PaintPocket(UImage &SurfaceImage, UPanelWidget &Badges, FLinearColor Color, int32 Marks,
                            int32 Seed, bool bLoose = false, bool bOccupied = true);

protected:
    virtual void NativeOnListItemObjectSet(UObject *Object) override;
    virtual void NativeOnItemSelectionChanged(bool bSelected) override;
    virtual void NativeOnMouseEnter(const FGeometry &Geometry, const FPointerEvent &Pointer) override;
    virtual FReply NativeOnMouseWheel(const FGeometry &Geometry, const FPointerEvent &Pointer) override;
    virtual FReply NativeOnMouseMove(const FGeometry &Geometry, const FPointerEvent &Pointer) override;
    virtual void NativeOnMouseLeave(const FPointerEvent &Pointer) override;
    virtual FReply NativeOnMouseButtonDown(const FGeometry &Geometry, const FPointerEvent &Event) override;
    virtual FReply NativeOnMouseButtonUp(const FGeometry &Geometry, const FPointerEvent &Event) override;
    virtual void NativeOnEntryReleased() override;
    void Press(bool bPressed);
    virtual void PaintSelection(bool bSelected);

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> SelectionMark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> HoverLight;

private:
    void ShowSelection(bool bSelected);
    void ShowHover();
    FName BoundSource;
    bool bShowingSelection = false;
};
