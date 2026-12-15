// Copyright Stellar Games. All Rights Reserved.

#include "MythicConversionMenuWidget.h"

#include "CommonButtonBase.h"
#include "Components/ListView.h"
#include "Itemization/Conversion/ViewModels/ConversionViewModels.h"

void UMythicConversionMenuWidget::BindStation(UConversionStationVM *ViewModel) {
    Station = ViewModel;
    if (Station) {
        Station->OnSelectionChanged.BindUObject(this, &ThisClass::UpdateSelection);
        UpdateSelection();
    }
}

void UMythicConversionMenuWidget::UpdateSelection() {
    FuelGroup->SetVisibility(Station->GetUsesFuel() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    const auto *Selected = Station->GetRecipes().FindByPredicate([this](const auto &Recipe) {
        return Recipe->GetRecipeId() == Station->GetSelectedRecipeId();
    });
    CraftButton->SetIsEnabled(Selected && (*Selected)->GetCanCraft());
    if (!Selected || (*Selected)->GetIngredients().IsEmpty()) {
        IngredientList->ClearListItems();
    } else if (IngredientList->GetItemAt(0) != (*Selected)->GetIngredients()[0]) {
        IngredientList->SetListItems((*Selected)->GetIngredients());
    }
}

void UMythicConversionMenuWidget::NativeOnDeactivated() {
    if (Station) {
        Station->Close();
        Station = nullptr;
    }
    Super::NativeOnDeactivated();
}
