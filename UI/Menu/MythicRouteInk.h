// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "UI/Widgets/MythicClothImage.h"
#include "MythicRouteInk.generated.h"

/** A brush stroke centred on the same curve as the milestone buttons. */
UCLASS(meta = (DisplayName = "Route ink"))
class MYTHIC_API UMythicRouteInk : public UMythicClothImage {
    GENERATED_BODY()

public:
    bool CanDraw(TConstArrayView<FVector2D> Bends) const;
    void Follow(TConstArrayView<FVector2D> Bends);
    virtual void SynchronizeProperties() override;

    /** Half the width of the ink strip as a fraction of the page height (0 to 1).
     * Widen to fit a broader brush or brighter tip. Narrow to shade fewer pixels on the proficiency page. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Route", meta = (ClampMin = "0", ClampMax = "1"))
    float BrushReach = 0.f;

    /** Straight sections per bend, at least one. More smooths the line on large displays, fewer lowers vertex cost.
     * Each route, including both brush tips, must fit in the UI's 16-bit index range. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Route", meta = (ClampMin = "1"))
    int32 SamplesPerSpan = 0;

protected:
    virtual TSharedRef<SWidget> RebuildWidget() override;

private:
    TArray<FVector2D> Route;
};
