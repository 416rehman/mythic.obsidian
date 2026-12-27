#include "World/LivingWorld/Senses/MythicSenses.h"

#include "Engine/World.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/EnvironmentController/MythicWeatherViewSubsystem.h"
#include "World/Influence/MythicInfluenceSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Senses/MythicTags_Senses.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicSenses)

namespace {
float ReadShare(const FRuntimeFloatCurve& Curve, float Time) {
    return FMath::Clamp(Curve.GetRichCurveConst()->Eval(Time, 1.f), 0.f, 1.f);
}

bool IsShare(const FRuntimeFloatCurve& Curve) {
    for (const auto& Key : Curve.GetRichCurveConst()->GetConstRefOfKeys()) {
        if (!FMath::IsWithinInclusive(Key.Time, 0.f, 1.f) || !FMath::IsWithinInclusive(Key.Value, 0.f, 1.f)) return false;
    }
    return true;
}

bool IsEmpty(const FRuntimeFloatCurve& Curve) {
    return Curve.GetRichCurveConst()->IsEmpty();
}
}

float FMythicSenses::ReadClarity(float Light, float Haze) const {
    const auto& Usual = FMythicSensesConfig::Get().Ordinary;
    return ReadShare(IsEmpty(InTheDark) ? Usual.InTheDark : InTheDark, 1.f - Light) * ReadShare(IsEmpty(InHaze) ? Usual.InHaze : InHaze, Haze);
}

void FMythicSenses::FillFrom(const FMythicSenses& Other) {
    if (IsEmpty(InTheDark)) InTheDark = Other.InTheDark;
    if (IsEmpty(InHaze)) InHaze = Other.InHaze;
}

bool FMythicSenses::IsValid() const {
    return IsShare(InTheDark) && IsShare(InHaze) && Hearing >= 0.f && FMath::IsFinite(Hearing);
}

const FMythicSensesConfig& FMythicSensesConfig::Get() {
    return UMythicKnowledgeSettings::Get().Senses;
}

const FMythicSignRule* FMythicSensesConfig::FindSign(FGameplayTag Tag) const {
    const FMythicSignRule* Closest = nullptr;
    int32 Depth = 0;
    for (const auto& Rule : Signs) {
        if (!Tag.MatchesTag(Rule.Tag)) continue;
        const int32 Match = Tag.MatchesTagDepth(Rule.Tag);
        if (Match <= Depth) continue;
        Closest = &Rule;
        Depth = Match;
    }
    return Closest;
}

float FMythicSensesConfig::ReadStepNoise(float Speed) const {
    return FMath::Max(0.f, StepNoise.GetRichCurveConst()->Eval(Speed));
}

void FMythicSensesConfig::FindProblems(TArray<FString>& Errors) const {
    if (IsEmpty(Daylight) || IsEmpty(StepNoise) || IsEmpty(Ordinary.InTheDark) || IsEmpty(Ordinary.InHaze)) {
        Errors.Add(TEXT("Senses in Mythic Knowledge needs keys in Daylight, Step Noise and both curves of Ordinary."));
    }
    if (!Ordinary.IsValid()) Errors.Add(TEXT("The curves of Ordinary in Mythic Knowledge must stay between 0 and 1 in both directions."));
    if (SignSeconds <= 0.f || RepeatSeconds <= 0.f || AwarenessSeconds <= 0.f) {
        Errors.Add(TEXT("Sign Seconds, Repeat Seconds and Awareness Seconds in Mythic Knowledge must be above zero."));
    }
    if (LookAction.IsNull()) Errors.Add(TEXT("Senses in Mythic Knowledge has no Look Action, so nobody goes to see what a noise was."));
    TSet<FGameplayTag> Seen;
    for (const auto& Rule : Signs) {
        bool bAgain = false;
        Seen.Add(Rule.Tag, &bAgain);
        if (bAgain || !Rule.Tag.IsValid()) Errors.Add(FString::Printf(TEXT("Signs in Mythic Knowledge needs one row with a tag of its own for %s."), *Rule.Tag.ToString()));
    }
    const FGameplayTag Known[] = {TAG_Sign_Body, TAG_Sign_Glimpse, TAG_Sign_Lost, TAG_Sign_Noise_Cast, TAG_Sign_Noise_Door, TAG_Sign_Noise_Fight,
        TAG_Sign_Noise_Shout, TAG_Sign_Noise_Step, TAG_Sign_Noise_Tool};
    for (const auto& Needed : Known) {
        if (!FindSign(Needed)) Errors.Add(FString::Printf(TEXT("Signs in Mythic Knowledge has no row for %s, so nobody notices it."), *Needed.ToString()));
    }
}

FMythicAir FMythicAir::Read(const UWorld& World) {
    FMythicAir Air;
    Air.Influences = UMythicInfluenceSubsystem::Read(World);
    if (const auto* Clock = World.GetSubsystem<UMythicClockSubsystem>()) {
        Air.Light = FMath::Clamp(FMythicSensesConfig::Get().Daylight.GetRichCurveConst()->Eval(Clock->GetGameHour(), 1.f), 0.f, 1.f);
    }
    if (const auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>()) {
        const auto& Weather = Living->GetWeatherView().GetWeather();
        Air.Haze = Weather.Haze;
        Air.Quiet = 1.f - Weather.Drowns;
    }
    return Air;
}

void FMythicPresence::ReadLight(const FMythicAir& Air, const FVector& Place, bool bBurns) {
    Light = bBurns ? 1.f : Air.Light < 1.f && Air.Influences ? FMath::Max(Air.Light, Air.Influences->FindLight(Place)) : Air.Light;
}

void FMythicPresence::Move(float Speed, bool bCrouched, float Concealment, float Noise) {
    const auto& Rules = FMythicSensesConfig::Get();
    Share = (bCrouched ? Rules.CrouchedShare : 1.f) * FMath::Clamp(1.f - Concealment, 0.f, 1.f);
    Steps = bCrouched ? 0.f : Rules.ReadStepNoise(Speed) * FMath::Max(0.f, 1.f + Noise);
}

FMythicSightCheck FMythicSightCheck::Make(const FMythicViewpoint& Viewer, const FVector& Place, const FMythicPresence& Other, const FMythicAir& Air) {
    FMythicSightCheck Check;
    const FVector Offset = Place - Viewer.Eye;
    Check.Sight = Viewer.Sight;
    Check.Distance = Offset.Size();
    Check.Presence = Other.Share;
    Check.Clarity = Viewer.Clarity;
    Check.bInView = FVector::DotProduct(Viewer.Facing, Offset) >= Viewer.Cosine * Offset.Size2D();
    // Most of a crowd is too far away or behind the viewer.
    if (!Check.bInView || Check.Distance > Check.Sight) return Check;
    if (Viewer.Senses && Other.Light != Air.Light) Check.Clarity = Viewer.Senses->ReadClarity(Other.Light, Air.Haze);
    if (Air.Influences && Check.Judge() != EMythicSight::Missed) Check.Smoke = Air.Influences->FindClarity(Viewer.Eye, Place);
    return Check;
}

EMythicSight FMythicSightCheck::Judge() const {
    if (!bInView || Distance > Sight) return EMythicSight::Missed;
    const float Reach = GetReach();
    return Distance <= Reach ? EMythicSight::Seen
        : Distance <= Reach * FMythicSensesConfig::Get().GlimpseFactor ? EMythicSight::Glimpsed : EMythicSight::Missed;
}
