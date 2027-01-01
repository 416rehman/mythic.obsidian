// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FMythicPortraitSight {
    FVector Origin;
    FVector Centre;
    FVector Extent;

    // The tapered sight line crosses the box only if all three axes overlap at the same distance.
    bool Intersects(const FBox &Bounds) const {
        double First = 0., Last = 1.;
        for (int Axis = 0; Axis < 3; ++Axis) {
            const double Low = Bounds.Min[Axis] - Origin[Axis];
            const double High = Bounds.Max[Axis] - Origin[Axis];
            const double Near = Centre[Axis] - Origin[Axis] - Extent[Axis];
            const double Far = Centre[Axis] - Origin[Axis] + Extent[Axis];
            if (Low > FMath::Max(0., Far) || High < FMath::Min(0., Near)) return false;
            if (Low > 0.) First = FMath::Max(First, Low / Far);
            if (High < 0.) First = FMath::Max(First, High / Near);
            if (Near > 0.) Last = FMath::Min(Last, High / Near);
            if (Far < 0.) Last = FMath::Min(Last, Low / Far);
            if (First > Last) return false;
        }
        return true;
    }

    // A world-aligned corner of a rotated stall can reach behind the player's shoulders.
    bool IntersectsLocal(const FBox &Local, const FMatrix &ToWorld) const {
        const FMatrix Inverse = ToWorld.Inverse();
        const FBox Body = FBox(Centre - Extent, Centre + Extent).TransformBy(Inverse);
        const FMythicPortraitSight LocalSight{FVector(Inverse.TransformPosition(Origin)), Body.GetCenter(), Body.GetExtent()};
        if (!LocalSight.Intersects(Local)) return false;

        // A rotated box overstates the round shoulders. Reject a prop wholly outside either tangent.
        const FVector Eye = Origin - Centre;
        const double Radius = FMath::Max(Extent.X, Extent.Y);
        const double Run = Eye.Size2D();
        if (Run <= Radius) return true;
        const FVector Facing(Eye.X / Run, Eye.Y / Run, 0.);
        const FVector Right(-Facing.Y, Facing.X, 0.);
        const double Sine = Radius / Run;
        const FVector Middle = FVector(ToWorld.TransformPosition(Local.GetCenter())) - Origin;
        const FVector Normal = Facing * Sine + Right * FMath::CopySign(FMath::Sqrt(1. - Sine * Sine), Middle | Right);
        const FVector LocalNormal(ToWorld.GetTransposed().TransformVector(Normal));
        return (Middle | Normal) <= (Local.GetExtent() | LocalNormal.GetAbs());
    }
};

/** Clearance along the orbit from the player's feet to the lens. */
struct FMythicPortraitPath {
    struct FPerson {
        FVector Offset;
        double Radius;
        double HalfHeight;
    };

    struct FLens {
        double Depth;
        double FStop;
    };

    struct FFaces {
        double Player;
        double Speaker;

        bool ShowsBoth() const { return Player >= 0. && Speaker >= 0.; }

        bool PreferTo(const FFaces &Other) const {
            if (ShowsBoth() != Other.ShowsBoth()) return ShowsBoth();
            if (ShowsBoth()) return FMath::Min(Player, Speaker) > FMath::Min(Other.Player, Other.Speaker);
            return Player > Other.Player;
        }
    };

    TArray<FPerson, TInlineAllocator<8>> People;
    double Shoulder = 0.;
    double Clearance = 0.;
    double HalfHeight = 0.;

    // A still camera takes its place before the page appears and stays until the fade ends.
    static float StillProgress(float Current, float Seconds, bool bClosing, float Duration, int32 MinimumSteps) {
        const float Step = FMath::Clamp(Seconds / Duration, 0.f, 1.f / FMath::Max(2, MinimumSteps));
        return FMath::Clamp(Current + (bClosing ? -Step : Step), 0.f, 1.f);
    }

    static FLinearColor FootContact(const FVector &Pivot, double Height, const FPlane &Floor, const FVector &Ankle) {
        if (Height <= 0. || Floor.Z <= 0.) return FLinearColor::Transparent;
        const FVector OnFloor = Ankle - FVector::UpVector * (Floor.PlaneDot(Ankle) / Floor.Z);
        const FVector Relative = (OnFloor - Pivot) / Height;
        return FLinearColor(Relative.X, Relative.Y, Relative.Z, 1.f);
    }

    static double BodyClearance(double Height, double Radius) {
        return Height + Radius;
    }

    // Cross above the crown so the shoulders enter from below the frame.
    FVector Retreat(const FVector &Eye, double Arm, double Pull) const {
        const double Across = FMath::Max(HalfHeight, Eye.Size2D() + Shoulder);
        const double Crest = HalfHeight + BodyClearance(HalfHeight, Shoulder);
        const double Rise = FMath::Max(0., Crest - Eye.Z) * FMath::SmoothStep(0., Across, Arm);
        return (Eye + FVector::UpVector * Rise) * (1. - Pull);
    }

    double FocusWeight(double Depth) const {
        const double Clear = BodyClearance(HalfHeight, Shoulder);
        return FMath::SmoothStep(Clear, Clear + HalfHeight, Depth);
    }

    FLens Focus(double PlayerDepth, double SpeakerDepth, double Open, double Rest, double Blend) const {
        FLens Lens{PlayerDepth, Open};
        if (Shoulder <= 0. || PlayerDepth <= Shoulder || SpeakerDepth <= Shoulder) return Lens;

        // Defocus follows reciprocal distance. The midpoint there gives both faces equal blur.
        const double Middle = 2. * PlayerDepth * SpeakerDepth / (PlayerDepth + SpeakerDepth);
        const double Weight = Blend * FMath::SmoothStep(Shoulder, HalfHeight, FMath::Min(PlayerDepth, SpeakerDepth));
        Lens.Depth = FMath::Lerp(PlayerDepth, Middle, Weight);

        // Keep either face as sharp as the near shoulder in a solo view.
        const double Spread = FMath::Abs(PlayerDepth - SpeakerDepth) / (2. * SpeakerDepth);
        const double Allowance = Shoulder / (PlayerDepth - Shoulder);
        const double PairStop = FMath::Min(Rest, Open * FMath::Max(1., Spread / Allowance));
        Lens.FStop = FMath::Lerp(Open, PairStop, Weight);
        return Lens;
    }

    // Frame the nearer speaker at the solo scale. The rest of the separation is along the lens.
    static double ConversationDepth(const FVector &Offset, double Pitch, double Across) {
        const double Run = FMath::Sqrt(FMath::Max(0., Offset.SizeSquared2D() - FMath::Square(Across)));
        const double Tilt = FMath::DegreesToRadians(Pitch);
        return FMath::Max(0., Run * FMath::Cos(Tilt) + Offset.Z * FMath::Sin(Tilt));
    }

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

    // Measure the angle at each face. The speaker may be much closer to the lens.
    static FFaces Faces(const FVector &Lens, const FVector &Front, const FVector &Offset, const FVector &Facing) {
        const double Player = Lens.GetSafeNormal2D() | Front;
        return {Player, Facing.IsNearlyZero() ? Player : FVector::DotProduct((Lens - Offset).GetSafeNormal2D(), Facing)};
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
        const double Foot = FMath::Asin(FMath::Clamp(PivotHeight / Length * FMath::Cos(Angle), -1., 1.));
        return FMath::RadiansToDegrees(Angle - Foot);
    }

    double OverGround(double Pitch, double Length, double PivotHeight, TFunctionRef<TOptional<double>(double)> HeightAt) const {
        if (Length <= Shoulder || Shoulder <= 0. || Pitch >= 90.) return Pitch;
        const double Reach = Length * FMath::Cos(FMath::DegreesToRadians(FMath::Max(0., Pitch)));
        const int32 Steps = FMath::Max(1, FMath::CeilToInt(Reach / Shoulder));
        // Leave room above tall grass at the lens. Taper the gap to zero at the boots.
        const double Eye = PivotHeight - FMath::Max(Clearance, HalfHeight);
        double Required = Pitch;
        for (int32 Index = 1; Index <= Steps; ++Index) {
            const double Run = Reach * Index / Steps;
            if (const auto Ground = HeightAt(Run)) {
                Required = FMath::Max(Required, Above(Run, *Ground, Eye, Length));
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
