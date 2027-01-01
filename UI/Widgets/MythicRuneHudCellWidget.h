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
    void SetEntry(const FMythicRuneBadgeEntry &Entry, double Now);
    void UpdateWindow(const FMythicRuneBadgeEntry &Entry, double Now);

    void SetStatus(const FMythicStatusBadgeEntry &Entry);

    void Retire();

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeDestruct() override;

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
    void SetArtwork(const TSoftObjectPtr<UTexture2D> &Texture, const FLinearColor &Tint);
    void ShowMeter(bool bRunning, float Progress);
    void SetTicking(bool bTicking);
    const FLinearColor &TintFor(EMythicRuneHudState State) const;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> RadialMaterial;

    void Reveal();
    void Clear();
    void ShowIcon();
    TSoftObjectPtr<UTexture2D> ShownIcon;
    TSharedPtr<struct FStreamableHandle> PendingIcon;
    bool bPresented = false;
#if WITH_ACCESSIBILITY
    FText LastCondition;
    bool bActiveStatus = false;
#endif
    bool bSweeping = false;
    float ShownProgress = -1.f;
    int32 ShownStacks = INDEX_NONE;
    bool bHasRing = false;
};
