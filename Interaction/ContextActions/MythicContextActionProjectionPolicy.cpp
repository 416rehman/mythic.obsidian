#include "Interaction/ContextActions/MythicContextActionProjectionPolicy.h"

#include <limits>

#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Input/MythicControlsSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Misc/DataValidation.h"

#define LOCTEXT_NAMESPACE "MythicContextActionProjectionPolicy"

const FPrimaryAssetType UMythicContextActionProjectionPolicy::PrimaryAssetType(
    TEXT("MythicContextActionProjectionPolicy"));

FPrimaryAssetId UMythicContextActionProjectionPolicy::GetPrimaryAssetId() const {
    return FPrimaryAssetId(PrimaryAssetType, GetFName());
}

#if WITH_EDITOR
EDataValidationResult UMythicContextActionProjectionPolicy::IsDataValid(
    FDataValidationContext &Context) const {
    EDataValidationResult Result = Super::IsDataValid(Context);
    auto AddError = [&Context, &Result](const FText &Message) {
        Context.AddError(Message);
        Result = EDataValidationResult::Invalid;
    };

    if (!FMath::IsFinite(MaximumDiscoveryRangeCentimeters)
        || MaximumDiscoveryRangeCentimeters <= 0.0f
        || MaximumDiscoveryRangeCentimeters
               > FMythicContextActionProjectionRules::HardMaximumDiscoveryRangeCentimeters) {
        AddError(LOCTEXT("InvalidDiscoveryRange",
                         "Maximum Discovery Range must be finite and in the range (0, 10000] centimeters."));
    }
    if (DiscoveryTraceChannel >= ECC_MAX) {
        AddError(LOCTEXT("InvalidTraceChannel", "Discovery Trace Channel must be a valid collision channel."));
    }
    if (!FMath::IsFinite(MinimumClientRequestIntervalSeconds)
        || MinimumClientRequestIntervalSeconds
               < FMythicContextActionProjectionRules::HardMinimumRequestIntervalSeconds
        || MinimumClientRequestIntervalSeconds
               > FMythicContextActionProjectionRules::HardMaximumRequestIntervalSeconds) {
        AddError(LOCTEXT("InvalidRequestInterval",
                         "Minimum Client Request Interval must be finite and between 0.05 and 2 seconds."));
    }
    if (!FMath::IsFinite(AuthorityRefreshIntervalSeconds)
        || AuthorityRefreshIntervalSeconds < MinimumClientRequestIntervalSeconds
        || AuthorityRefreshIntervalSeconds
               > FMythicContextActionProjectionRules::HardMaximumRefreshIntervalSeconds) {
        AddError(LOCTEXT("InvalidRefreshInterval",
                         "Authority Refresh Interval must be finite, no faster than the request interval, and at most 5 seconds."));
    }
    if (!FMath::IsFinite(OfferLeaseDurationSeconds)
        || OfferLeaseDurationSeconds <= AuthorityRefreshIntervalSeconds
        || OfferLeaseDurationSeconds
               > FMythicContextActionProjectionRules::HardMaximumLeaseDurationSeconds) {
        AddError(LOCTEXT("InvalidLeaseDuration",
                         "Offer Lease Duration must be finite, greater than the refresh interval, and at most 30 seconds."));
    }
    if (MaximumProjectedOffers < 1
        || MaximumProjectedOffers
               > FMythicContextActionProjectionRules::HardMaximumProjectedOffers) {
        AddError(LOCTEXT("InvalidProjectionCap", "Maximum Projected Offers must be in the range 1..16."));
    }
    return Result;
}
#endif

FMythicContextActionProjectionRuntimePolicy
FMythicContextActionProjectionRules::BuildRuntimePolicy(
    const UMythicContextActionProjectionPolicy *Policy) {
    FMythicContextActionProjectionRuntimePolicy Result;
    if (!IsValid(Policy) || !FMath::IsFinite(Policy->MaximumDiscoveryRangeCentimeters)
        || Policy->MaximumDiscoveryRangeCentimeters <= 0.0f
        || Policy->MaximumDiscoveryRangeCentimeters > HardMaximumDiscoveryRangeCentimeters
        || Policy->DiscoveryTraceChannel >= ECC_MAX
        || !FMath::IsFinite(Policy->MinimumClientRequestIntervalSeconds)
        || Policy->MinimumClientRequestIntervalSeconds < HardMinimumRequestIntervalSeconds
        || Policy->MinimumClientRequestIntervalSeconds > HardMaximumRequestIntervalSeconds
        || !FMath::IsFinite(Policy->AuthorityRefreshIntervalSeconds)
        || Policy->AuthorityRefreshIntervalSeconds < Policy->MinimumClientRequestIntervalSeconds
        || Policy->AuthorityRefreshIntervalSeconds > HardMaximumRefreshIntervalSeconds
        || !FMath::IsFinite(Policy->OfferLeaseDurationSeconds)
        || Policy->OfferLeaseDurationSeconds <= Policy->AuthorityRefreshIntervalSeconds
        || Policy->OfferLeaseDurationSeconds > HardMaximumLeaseDurationSeconds
        || Policy->MaximumProjectedOffers < 1
        || Policy->MaximumProjectedOffers > HardMaximumProjectedOffers) {
        return Result;
    }

    Result.MaximumDiscoveryRangeCentimeters = Policy->MaximumDiscoveryRangeCentimeters;
    Result.MinimumClientRequestIntervalSeconds = Policy->MinimumClientRequestIntervalSeconds;
    Result.AuthorityRefreshIntervalSeconds = Policy->AuthorityRefreshIntervalSeconds;
    Result.OfferLeaseDurationSeconds = Policy->OfferLeaseDurationSeconds;
    Result.MaximumProjectedOffers = Policy->MaximumProjectedOffers;
    Result.DiscoveryTraceChannel = Policy->DiscoveryTraceChannel;
    Result.bTraceComplex = Policy->bTraceComplex;
    Result.bValid = true;
    return Result;
}

bool FMythicContextActionProjectionRules::IsExactResolvedSubject(
    const FMythicEntityPresentationInstance &Requested,
    const FMythicEntityPresentationInstance &Resolved) {
    return Requested.IsValid() && Resolved.IsValid() && Requested == Resolved;
}

double FMythicContextActionProjectionRules::GetRequestThrottleDelaySeconds(
    const double NowSeconds, const double LastAcceptedSeconds,
    const float MinimumIntervalSeconds) {
    if (!FMath::IsFinite(NowSeconds) || !FMath::IsFinite(MinimumIntervalSeconds)
        || MinimumIntervalSeconds < HardMinimumRequestIntervalSeconds
        || MinimumIntervalSeconds > HardMaximumRequestIntervalSeconds) {
        return std::numeric_limits<double>::infinity();
    }
    if (LastAcceptedSeconds == -DBL_MAX) {
        return 0.0;
    }
    if (!FMath::IsFinite(LastAcceptedSeconds)
        || LastAcceptedSeconds < 0.0) {
        return std::numeric_limits<double>::infinity();
    }
    return FMath::Max(0.0, LastAcceptedSeconds
                               + static_cast<double>(MinimumIntervalSeconds)
                               - NowSeconds);
}

bool FMythicContextActionProjectionRules::IsHoldDurationValid(
    const float HoldDurationSeconds) {
    return FMath::IsFinite(HoldDurationSeconds)
        && (HoldDurationSeconds == 0.0f
            || (HoldDurationSeconds >= HardMinimumHoldDurationSeconds
                && HoldDurationSeconds <= HardMaximumHoldDurationSeconds));
}

bool FMythicContextActionProjectionRules::CanWaitForHold(double Start, double Now, float RequiredSeconds) {
    const double Elapsed = Now - Start;
    const double Missing = (Start + RequiredSeconds) - Now;
    // A tap must never turn into a queued hold, even for a very short action.
    return Start >= 0. && IsHoldDurationValid(RequiredSeconds) && Missing > 0. && Missing < Elapsed
        && Missing <= GetDefault<UMythicControlsSettings>()->HoldDeliveryWindow;
}

bool FMythicContextActionProjectionRules::DeferHold(UWorld &World, double End, uint64 &Handle, FSimpleDelegate Complete) {
    if (Handle) return true;
    if (auto *Clock = World.GetSubsystem<UMythicClockSubsystem>()) Handle = Clock->ScheduleAt(End, MoveTemp(Complete));
    return Handle != 0;
}

bool FMythicContextActionProjectionRules::IsHoldCompletionTimingValid(
    const double AuthorityStartSeconds,
    const double AuthorityCompletionSeconds,
    const float RequiredHoldDurationSeconds) {
    if (!FMath::IsFinite(AuthorityStartSeconds)
        || !FMath::IsFinite(AuthorityCompletionSeconds)
        || AuthorityStartSeconds < 0.0
        || AuthorityCompletionSeconds < AuthorityStartSeconds
        || !IsHoldDurationValid(RequiredHoldDurationSeconds)
        || RequiredHoldDurationSeconds <= 0.0f) {
        return false;
    }

    const double ElapsedSeconds =
        AuthorityCompletionSeconds - AuthorityStartSeconds;
    const double RequiredSeconds =
        static_cast<double>(RequiredHoldDurationSeconds);
    return ElapsedSeconds + HoldCompletionEarlyToleranceSeconds
               >= RequiredSeconds
        && ElapsedSeconds
               <= RequiredSeconds + HoldCompletionGraceSeconds;
}

#undef LOCTEXT_NAMESPACE
