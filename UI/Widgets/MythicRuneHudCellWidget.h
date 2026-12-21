// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "UI/ViewModels/MythicPlayerStatusViewModel.h"
#include "MythicRuneHudCellWidget.generated.h"

class UImage;
class UMaterialInstanceDynamic;
class UTextBlock;

/** A reusable HUD badge for a timed rune or a status with buildup. */
UCLASS()
class MYTHIC_API UMythicRuneHudCellWidget : public UUserWidget {
    GENERATED_BODY()

public:
    void SetEntry(const FMythicRuneBadgeEntry &Entry);

    void SetStatus(const FMythicStatusBadgeEntry &Entry);

    /** Fraction of the ring to fill, from 0 to 1. */
    void SetProgress(float Progress);

    void Clear();

    /** The radial is volatile only while a timer drives it, so Slate stops caching a frame that changes anyway. */
    void SetTicking(bool bTicking);

protected:
    virtual void NativeOnInitialized() override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Icon;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Radial;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> Stacks;

    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD|Colours")
    FLinearColor ReadyTint = FLinearColor::White;

    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD|Colours")
    FLinearColor ActiveTint = FLinearColor::White;

    /** A rune on cooldown recedes rather than vanishes, so the player still knows it is worn. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD|Colours")
    FLinearColor CooldownTint = FLinearColor(0.35f, 0.35f, 0.35f, 1.0f);

private:
    void SetArtwork(const TSoftObjectPtr<UTexture2D> &Texture, const FLinearColor &Tint, bool bShowRing);
    const FLinearColor &TintFor(EMythicRuneHudState State) const;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> RadialMaterial;

    FSoftObjectPath ShownIcon;
    float ShownProgress = -1.f;
    int32 ShownStacks = INDEX_NONE;
    bool bHasRing = false;
};
