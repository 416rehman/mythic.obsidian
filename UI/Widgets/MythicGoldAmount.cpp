// Copyright Stellar Games. All Rights Reserved.

#include "MythicGoldAmount.h"

#include "CommonTextBlock.h"
#include "UI/MythicUIStyle.h"

FText UMythicGoldAmount::SpokenAmount(const FText &Number) {
    return FText::Format(NSLOCTEXT("Mythic", "GoldAmount", "{0} gold"), Number);
}

void UMythicGoldAmount::SetPrice(int32 Price, bool bAffordable) {
    if (Price > 0) SetAmount(Price, bAffordable);
    else SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicGoldAmount::SetAmount(int32 Amount, bool bAffordable, bool bSigned) {
    const auto &Style = FMythicUIStyle::Get();
    FNumberFormattingOptions Format;
    Format.SetAlwaysSign(bSigned);
    const auto Number = FText::AsNumber(Amount, &Format);
    Numeral->SetText(Number);
    Numeral->SetColorAndOpacity(bAffordable ? Style.Caution : Style.Negative);
    SetVisibility(ESlateVisibility::HitTestInvisible);
#if WITH_ACCESSIBILITY
    if (const auto Text = Numeral->GetCachedWidget()) {
        const auto Spoken = SpokenAmount(Number);
        Text->SetAccessibleBehavior(EAccessibleBehavior::Custom, Spoken);
        Text->SetAccessibleBehavior(EAccessibleBehavior::Custom, Spoken, EAccessibleType::Summary);
    }
#endif
}
