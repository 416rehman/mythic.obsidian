#include "World/Influence/MythicInfluence.h"

#include "Math/UnitConversion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicInfluence)

namespace {
/** Centimeters of a line that lie inside a sphere. */
double MeasureInside(const FVector& From, const FVector& To, const FVector& Center, double Radius) {
    const FVector Line = To - From;
    const double Length = Line.Size();
    if (Length <= UE_DOUBLE_SMALL_NUMBER) return 0.;
    const double Middle = ((Center - From) | Line) / Length;
    const double HalfSquared = FMath::Square(Radius) - (Center - From).SizeSquared() + FMath::Square(Middle);
    if (HalfSquared <= 0.) return 0.;
    const double Half = FMath::Sqrt(HalfSquared);
    return FMath::Max(0., FMath::Min(Length, Middle + Half) - FMath::Max(0., Middle - Half));
}
}

FMythicInfluenceField::FLayer::FLayer(const FMythicInfluenceRule& Rule, TArray<FArea> InAreas)
    : bFades(Rule.bFades), Light(Rule.Light), Hides(Rule.Hides), bScaresFireShy(Rule.bScaresFireShy), Areas(MoveTemp(InAreas)) {
    for (const auto& Area : Areas) SectorWidth = FMath::Max(SectorWidth, 2. * Area.Radius);
    for (int32 Index = 0; Index < Areas.Num(); ++Index) {
        const FVector Reach(Areas[Index].Radius);
        const auto First = FindSector(Areas[Index].Place - Reach);
        const auto Last = FindSector(Areas[Index].Place + Reach);
        for (int32 X = First.X; X <= Last.X; ++X) {
            for (int32 Y = First.Y; Y <= Last.Y; ++Y) Sectors.Add({X, Y}, Index);
        }
    }
}

FIntPoint FMythicInfluenceField::FLayer::FindSector(const FVector& Place) const {
    return {FMath::FloorToInt32(Place.X / SectorWidth), FMath::FloorToInt32(Place.Y / SectorWidth)};
}

float FMythicInfluenceField::FLayer::ReadAt(const FArea& Area, double Distance) const {
    if (Distance > Area.Radius) return 0.f;
    return bFades ? Area.Strength * static_cast<float>(1. - Distance / Area.Radius) : Area.Strength;
}

void FMythicInfluenceField::FLayer::VisitAround(const FVector& Place, bool bOnMap, TFunctionRef<void(const FArea&, float)> Visit) const {
    if (Areas.IsEmpty()) return;
    for (auto It = Sectors.CreateConstKeyIterator(FindSector(Place)); It; ++It) {
        const auto& Area = Areas[It.Value()];
        const double DistanceSquared = bOnMap ? FVector::DistSquaredXY(Area.Place, Place) : FVector::DistSquared(Area.Place, Place);
        if (DistanceSquared <= FMath::Square(Area.Radius)) Visit(Area, ReadAt(Area, FMath::Sqrt(DistanceSquared)));
    }
}

float FMythicInfluenceField::FLayer::Total(const FVector& Place, uint64 Except) const {
    float Sum = 0.f;
    VisitAround(Place, false, [&Sum, Except](const FArea& Area, float Strength) {
        if (Area.Id != Except) Sum += Strength;
    });
    return Sum;
}

float FMythicInfluenceField::FLayer::TotalOnMap(const FVector& Place) const {
    float Sum = 0.f;
    VisitAround(Place, true, [&Sum](const FArea&, float Strength) { Sum += Strength; });
    return Sum;
}

double FMythicInfluenceField::FLayer::MeasureBetween(const FVector& From, const FVector& To) const {
    if (Areas.IsEmpty()) return 0.;
    double Sum = 0.;
    const auto First = FindSector(From.ComponentMin(To));
    const auto Last = FindSector(From.ComponentMax(To));
    for (int32 X = First.X; X <= Last.X; ++X) {
        for (int32 Y = First.Y; Y <= Last.Y; ++Y) {
            for (auto It = Sectors.CreateConstKeyIterator({X, Y}); It; ++It) {
                const auto& Area = Areas[It.Value()];
                // An area in several sectors counts only in the first one on the way.
                const auto Corner = FindSector(Area.Place - FVector(Area.Radius));
                if (X != FMath::Max(First.X, Corner.X) || Y != FMath::Max(First.Y, Corner.Y)) continue;
                Sum += Area.Strength * FUnitConversion::Convert(MeasureInside(From, To, Area.Place, Area.Radius), EUnit::Centimeters, EUnit::Meters);
            }
        }
    }
    return Sum;
}

float FMythicInfluenceField::FLayer::Strongest(const FVector& Place) const {
    float Most = 0.f;
    VisitAround(Place, false, [&Most](const FArea&, float Strength) { Most = FMath::Max(Most, Strength); });
    return Most;
}

const FMythicInfluenceField::FLayer* FMythicInfluenceField::Find(FGameplayTag Tag) const {
    const auto* Layer = Layers.Find(Tag);
    return Layer ? &Layer->Get() : nullptr;
}

float FMythicInfluenceField::Total(FGameplayTag Tag, const FVector& Place, uint64 Except) const {
    const auto* Layer = Find(Tag);
    return Layer ? Layer->Total(Place, Except) : 0.f;
}

float FMythicInfluenceField::TotalOnMap(FGameplayTag Tag, const FVector& Place) const {
    const auto* Layer = Find(Tag);
    return Layer ? Layer->TotalOnMap(Place) : 0.f;
}

float FMythicInfluenceField::FindLight(const FVector& Place) const {
    float Most = 0.f;
    for (const auto& [Tag, Layer] : Layers) {
        if (Layer->Light > 0.f) Most = FMath::Max(Most, Layer->Light * Layer->Strongest(Place));
    }
    return FMath::Min(1.f, Most);
}

float FMythicInfluenceField::FindClarity(const FVector& From, const FVector& To) const {
    double Lost = 0.;
    for (const auto& [Tag, Layer] : Layers) {
        if (Layer->Hides > 0.f) Lost += Layer->Hides * Layer->MeasureBetween(From, To);
    }
    return static_cast<float>(FMath::Max(0., 1. - Lost));
}

bool FMythicInfluenceField::ScaresFireShy(const FVector& Place) const {
    for (const auto& [Tag, Layer] : Layers) {
        if (Layer->bScaresFireShy && Layer->Strongest(Place) > 0.f) return true;
    }
    return false;
}
