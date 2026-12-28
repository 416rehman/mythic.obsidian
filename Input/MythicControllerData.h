#pragma once

#include "CommonInputBaseTypes.h"
#include "MythicControllerData.generated.h"

/** Common Input selects one controller family for both the artwork and the spoken name of a key. */
UCLASS(Abstract, Blueprintable)
class MYTHIC_API UMythicControllerData : public UCommonInputBaseControllerData {
    GENERATED_BODY()

public:
    /** Short, localizable names for the keys in this controller's brush set. Used in binding help and chord text. */
    UPROPERTY(EditDefaultsOnly, Category = "Display")
    TMap<FKey, FText> KeyLabels;

    static FText DescribeKey(FKey Key, FName Gamepad);
};
