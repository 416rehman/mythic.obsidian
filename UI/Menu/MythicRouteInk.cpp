// Copyright Stellar Games. All Rights Reserved.

#include "UI/Menu/MythicRouteInk.h"

#include "Algo/Compare.h"
#include "Rendering/DrawElements.h"
#include "UI/Menu/MythicProficiencyPageWidget.h"
#include "Widgets/Images/SImage.h"

namespace {
class SRouteInk : public SImage {
public:
    void Follow(TConstArrayView<FVector2D> Points, float Reach, int32 Steps) {
        if (BrushReach == Reach && SamplesPerSpan == Steps && Algo::Compare(Bends, Points)) return;
        BrushReach = Reach;
        SamplesPerSpan = Steps;
        Bends = Points;
        Extent = FVector2f::ZeroVector;
        Invalidate(EInvalidateWidgetReason::Paint);
    }

    virtual int32 OnPaint(const FPaintArgs &Args, const FGeometry &Geometry, const FSlateRect &Clip,
                          FSlateWindowElementList &Elements, int32 Layer, const FWidgetStyle &Style, bool bParentEnabled) const override {
        const FSlateBrush *Brush = GetImage();
        const FVector2f Size(Geometry.GetLocalSize());
        if (!Brush || Brush->DrawAs == ESlateBrushDrawType::NoDrawType || Size.GetMin() <= 0 || Bends.Num() < 2) return Layer;
        if (Extent != Size) LayoutBrush(Size);
        if (Indices.IsEmpty()) return Layer;

        const auto &Resource = Brush->GetRenderingResource(Size, Geometry.GetAccumulatedLayoutTransform().GetScale());
        const FLinearColor Tint = GetColorAndOpacity().GetColor(Style) * Style.GetColorAndOpacityTint() * Brush->GetTint(Style);
        const FColor Color = Tint.ToFColorSRGB();
        const auto &Transform = Geometry.GetAccumulatedRenderTransform();
        Vertices.Reset(Strip.Num());
        for (const auto &Point : Strip) {
            Vertices.Add(FSlateVertex::Make(Transform, Point.Position, Point.UV, Color));
        }
        const auto Effect = ShouldBeEnabled(bParentEnabled) ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
        FSlateDrawElement::MakeCustomVerts(Elements, Layer, Resource, Vertices, Indices, nullptr, 0, 0, Effect);
        return Layer;
    }

private:
    struct FInkPoint {
        FVector2f Position;
        FVector2f UV;
    };

    // Local geometry survives a page turn, focus change or animation of the enclosing menu.
    void LayoutBrush(FVector2f Size) const {
        Extent = Size;
        Strip.Reset();
        Indices.Reset();
        const int32 Spans = Bends.Num() - 1;
        const int32 Samples = Spans * SamplesPerSpan;
        Strip.Reserve(2 * (Samples + 3));
        Indices.Reserve(6 * (Samples + 2));
        const auto At = [&](int32 I) {
            return FVector2f(FMythicTradeRoad::PointAt(Bends, float(I) / Samples)) * Size;
        };
        FVector2f Previous = At(0);
        FVector2f Centre = Previous;
        for (int32 I = 0; I <= Samples; ++I) {
            const FVector2f Next = I < Samples ? At(I + 1) : Centre;
            const FVector2f Tangent = (Next - Previous).GetSafeNormal();
            const FVector2f Normal(-Tangent.Y, Tangent.X);
            if (!I) Section(Centre - Tangent * BrushReach * Size.Y, Normal, -BrushReach);
            Section(Centre, Normal, float(I) / Samples);
            if (I == Samples) Section(Centre + Tangent * BrushReach * Size.Y, Normal, 1.f + BrushReach);
            Previous = Centre;
            Centre = Next;
        }
    }

    void Section(FVector2f Centre, FVector2f Normal, float Distance) const {
        // U is the position on the spline, V the signed distance from the ink in page heights.
        const FVector2f Reach = Normal * BrushReach * Extent.Y;
        const int32 Base = Strip.Num();
        Strip.Add({Centre - Reach, {Distance, -BrushReach}});
        Strip.Add({Centre + Reach, {Distance, BrushReach}});
        if (Base > 0) {
            Indices.Append({SlateIndex(Base - 2), SlateIndex(Base - 1), SlateIndex(Base),
                            SlateIndex(Base), SlateIndex(Base - 1), SlateIndex(Base + 1)});
        }
    }

    float BrushReach = 0.f;
    int32 SamplesPerSpan = 0;
    TArray<FVector2D> Bends;
    mutable FVector2f Extent = FVector2f::ZeroVector;
    mutable TArray<FInkPoint> Strip;
    mutable TArray<SlateIndex> Indices;
    mutable TArray<FSlateVertex> Vertices;
};
}

TSharedRef<SWidget> UMythicRouteInk::RebuildWidget() {
    const auto Ink = SNew(SRouteInk);
    MyImage = Ink;
    return Ink;
}

bool UMythicRouteInk::CanDraw(TConstArrayView<FVector2D> Bends) const {
    // Each section has two vertices. The initial pair and two rounded ends also need indices.
    const int32 MaxSteps = TNumericLimits<uint16>::Max() / 2 - 3;
    if (Bends.Num() < 2 || !(BrushReach > 0.f && BrushReach <= 1.f)
        || SamplesPerSpan <= 0 || SamplesPerSpan > MaxSteps / (Bends.Num() - 1)) return false;
    for (int32 I = 0; I < Bends.Num(); ++I) {
        const auto Point = Bends[I];
        if (Point.ContainsNaN() || Point.GetMin() < 0. || Point.GetMax() > 1.) return false;
        if (I && Point.Equals(Bends[I - 1])) return false;
    }
    return true;
}

void UMythicRouteInk::SynchronizeProperties() {
    Super::SynchronizeProperties();
    Follow(Route);
}

void UMythicRouteInk::Follow(TConstArrayView<FVector2D> Bends) {
    if (!CanDraw(Bends)) Bends = {};
    if (Bends.GetData() != Route.GetData()) Route = Bends;
    if (MyImage) StaticCastSharedPtr<SRouteInk>(MyImage)->Follow(Route, BrushReach, SamplesPerSpan);
}
