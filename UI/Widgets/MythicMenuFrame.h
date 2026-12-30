// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/SizeBox.h"
#include "MythicMenuFrame.generated.h"

/** Keeps the reading layers and the live character in the same field on wide displays. */
UCLASS()
class MYTHIC_API UMythicMenuFrame : public USizeBox {
    GENERATED_BODY()

public:
    /** Usable width in UI units after local player subdivision, DPI and the wide-screen limit. */
    static double MeasureWidth(const ULocalPlayer *Player, FVector2D *LocalExtent = nullptr);

    /** Keep peripheral HUD controls near the edges on ultrawide screens. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Layout", meta = (EditCondition = "!bExtendBackdrop"))
    bool bFullWidth = false;

    /** Use only on a background in an overlay inside the reading frame. Buttons stay in the inner frame. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Layout")
    bool bExtendBackdrop = false;

    /** Extend a left menu's shade to the screen edge but keep its fade beside the commands on wide displays. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Layout", meta = (EditCondition = "bExtendBackdrop"))
    bool bAnchorLeft = false;

    virtual void SynchronizeProperties() override;
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;

private:
    void OnViewportResized(class FViewport *Viewport, uint32);
    void FitLocalPlayer();
    FDelegateHandle ResizeHandle;
    FDelegateHandle PreferencesHandle;
};
