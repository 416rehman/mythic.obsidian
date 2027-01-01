// Copyright Stellar Games. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "UI/WarMap/MythicWarMapTypes.h"
#include "World/LivingWorld/Territory/MythicDanger.h"
#include "Blueprint/UserWidgetPool.h"
#include "MythicCompassWidget.generated.h"

class UCanvasPanel;
class UCommonTextBlock;
class UImage;
class UMaterialInterface;
class UMythicRegionTrackerComponent;
class UMythicWarMapSubsystem;

USTRUCT(BlueprintType)
struct FMythicCompassDangerStyle {
    GENERATED_BODY()

    UPROPERTY(EditDefaultsOnly, Category = "Compass")
    EMythicDangerTier Tier = EMythicDangerTier::Safe;

    UPROPERTY(EditDefaultsOnly, Category = "Compass")
    FLinearColor Colour = FLinearColor::White;
};

USTRUCT(BlueprintType)
struct FMythicCompassKindStyle {
    GENERATED_BODY()

    /** Each discovered place or destination uses its first matching style. */
    UPROPERTY(EditDefaultsOnly, Category = "Compass")
    EMythicWarMapMarkerKind Kind = EMythicWarMapMarkerKind::Settlement;

    /** Use a UI material with its own distinct silhouette. Empty hides this kind from the HUD. */
    UPROPERTY(EditDefaultsOnly, Category = "Compass")
    TObjectPtr<UMaterialInterface> Symbol;

    /** Width and height in layout units. Larger marks are easier to spot and leave less room for neighbours. */
    UPROPERTY(EditDefaultsOnly, Category = "Compass", meta = (ClampMin = "2.0"))
    float Size = 12.0f;

    /** Maximum simultaneous marks of this kind on the compass. Raise for denser navigation, zero hides this kind. */
    UPROPERTY(EditDefaultsOnly, Category = "Compass", meta = (ClampMin = "0"))
    int32 Capacity = 1;
};

/** One sign, place or quest on the local player's strip. */
UCLASS(Abstract)
class MYTHIC_API UMythicCompassMark : public UUserWidget {
    GENERATED_BODY()

public:
    void SetSymbol(const FMythicCompassKindStyle &Style);

private:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Glyph;
};

UCLASS()
class MYTHIC_API UMythicCompassWidget : public UUserWidget {
    GENERATED_BODY()

public:
    /** Re-read the marker list. Cheap enough to call on any world event; it never touches the widget tree. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|HUD")
    void RefreshMarkers();

protected:
    void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    virtual void NativeTick(const FGeometry &MyGeometry, float InDeltaTime) override;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UImage> Plate;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCanvasPanel> Strip;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> North;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> East;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> South;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> West;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> Txt_Region;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> Txt_Bearing;

    /** How much of the world the strip spans, in degrees either side of centre. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Compass", meta = (ClampMin = "10.0", ClampMax = "180.0"))
    float HalfArcDegrees = 60.0f;

    /** At zero show all known destinations. Raising this range in centimetres admits more distant places. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Compass", meta = (ClampMin = "0.0"))
    float MaxMarkerDistanceCm = 250000.0f;

    /** Seconds between marker re-gathers. The war map's own broadcast refreshes sooner when something really moves. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Compass", meta = (ClampMin = "0.1"))
    float MarkerRefreshSeconds = 2.0f;

    /** Put the most useful kinds first. Closer places of the same kind win a crowded bearing. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Compass")
    TArray<FMythicCompassKindStyle> KindStyles;

    /** Tint the cardinal letters and optional place name with the local danger tier. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Compass")
    TArray<FMythicCompassDangerStyle> DangerStyles;

    /** Edge taper as a fraction of the compass width. Higher values fade destinations closer to centre. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Compass", meta = (ClampMin = "0.0", ClampMax = "0.5"))
    float EndFade = 0.16f;

    /** Extra space between adjacent pips in layout units. Increase it to separate crowded destinations. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Compass", meta = (ClampMin = "0.0"))
    float MarkerGap = 4.0f;

    /** Maximum opacity lost at the range limit, from zero to one. Objectives stay at full strength. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Compass", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float DistanceFade = 0.35f;

private:
    UPROPERTY(Transient) FUserWidgetPool MarkPool{*this};

    void BuildPools();
    void UpdateStrip(const FVector &ViewLocation, float ViewYaw, float Width);
    void HandleRevealChanged(bool bShow);
    void ApplyPreferences();
    void UpdateBearing(float Heading);

    UMythicWarMapSubsystem *GetWarMap() const;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicCompassMark>> MarkerPool;

    /** Pooled once per simultaneous place. The kind supplies the glyph and its square footprint. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Compass")
    TSubclassOf<UMythicCompassMark> MarkClass;

    struct FMythicCompassMarker {
        FVector2D WorldXY = FVector2D::ZeroVector;
        int32 StyleIndex = INDEX_NONE;
        float DistanceCm = 0.0f;
    };

    TArray<FMythicCompassMarker> WorldMarkers;

    UPROPERTY(Transient)
    TObjectPtr<class UMaterialInstanceDynamic> ScaleMaterial;

    void BindRegionTracker();

    void ApplyRegion(const FText &Region, EMythicDangerTier Tier) const;

    FLinearColor DangerColourForTier(EMythicDangerTier Tier) const;

    UPROPERTY(Transient)
    TWeakObjectPtr<UMythicRegionTrackerComponent> RegionTracker;

    FTimerHandle RegionBindTimer;
    int32 RegionBindAttempts = 0;

    float SinceMarkerRefresh = 0.0f;
    float LastStripWidth = 0.0f;
    float LastStripYaw = MAX_flt;
    FVector LastStripViewLocation = FVector(MAX_flt);
    bool bMarkersChanged = true;
    bool bPoolsBuilt = false;
    bool bBoundToWarMap = false;
    bool bRevealed = false;
    bool bShowLabels = false;

    int32 LastPrintedBearing = MIN_int32;

    UFUNCTION()
    void HandleWarMapChanged();

    UFUNCTION()
    void HandleRegionChanged(FText Region, EMythicDangerTier Tier);
};
