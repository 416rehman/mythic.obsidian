// Copyright Stellar Games. All Rights Reserved.

#include "MythicCompassWidget.h"
#include "UI/MythicSignalPalette.h"

#include "CommonTextBlock.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Engine/LocalPlayer.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "TimerManager.h"
#include "UI/MythicHUDLayout.h"
#include "UI/MythicUIStyle.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/WarMap/MythicCompass.h"
#include "UI/WarMap/MythicWarMapSubsystem.h"
#include "World/Feedback/MythicRegionTrackerComponent.h"


namespace {
void PlaceCompassMark(UWidget *Mark, float X, float Alpha) {
    if (Alpha > 0.0f) {
        Mark->SetRenderTranslation(FVector2D(X, 0.0f));
        Mark->SetRenderOpacity(Alpha);
        Mark->SetVisibility(ESlateVisibility::HitTestInvisible);
    }
    else {
        Mark->SetVisibility(ESlateVisibility::Collapsed);
    }
}
}


void UMythicCompassWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    MarkPool.ReleaseAllSlateResources();
}

void UMythicCompassWidget::NativeConstruct() {
    Super::NativeConstruct();
    ScaleMaterial = Plate->GetDynamicMaterial();
    if (ScaleMaterial) {
        ScaleMaterial->SetScalarParameterValue(FMythicUIStyle::Get().CompassArcParameter, HalfArcDegrees);
    }
    BuildPools();
    RegionBindAttempts = 0;
    bRevealed = false;
    LastPrintedBearing = MIN_int32;
    if (auto *Settings = UMythicUserSettings::Get()) {
        Settings->OnInterfaceChanged.AddUObject(this, &ThisClass::ApplyPreferences);
    }
    ApplyPreferences();
    auto *Layout = GetTypedOuter<UMythicHUDLayout>();
    if (Layout) Layout->OnHUDRevealChanged.AddUObject(this, &ThisClass::HandleRevealChanged);
    HandleRevealChanged(Layout && Layout->IsHUDRevealed());

    if (UMythicWarMapSubsystem *WarMap = GetWarMap()) {
        if (!bBoundToWarMap) {
            WarMap->OnWarMapChanged.AddDynamic(this, &UMythicCompassWidget::HandleWarMapChanged);
            bBoundToWarMap = true;
        }
    }
    RefreshMarkers();
    BindRegionTracker();
}

void UMythicCompassWidget::NativeDestruct() {
    if (bBoundToWarMap) {
        if (UMythicWarMapSubsystem *WarMap = GetWarMap()) {
            WarMap->OnWarMapChanged.RemoveDynamic(this, &UMythicCompassWidget::HandleWarMapChanged);
        }
        bBoundToWarMap = false;
    }
    if (const UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(RegionBindTimer);
    }
    if (UMythicRegionTrackerComponent *Tracker = RegionTracker.Get()) {
        Tracker->OnRegionDangerChanged.RemoveDynamic(this, &UMythicCompassWidget::HandleRegionChanged);
    }
    if (auto *Layout = GetTypedOuter<UMythicHUDLayout>()) {
        Layout->OnHUDRevealChanged.RemoveAll(this);
    }
    if (auto *Settings = UMythicUserSettings::Get()) {
        Settings->OnInterfaceChanged.RemoveAll(this);
    }
    Super::NativeDestruct();
}

void UMythicCompassWidget::HandleWarMapChanged() {
    RefreshMarkers();
}

void UMythicCompassWidget::BindRegionTracker() {
    constexpr int32 MaxRegionBindAttempts = 20;

    const APlayerController *PC = GetOwningPlayer();
    const APlayerState *PS = PC ? PC->PlayerState : nullptr;
    UMythicRegionTrackerComponent *Tracker = PS ? PS->FindComponentByClass<UMythicRegionTrackerComponent>() : nullptr;
    if (!Tracker) {
        // The component reaches the client after the PlayerState replicates; the widget can construct first.
        if (UWorld *World = GetWorld(); World && ++RegionBindAttempts <= MaxRegionBindAttempts) {
            World->GetTimerManager().SetTimer(RegionBindTimer, FTimerDelegate::CreateWeakLambda(this, [this]() {
                BindRegionTracker();
            }), 0.25f, false);
        }
        return;
    }

    RegionTracker = Tracker;
    Tracker->OnRegionDangerChanged.AddDynamic(this, &UMythicCompassWidget::HandleRegionChanged);
    // The initial replication never broadcasts, so the first readout must be pulled, not pushed.
    ApplyRegion(Tracker->GetCurrentRegionName(), Tracker->GetCurrentDangerTier());
}

void UMythicCompassWidget::ApplyRegion(const FText &Region, EMythicDangerTier Tier) const {
    const FSlateColor Ink(DangerColourForTier(Tier));
    for (auto *Letter : {North.Get(), East.Get(), South.Get(), West.Get()}) {
        Letter->SetColorAndOpacity(Ink);
    }
    Txt_Region->SetText(Region);
    Txt_Region->SetColorAndOpacity(Ink);
}

FLinearColor UMythicCompassWidget::DangerColourForTier(EMythicDangerTier Tier) const {
    for (const FMythicCompassDangerStyle &Style : DangerStyles) {
        if (Style.Tier == Tier) {
            return Tier >= EMythicDangerTier::Moderate
                ? FMythicSignalPalette::Signal(EMythicSignalRole::Danger, Style.Colour) : Style.Colour;
        }
    }
    return FLinearColor::White;
}

void UMythicCompassWidget::HandleRegionChanged(FText Region, EMythicDangerTier Tier) {
    ApplyRegion(Region, Tier);
}

UMythicWarMapSubsystem *UMythicCompassWidget::GetWarMap() const {
    const ULocalPlayer *LP = GetOwningLocalPlayer();
    return LP ? LP->GetSubsystem<UMythicWarMapSubsystem>() : nullptr;
}

void UMythicCompassMark::SetSymbol(const FMythicCompassKindStyle &Style) {
    Glyph->SetBrushFromMaterial(Style.Symbol);
    Glyph->SetDesiredSizeOverride(FVector2D(Style.Size));
}

void UMythicCompassWidget::BuildPools() {
    if (bPoolsBuilt) {
        return;
    }
    if (!ensure(MarkClass)) return;
    bPoolsBuilt = true;
    const float Axis = ScaleMaterial ? ScaleMaterial->K2_GetScalarParameterValue(FMythicUIStyle::Get().CompassLaneParameter) : 0.5f;
    for (const FMythicCompassKindStyle &Style : KindStyles) {
        if (!Style.Symbol) {
            continue;
        }
        for (int32 Index = 0; Index < Style.Capacity; ++Index) {
            auto *Mark = MarkPool.GetOrCreateInstance<UMythicCompassMark>(MarkClass);
            Mark->SetSymbol(Style);
            Mark->SetVisibility(ESlateVisibility::Collapsed);
            UCanvasPanelSlot *SlotOnStrip = Strip->AddChildToCanvas(Mark);
            SlotOnStrip->SetAnchors(FAnchors(0.0f, Axis));
            SlotOnStrip->SetAlignment(FVector2D(0.5f, 0.5f));
            SlotOnStrip->SetPosition(FVector2D::ZeroVector);
            SlotOnStrip->SetAutoSize(true);
            MarkerPool.Add(Mark);
        }
    }
}

void UMythicCompassWidget::RefreshMarkers() {
    bMarkersChanged = true;
    WorldMarkers.Reset();
    SinceMarkerRefresh = 0.0f;

    UMythicWarMapSubsystem *WarMap = GetWarMap();
    if (!WarMap) {
        return;
    }

    FVector Here = FVector::ZeroVector;
    if (const APlayerController *PC = GetOwningPlayer()) {
        if (const APawn *Pawn = PC->GetPawn()) {
            Here = Pawn->GetActorLocation();
        }
    }

    TArray<FMythicWarMapMarker> Markers;
    WarMap->GetMarkers(Markers);

    const float MaxDistSq = MaxMarkerDistanceCm > 0.0f ? MaxMarkerDistanceCm * MaxMarkerDistanceCm : TNumericLimits<float>::Max();
    WorldMarkers.Reserve(Markers.Num());
    for (const FMythicWarMapMarker &M : Markers) {
        const int32 StyleIndex = KindStyles.IndexOfByPredicate([&M](const FMythicCompassKindStyle &Style) {
            return Style.Kind == M.Kind;
        });
        if (StyleIndex == INDEX_NONE || !KindStyles[StyleIndex].Symbol || KindStyles[StyleIndex].Capacity <= 0) {
            continue;
        }
        FVector2D WorldXY;
        if (!WarMap->GetMarkerWorldXY(M, WorldXY)) {
            continue;
        }
        const float DistSq = FVector2D::DistSquared(FVector2D(Here.X, Here.Y), WorldXY);
        if (DistSq > MaxDistSq) {
            continue;
        }
        WorldMarkers.Add({WorldXY, StyleIndex, FMath::Sqrt(DistSq)});
    }
    WorldMarkers.Sort([](const FMythicCompassMarker &A, const FMythicCompassMarker &B) {
        return A.StyleIndex != B.StyleIndex ? A.StyleIndex < B.StyleIndex : A.DistanceCm < B.DistanceCm;
    });
}

void UMythicCompassWidget::UpdateStrip(const FVector &ViewLocation, float ViewYaw, float Width) {
    const float Heading = FMythicCompass::HeadingDegrees(ViewYaw);
    if (bShowLabels) UpdateBearing(Heading);
    if (ScaleMaterial) {
        ScaleMaterial->SetScalarParameterValue(FMythicUIStyle::Get().CompassYawParameter, Heading);
    }
    const auto Opacity = [this, Width](float X) {
        const float FromEdge = FMath::Min(X, Width - X);
        return EndFade > 0.0f ? FMath::SmoothStep(0.0f, Width * EndFade, FromEdge) : float(FromEdge >= 0.0f);
    };

    UCommonTextBlock *Letters[] = {North, East, South, West};
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Letters); ++Index) {
        const float Bearing = FMath::UnwindDegrees(Index * (360.f / UE_ARRAY_COUNT(Letters)) - Heading);
        const float X = FMythicCompass::CompassStripX(Bearing, HalfArcDegrees, Width);
        PlaceCompassMark(Letters[Index], X, Opacity(X));
    }

    if (MarkerPool.IsEmpty()) return;

    // Do not let hidden neighbours spend a slot. A dense town can otherwise swallow the next road.
    struct FPlacedMark {
        float X;
        float Radius;
    };
    TArray<FPlacedMark, TInlineAllocator<32>> Placed;
    int32 PoolIndex = 0;
    int32 Candidate = 0;
    for (int32 Kind = 0; Kind < KindStyles.Num(); ++Kind) {
        const FMythicCompassKindStyle &Style = KindStyles[Kind];
        if (!Style.Symbol || Style.Capacity <= 0) {
            continue;
        }
        const int32 PoolEnd = PoolIndex + Style.Capacity;
        const float Radius = Style.Size * 0.5f;
        for (; Candidate < WorldMarkers.Num() && WorldMarkers[Candidate].StyleIndex == Kind; ++Candidate) {
            if (PoolIndex >= PoolEnd) {
                continue;
            }
            const FMythicCompassMarker &Entry = WorldMarkers[Candidate];
            const FVector Target(Entry.WorldXY.X, Entry.WorldXY.Y, ViewLocation.Z);
            const float Bearing = FMythicCompass::CompassBearingDegrees(ViewYaw, ViewLocation, Target);
            const float X = FMythicCompass::CompassStripX(Bearing, HalfArcDegrees, Width);
            float Alpha = Opacity(X);
            if (Alpha <= 0.0f) {
                continue;
            }
            for (const FPlacedMark &Other : Placed) {
                const float Gap = FMath::Abs(X - Other.X) - Other.Radius - Radius;
                Alpha *= MarkerGap > 0.0f ? FMath::SmoothStep(0.0f, MarkerGap, Gap) : float(Gap >= 0.0f);
                if (Alpha <= 0.0f) {
                    break;
                }
            }
            if (Style.Kind != EMythicWarMapMarkerKind::Objective && MaxMarkerDistanceCm > 0.0f) {
                Alpha *= 1.0f - DistanceFade * (Entry.DistanceCm / MaxMarkerDistanceCm);
            }
            if (Alpha > 0.0f) {
                PlaceCompassMark(MarkerPool[PoolIndex++], X, Alpha);
                Placed.Add({X, Radius});
            }
        }
        while (PoolIndex < PoolEnd) {
            MarkerPool[PoolIndex++]->SetVisibility(ESlateVisibility::Collapsed);
        }
    }
}

void UMythicCompassWidget::ApplyPreferences() {
    if (const auto *Tracker = RegionTracker.Get()) {
        ApplyRegion(Tracker->GetCurrentRegionName(), Tracker->GetCurrentDangerTier());
    }
    const auto *Settings = UMythicUserSettings::Get();
    if (ScaleMaterial && Settings) {
        ScaleMaterial->SetScalarParameterValue(FMythicUIStyle::Get().ClothMotionParameter,
            Settings->GetReducedInterfaceMotion() ? 1.f : 0.f);
    }
}

void UMythicCompassWidget::HandleRevealChanged(bool bShow) {
    const auto *Settings = UMythicUserSettings::Get();
    const auto Mode = Settings ? Settings->HUDMode(EMythicHUDGroup::Compass) : EMythicHUDMode::Contextual;
    bShow = Mode == EMythicHUDMode::Always || (bShow && Mode != EMythicHUDMode::Off);
    if (ScaleMaterial && bShow && !bRevealed) {
        ScaleMaterial->SetScalarParameterValue(FMythicUIStyle::Get().ClothFocusParameter, float(FPlatformTime::Seconds() - GStartTime));
    }
    bRevealed = bShow;
    bShowLabels = bShow && Settings && Settings->GetNavigationLabels();
    const auto LabelVisibility = bShowLabels ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
    Txt_Bearing->SetVisibility(LabelVisibility);
    Txt_Region->SetVisibility(LabelVisibility);
    if (bShowLabels && LastStripYaw != MAX_flt) UpdateBearing(FMythicCompass::HeadingDegrees(LastStripYaw));
}

void UMythicCompassWidget::UpdateBearing(float Heading) {
    const int32 Degrees = FMath::RoundToInt(Heading) % 360;
    if (Degrees != LastPrintedBearing) {
        LastPrintedBearing = Degrees;
        FNumberFormattingOptions Digits;
        Digits.SetMinimumIntegralDigits(3);
        Digits.SetUseGrouping(false);
        Txt_Bearing->SetText(FText::Format(NSLOCTEXT("MythicCompass", "Bearing", "{0}°"), FText::AsNumber(Degrees, &Digits)));
    }
}

void UMythicCompassWidget::NativeTick(const FGeometry &MyGeometry, float InDeltaTime) {
    Super::NativeTick(MyGeometry, InDeltaTime);
    const APlayerController *PC = GetOwningPlayer();
    if (!PC || !PC->GetPawn() || !Strip) {
        return;
    }
    SinceMarkerRefresh += InDeltaTime;
    if (SinceMarkerRefresh >= MarkerRefreshSeconds) {
        RefreshMarkers();
    }
    const float Width = Strip->GetCachedGeometry().GetLocalSize().X;
    if (Width <= 0.0f) {
        return;
    }
    FVector Camera;
    FRotator ViewRotation;
    PC->GetPlayerViewPoint(Camera, ViewRotation);
    const float Yaw = ViewRotation.Yaw;
    // A shoulder change must not move a nearby destination to the other side of the compass.
    const FVector ViewLocation = PC->GetPawn()->GetActorLocation();
    if (bMarkersChanged || !FMath::IsNearlyEqual(Width, LastStripWidth) ||
        !FMath::IsNearlyEqual(Yaw, LastStripYaw) || !ViewLocation.Equals(LastStripViewLocation)) {
        bMarkersChanged = false;
        LastStripWidth = Width;
        LastStripYaw = Yaw;
        LastStripViewLocation = ViewLocation;
        UpdateStrip(ViewLocation, Yaw, Width);
    }
}
