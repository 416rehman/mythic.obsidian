// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "Components/Image.h"
#include "MythicClothImage.generated.h"

/** The brush, anchoring and dimensions are authored in the Widget Blueprint. Only the fibres move. */
UCLASS()
class MYTHIC_API UMythicClothImage : public UImage {
    GENERATED_BODY()

public:
    virtual void SynchronizeProperties() override;
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual void SetVisibility(ESlateVisibility InVisibility) override;

    /** Enable only on selection marks. Players can change the ribbon independently of faction and background colours. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cloth")
    bool bUsesFocusDye = false;

    void SetPressed(bool bPressed);

    UFUNCTION(BlueprintCallable, Category = "Mythic|Cloth")
    void Reveal();

private:
    void ApplyMotionPreference();
    void StopWind();

    TWeakObjectPtr<class UMaterialInstanceDynamic> WindBrush;

    TWeakObjectPtr<class UMythicUserSettings> Preferences;
};
