// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "MythicBarWidget.generated.h"

class UImage;
class UMaterialInstanceDynamic;
class UMaterialInterface;

UCLASS()
class MYTHIC_API UMythicBarWidget : public UUserWidget {
    GENERATED_BODY()

public:
    /** Accepts a fraction of the full amount. Values outside zero to one are clamped. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Bar")
    void SetPercent(float InPercent);

    UFUNCTION(BlueprintPure, Category = "Mythic|Bar")
    float GetPercent() const { return Percent; }

    void PresentHealth(float Amount, bool bShow, bool bReducedMotion);

protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

    /** The image whose material carries the fill parameter. Optional so a designer can preview the widget empty. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Fill;

    /** Optional liquid fill for a nameplate. Other uses keep the brush on the image. */
    UPROPERTY(EditAnywhere, Category = "Mythic|Bar")
    TObjectPtr<UMaterialInterface> HealthMaterial;

    /** Material input for the amount shown. Zero is empty and one is full. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Bar")
    FName PercentParameter = FName("Percent");

private:
    void PushToMaterial();

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> FillMID;

    float Percent = 0.0f;
    bool bReadingHealth = false;
};
