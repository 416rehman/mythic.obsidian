// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "Components/Image.h"
#include "GameplayTagContainer.h"
#include "MythicIllustration.generated.h"

/** An item keeps the same painting in a list, a trading offer, a drag and both sides of a comparison. */
UCLASS()
class MYTHIC_API UMythicIllustration : public UImage {
    GENERATED_BODY()

public:
    /** Use the current item's painting if available. Clear the last selection before starting a lazy load. */
    static bool Paint(UImage *Image, const FSoftObjectPath &Definition);
    void SetItem(const class UItemDefinition *Definition);
    /** Leaves the brush unchanged when the stat has no mark. */
    bool SetStat(FGameplayTag Stat);
    void SetIcon(const TSoftObjectPtr<UTexture2D> &Icon);
    virtual void SetBrush(const FSlateBrush &InBrush) override;
    virtual void SetBrushFromTexture(UTexture2D *Texture, bool bMatchSize = false) override;

private:
    bool TryPainting(const FSlateBrush &InBrush, const TSoftObjectPtr<UTexture2D> &Texture);
};
