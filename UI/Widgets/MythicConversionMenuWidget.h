// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UI/MythicActivatableWidget.h"
#include "MythicConversionMenuWidget.generated.h"

class UCommonButtonBase;
class UConversionStationVM;
class UListView;

UCLASS(Abstract)
class MYTHIC_API UMythicConversionMenuWidget : public UMythicActivatableWidget {
    GENERATED_BODY()

protected:
    UFUNCTION(BlueprintCallable, Category = "Conversion")
    void BindStation(UConversionStationVM *ViewModel);

    virtual void NativeOnDeactivated() override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UCommonButtonBase> CraftButton;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UWidget> FuelGroup;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UListView> IngredientList;

private:
    void UpdateSelection();

    UPROPERTY(Transient)
    TObjectPtr<UConversionStationVM> Station;
};
