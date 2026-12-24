// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "MythicBarWidget.generated.h"

class UImage;
class UMaterialInstanceDynamic;

UCLASS()
class MYTHIC_API UMythicBarWidget : public UUserWidget {
    GENERATED_BODY()

public:
    /** Set the fill directly. Clamped to 0-1. Cheap enough to call as often as you like. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Bar")
    void SetPercent(float InPercent);

    UFUNCTION(BlueprintPure, Category = "Mythic|Bar")
    float GetPercent() const { return Percent; }

protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

    /** The image whose material carries the fill parameter. Optional so a designer can preview the widget empty. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Fill;

    /** Scalar parameter to write. "Percent" matches M_UI_BarHand, which the vitals bars already use. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Bar")
    FName PercentParameter = FName("Percent");

private:
    void PushToMaterial();

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> FillMID;

    float Percent = 0.0f;
};
