// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/IUserObjectListEntry.h"
#include "UI/Menu/MythicRuneSocketWidget.h"
#include "MythicRunePickerCellWidget.generated.h"

class UCommonButtonBase;
class UCommonTextBlock;
class UImage;
class UTexture2D;
class UWidget;

UENUM(BlueprintType)
enum class EMythicRuneWorn : uint8 {
    None,
    Here,
    Elsewhere,
};

USTRUCT(BlueprintType)
struct FMythicRuneCellState {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadWrite, Category = "Mythic|Runes")
    FText Name;

    UPROPERTY(BlueprintReadWrite, Category = "Mythic|Runes")
    TObjectPtr<UTexture2D> Icon = nullptr;

    /** Category colour; drawn on the socket glow. */
    UPROPERTY(BlueprintReadWrite, Category = "Mythic|Runes")
    FLinearColor Tint = FLinearColor::White;

    UPROPERTY(BlueprintReadWrite, Category = "Mythic|Runes")
    bool bUnlocked = false;

    UPROPERTY(BlueprintReadWrite, Category = "Mythic|Runes")
    EMythicRuneWorn Worn = EMythicRuneWorn::None;

    /** The socket the rune sits in when Worn is Elsewhere. */
    UPROPERTY(BlueprintReadWrite, Category = "Mythic|Runes")
    int32 WornSlot = INDEX_NONE;
};

/** A locked choice keeps its hit so both pointer and controller can read the unlock condition. */
UCLASS()
class MYTHIC_API UMythicRunePickerCellWidget : public UMythicLoadoutChoice, public IUserObjectListEntry {
    GENERATED_BODY()

public:
    void SetCellIndex(int32 InCellIndex) { ChoiceIndex = InCellIndex; }
    int32 GetCellIndex() const { return ChoiceIndex; }

    /** Re-texts the cell. Never toggles enabled. */
    void SetCellState(const FMythicRuneCellState &State);

    void PlayRefuse();

protected:
    virtual void NativeOnInitialized() override;
    void ResetCell();
    virtual void NativeOnListItemObjectSet(UObject *Object) override;
    virtual void NativeOnItemSelectionChanged(bool bSelected) override;
    virtual void NativeOnEntryReleased() override;
    bool bChosen = false;

    /** A diffuse wash under a hovered or pressed choice. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> CellBacking;

    /** The inner socket. Non-interactive; the cell's own hit answers. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UMythicRuneSocketWidget> Socket;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> NameText;

    /** A small mark identifies a power assigned to another position. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> WornMark;

private:
    virtual void RefreshSurface() override;
    EMythicRuneWorn Worn = EMythicRuneWorn::None;
    bool bPressed = false;
};
