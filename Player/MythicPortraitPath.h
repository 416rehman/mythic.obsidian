// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/** Clearance along the orbit from the player's feet to the lens. */
struct FMythicPortraitPath {
    struct FPerson {
        FVector Offset;
        double Radius;
        double HalfHeight;
    };

    TArray<FPerson, TInlineAllocator<8>> People;
    double Shoulder = 0.;
    double Clearance = 0.;
    double HalfHeight = 0.;

    // Solve sideways / forward = slope in the tilted lens. Both ends of the
    // chord put the speaker on the same side of the player, at different depths.
    static FVector2D SpeakerYaws(const FVector &Offset, double Pitch, double Reach, double Slope) {
        const double Tilt = FMath::DegreesToRadians(Pitch);
        const double Run = Slope * FMath::Cos(Tilt);
        const double Depth = Reach - Offset.Z * FMath::Sin(Tilt);
        const double Span = Offset.Size2D() * FMath::Sqrt(1. + Run * Run);
        const double Bearing = Offset.Rotation().Yaw - FMath::RadiansToDegrees(FMath::Atan(Run));
        const double Angle = Span > UE_SMALL_NUMBER
            ? FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Slope * Depth / Span, -1., 1.))) : 90.;
        return FVector2D(Bearing + Angle, Bearing + 180. - Angle);
    }

    // Resizing can turn the view past 180 degrees and swap sides.
    static double NearestAngle(double Yaw, const FVector2D &Pair) {
        const double First = FMath::UnwindDegrees(Pair.X - Yaw);
        const double Second = FMath::UnwindDegrees(Pair.Y - Yaw);
        return Yaw + (FMath::Abs(First) <= FMath::Abs(Second) ? First : Second);
    }

    // Keep the width of both bodies clear along the shorter arc, including at the yaw seam.
    bool CanSweep(double Start, double End, double Reach) const {
        const double Arc = FMath::FindDeltaAngleDegrees(Start, End);
        for (const auto &Person : People) {
            const double Limit = Person.Radius + Shoulder + Clearance;
            if (Person.Offset.SizeSquared2D() > FMath::Square(Reach + Limit)) continue;
            const double Bearing = Person.Offset.Rotation().Yaw;
            const double Delta = FMath::FindDeltaAngleDegrees(Start, Bearing);
            const bool bWithin = Arc >= 0. ? Delta >= 0. && Delta <= Arc : Delta <= 0. && Delta >= Arc;
            const double Separation = bWithin ? 0. : FMath::Min(FMath::Abs(Delta), FMath::Abs(FMath::FindDeltaAngleDegrees(End, Bearing)));
            if (Separation >= 90.) continue;
            const double BearingGap = FMath::Sin(FMath::DegreesToRadians(Separation)) * Person.Offset.Size2D();
            if (BearingGap < Limit) return false;
        }
        return true;
    }

    // Solve from the feet so the sight line clears the obstruction without shortening the camera arm.
    static double Above(double Run, double Top, double PivotHeight, double Length) {
        const double Angle = FMath::Atan2(Top, Run);
        const double Foot = FMath::Asin(FMath::Clamp(PivotHeight / Length * FMath::Cos(Angle), 0., 1.));
        return FMath::RadiansToDegrees(Angle - Foot);
    }

    double OverGround(double Pitch, double Length, double PivotHeight, TFunctionRef<TOptional<double>(double)> HeightAt) const {
        if (Length <= Shoulder || Shoulder <= 0. || Pitch >= 90.) return Pitch;
        const double Reach = Length * FMath::Cos(FMath::DegreesToRadians(FMath::Max(0., Pitch)));
        const int32 Steps = FMath::Max(1, FMath::CeilToInt(Reach / Shoulder));
        double Required = Pitch;
        for (int32 Index = 1; Index <= Steps; ++Index) {
            const double Fraction = double(Index) / Steps;
            const double Run = Reach * Fraction;
            if (const auto Ground = HeightAt(Run)) {
                // A constant margin tilts even a flat view. Taper it to zero at the boots.
                Required = FMath::Max(Required, Above(Run, *Ground + Clearance * Fraction, PivotHeight, Length));
            }
        }
        return Required;
    }

    // If somebody walks into an established shot, raise the orbit just enough to see
    // the player's feet over their head. Keep lens angle and distance unchanged.
    double Lift(double Yaw, double Pitch, double Length) const {
        if (Length <= HalfHeight || Pitch >= 90.) return Pitch;
        const FVector Facing = FVector::ForwardVector.RotateAngleAxis(Yaw, FVector::UpVector);
        double Raised = Pitch;
        for (const auto &Person : People) {
            const double Forward = FVector::DotProduct(Person.Offset, Facing);
            const double Body = Person.Radius + Clearance;
            if (Forward <= 0. || Forward > Length + Body) continue;
            const double Side = FMath::Abs(FVector::CrossProduct(Person.Offset, Facing).Z);
            const double Gap = Person.Radius + Shoulder;
            if (Side >= Gap + Clearance) continue;
            const double Top = Person.Offset.Z + Person.HalfHeight + HalfHeight + Clearance;
            if (Top <= 0.) continue;
            const double Run = FMath::Max(0., Forward - Body);
            const double Weight = (1. - FMath::SmoothStep(Gap, Gap + Clearance, Side))
                * FMath::SmoothStep(0., Shoulder, Forward) * FMath::SmoothStep(-Body, 0., Length - Forward);
            Raised = FMath::Max(Raised, FMath::Lerp(Pitch, Above(Run, Top, HalfHeight, Length), Weight));
        }
        return Raised;
    }
};
