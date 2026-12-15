#include "Settings/MythicIdentitySettings.h"

#include "Algo/IsSorted.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#define LOCTEXT_NAMESPACE "MythicIdentitySettings"

void UMythicIdentitySettings::GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const {
    if (!DefaultTitleRegistry.IsNull()) {
        OutPaths.Add(DefaultTitleRegistry.ToSoftObjectPath());
    }
}

#if WITH_EDITOR
EDataValidationResult UMythicIdentitySettings::IsDataValid(FDataValidationContext &Context) const {
    EDataValidationResult Result = Super::IsDataValid(Context);
    if (!HasValidGeneration()) {
        Context.AddError(LOCTEXT("IdentityGeneration", "Check Mythic Identity name syllables, age distributions, variant count and id attempts."));
        Result = EDataValidationResult::Invalid;
    }
    if (!HasValidPlacement()) {
        Context.AddError(LOCTEXT("IdentityPlacement", "Check Mythic Identity placement bounds, capsule dimensions, fixed anchor tolerance and water profile."));
        Result = EDataValidationResult::Invalid;
    }
    return Result == EDataValidationResult::Invalid ? Result : EDataValidationResult::Valid;
}
#endif

#undef LOCTEXT_NAMESPACE

bool UMythicIdentitySettings::HasValidGeneration() const {
    if (MaxGuidAllocationAttempts <= 0 || VisualArchetypeCount <= 0 || VisualArchetypeCount > MAX_uint8 + 1
        || NameCultures.IsEmpty() || NameCultures.Num() > MAX_uint8 + 1
        || MiddleSyllableHits < 0 || MiddleSyllableHits > MiddleSyllableRolls
        || MiddleSyllableRolls <= 0 || MiddleSyllableLength <= 0) return false;

    const auto ValidBounds = [](const TArray<int32> &Bounds) {
        return !Bounds.IsEmpty() && Bounds.Num() <= (MAX_uint8 >> 5) + 1 && Bounds[0] >= 0
            && Bounds.Last() > 0 && Algo::IsSorted(Bounds);
    };
    if (!ValidBounds(CivilianAgeBounds) || !ValidBounds(ServiceAgeBounds)
        || CivilianAgeBounds.Num() != ServiceAgeBounds.Num() || ServiceAgeBounds[0] != 0) return false;

    const auto Longest = [](const TArray<FString> &Syllables) {
        int32 Length = 0;
        for (const FString &Syllable : Syllables) {
            if (Syllable.IsEmpty() || Syllable.Len() >= NAME_SIZE) return 0;
            Length = FMath::Max(Length, Syllable.Len());
        }
        return Length;
    };
    for (int32 Index = 0; Index < NameCultures.Num(); ++Index) {
        const auto &Culture = NameCultures[Index];
        const int32 First = Longest(Culture.Starts);
        const int32 Last = Longest(Culture.Ends);
        const int32 Middle = MiddleSyllableHits > 0
            ? FMath::Min(MiddleSyllableLength, Longest(NameCultures[(Index + 1) % NameCultures.Num()].Ends)) : 0;
        if (Culture.Label.IsNone() || !First || !Last || First + Middle + Last >= NAME_SIZE) return false;
    }
    return true;
}

bool FMythicPlayerPlacementPolicy::IsValid() const {
    if (!Join.IsValid() || !Rise.IsValid() || Samples < 1 || Samples > 64
        || !FMath::IsFinite(ThreatRadius) || ThreatRadius <= 0.f
        || !FMath::IsFinite(RouteRadius) || RouteRadius <= 0.f
        || (Route > 0.f && RouteTags.IsEmpty()) || RouteTags.Contains(NAME_None)) return false;
    for (float Weight : {Danger, Awareness, HostileLand, Cover, Route, Refuge, Party}) {
        if (!FMath::IsFinite(Weight) || Weight < 0.f) return false;
    }
    return true;
}

bool UMythicIdentitySettings::HasValidPlacement() const {
    const auto Positive = [](float V) { return FMath::IsFinite(V) && V > 0.f; };
    const auto Nonnegative = [](float V) { return FMath::IsFinite(V) && V >= 0.f; };
    return PlayerPlacement.IsValid() && Nonnegative(SpawnScatterRadius) && Nonnegative(LocalScatterRadius)
        && Nonnegative(MaxScatterCells) && SpawnRetryBudget > 0 && Positive(SpawnDeferCooldownSeconds)
        && !NavProjectionExtent.ContainsNaN() && NavProjectionExtent.GetMin() > 0.
        && Positive(PlacementCapsuleRadius) && Positive(PlacementCapsuleHalfHeight)
        && PlacementCapsuleHalfHeight >= PlacementCapsuleRadius
        && Positive(GroundNavExtentZ) && Positive(LivestockNavExtent)
        && Positive(FixedAnchorHorizontalTolerance) && Positive(FixedAnchorNavExtent)
        && FVector2D(FixedAnchorNavExtent, FixedAnchorNavExtent).Size() <= FixedAnchorHorizontalTolerance
        && Positive(PreparedNavExtent) && Positive(PreparedNavTolerance)
        && Nonnegative(MinimumPlayerClearance) && Nonnegative(ViewMarginDegrees)
        && Positive(GroundClearance) && Positive(OutdoorHeadroom) && !WaterCollisionProfile.IsNone()
        && Positive(ArrivalStreamingRadius) && Positive(ArrivalSearchDepth) && Positive(ArrivalSweepHeight)
        && Positive(ArrivalFloorTolerance) && ArrivalFloorTolerance <= GroundClearance
        && ArrivalProbeBudget > 0 && FMath::IsFinite(ArrivalRetrySeconds) && ArrivalRetrySeconds > 0.
        && FMath::IsFinite(ArrivalWarningSeconds) && ArrivalWarningSeconds > 0.;
}
