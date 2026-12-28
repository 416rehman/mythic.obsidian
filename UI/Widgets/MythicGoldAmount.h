// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CommonUserWidget.h"
#include "MythicGoldAmount.generated.h"

/** The painting and its amount travel together. An empty quote takes no room. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicGoldAmount : public UCommonUserWidget {
    GENERATED_BODY()

public:
    void SetAmount(int32 Amount, bool bAffordable = true, bool bSigned = false);
    void SetPrice(int32 Price, bool bAffordable = true);
    static FText SpokenAmount(const FText &Number);

protected:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UCommonTextBlock> Numeral;
};
