#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "ConsumableEffectFragment.h"
#include "MythicEffectBlueprintLibrary.generated.h"

class UMythicCombatComponent;

UCLASS()
class MYTHIC_API UMythicEffectBlueprintLibrary : public UBlueprintFunctionLibrary {
    GENERATED_BODY()

public:
    // Generate rich text for the full effect. The character is not read: the item details widget still passes one.
    UFUNCTION(BlueprintPure, Category = "Mythic|Effect", meta = (DisplayName = "Get Rich Text (Full Effect)", HidePin = "ASC"))
    static FText GetEffectRichText(const FMythicEffectDisplayData &Data, const UMythicCombatComponent *ASC = nullptr);

    // Generate rich text for a single modifier
    UFUNCTION(BlueprintPure, Category = "Mythic|Effect", meta = (DisplayName = "Get Rich Text (Modifier)"))
    static FText GetModifierRichText(const FMythicEffectModifierDisplayData &Data);

    // Generate rich text for duration
    UFUNCTION(BlueprintPure, Category = "Mythic|Effect", meta = (DisplayName = "Get Rich Text (Duration)"))
    static FText GetDurationRichText(const FMythicEffectDurationDisplayData &Data);

    // Generate rich text for stacking
    UFUNCTION(BlueprintPure, Category = "Mythic|Effect", meta = (DisplayName = "Get Rich Text (Stacking)"))
    static FText GetStackingRichText(const FMythicEffectStackingDisplayData &Data);
};
