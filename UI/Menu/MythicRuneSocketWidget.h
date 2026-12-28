// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Styling/SlateBrush.h"
#include "MythicRuneSocketWidget.generated.h"

class UCommonButtonBase;
class UImage;
class UTexture2D;
class UWidget;
class UWidgetAnimation;

UENUM(BlueprintType)
enum class EMythicRuneSocketState : uint8 {
    Sealed,
    Empty,
    Filled,
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMythicOnRuneSocketIndex, int32, SlotIndex);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FMythicOnRuneSocketFlag, int32, SlotIndex, bool, bOn);

/** Pointer motion and navigation share a single target for the mark, the reading and confirmation. */
UCLASS(Abstract)
class MYTHIC_API UMythicLoadoutChoice : public UUserWidget {
    GENERATED_BODY()

public:
    enum class EAim : uint8 { None, Pointer, Navigation };

    UWidget *GetFocusWidget() const;
    bool IsPointedAt() const { return Aim != EAim::None; }
    void FocusUnderPointer();
    TDelegate<bool(UMythicLoadoutChoice *)> DeferPointer;

    UPROPERTY(BlueprintAssignable, Category = "Mythic|Runes")
    FMythicOnRuneSocketIndex OnPressed;

    UPROPERTY(BlueprintAssignable, Category = "Mythic|Runes")
    FMythicOnRuneSocketFlag OnFocusChanged;

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnMouseEnter(const FGeometry &Geometry, const FPointerEvent &Event) override;
    virtual FReply NativeOnMouseMove(const FGeometry &Geometry, const FPointerEvent &Event) override;
    virtual void RefreshSurface() PURE_VIRTUAL(UMythicLoadoutChoice::RefreshSurface, );

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonButtonBase> Hit;

    int32 ChoiceIndex = INDEX_NONE;
    EAim Aim = EAim::None;
    bool bInteractive = true;

private:
    void FollowPointer();
    void SetAim(EAim Source);
    bool bTakingPointerFocus = false;
};

/** Shared by the loadout, picker, socket strip and detail view. */
UCLASS()
class MYTHIC_API UMythicRuneSocketWidget : public UMythicLoadoutChoice {
    GENERATED_BODY()

public:
    void SetSlotIndex(int32 InSlotIndex) { ChoiceIndex = InSlotIndex; }
    void BindAbilityKey();
    int32 GetSlotIndex() const { return ChoiceIndex; }

    /** Keep the designed print size while its texture streams. */
    void SetState(EMythicRuneSocketState State, UTexture2D *Icon, FLinearColor Tint);

    void SetMark(EMythicRuneSocketState State, const FSlateBrush *Artwork, FLinearColor Tint);
    void PresentBinding(bool bUnlocked, const UObject *Definition, UTexture2D *Texture, FLinearColor Tint, bool bRespond);

    /** Selection remains visible when focus moves. */
    void SetSelected(bool bSelected);

    /** Collapses the hit so an inner socket in a grid cell never competes with the cell's own button. */
    void SetInteractive(bool bInteractive);

    /** The enclosing Common Button takes input and passes hover to its mark. */
    void SetCellFeedback(EAim Source, bool bDown, bool bChosen);

    void ResetFeedback();
    void PlayLand();
    void PlayUnland();
    void PlayRefuse();
    void PlayUnseal();

    FSlateBrush PreviewBrush() const;

    EMythicRuneSocketState GetState() const { return CurrentState; }

    /** Right-click on the socket. */
    UPROPERTY(BlueprintAssignable, Category = "Mythic|Runes")
    FMythicOnRuneSocketIndex OnAltPressed;

protected:
    virtual void NativeOnInitialized() override;
    virtual FReply NativeOnMouseButtonDown(const FGeometry &InGeometry, const FPointerEvent &InMouseEvent) override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UImage> Well;

    /** The painted rune icon. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Mark;

    /** Lock drawn over a sealed socket or a locked rune. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Seal;

    /** Keep the setting behind a gemstone. An engraved rune already carries its stone in the art. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes")
    bool bFrameArtwork = false;

    /** A small corner lock lets the player recognise the art of a skill they can preview. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> LockedMark;

    /** Lit while the hit has focus and for the length of Unseal. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> FocusRing;

    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UImage> Glow;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<class UMythicControlGlyph> MappedKey;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> KeyShelf;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> RaisedArt;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> PressedArt;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> ImpactArt;

    /** The illustration and its lighting move independently of the input target and its key. */
    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> RaiseMark;

    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> PressMark;

    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> Land;

    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> Unland;

    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> Refuse;

    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> Unseal;

    /** Tone of a sealed socket behind the lock. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SealedMarkDim = 0.35f;

private:
    void Play(UWidgetAnimation *Anim);
    virtual void RefreshSurface() override;
    void SetPressure(bool bDown);
    void Pose(UWidgetAnimation *Animation, bool bActive);
    void LightPrint(class UMaterialInstanceDynamic &Ink) const;
    bool bRaised = false;
    bool bPressed = false;
    bool bLit = false;

    FLinearColor CategoryTint = FLinearColor::White;

    UFUNCTION()
    void HandleAnimationFinished();

    EMythicRuneSocketState CurrentState = EMythicRuneSocketState::Empty;
    bool bSelected = false;
    FSoftObjectPath LastBinding;

};
