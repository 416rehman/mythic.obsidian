#include "Mass/MythicMassGroundPose.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace {
struct FGroundPlayers {
    const FAnimTickRecord* Idle = nullptr;
    const FAnimTickRecord* Gait = nullptr;
    float UnsupportedWeight = 0.f;
    void Consider(const FAnimTickRecord& Record, const UAnimSequence& FittedIdle, const UBlendSpace& FittedGait);
    bool IsSupported() const { return (Idle || Gait) && UnsupportedWeight < .02f; }
    bool Read(const UAnimSequence& FittedIdle, FMythicMassGroundPose& Out) const;
    bool Seek(const UAnimSequence& FittedIdle, const FMythicMassGroundPose& Pose) const;
};

bool MatchesClip(const UAnimSequence* Rich, const UAnimSequence* Fitted) {
    if (!Rich || !Fitted) return false;
    return Rich == Fitted || (Rich->GetName() == TEXT("Pack_") + Fitted->GetName()
        && FMath::IsNearlyEqual(Rich->GetPlayLength(), Fitted->GetPlayLength(), .001f));
}

bool MatchesGait(const UBlendSpace& Rich, const UBlendSpace& Fitted) {
    if (Rich.GetBlendSamples().Num() != Fitted.GetBlendSamples().Num()) return false;
    for (const FBlendSample& Sample : Rich.GetBlendSamples()) {
        if (!Fitted.GetBlendSamples().ContainsByPredicate([&](const FBlendSample& Other) {
            return Sample.SampleValue.Equals(Other.SampleValue) && FMath::IsNearlyEqual(Sample.RateScale, Other.RateScale)
                && MatchesClip(Sample.Animation, Other.Animation);
        })) return false;
    }
    return true;
}

void FGroundPlayers::Consider(const FAnimTickRecord& Record, const UAnimSequence& FittedIdle, const UBlendSpace& FittedGait) {
    if (!Record.bActiveContext || Record.EffectiveBlendWeight <= ZERO_ANIMWEIGHT_THRESH) return;
    const FAnimTickRecord** Best = nullptr;
    if (Record.bLooping && !Record.bIsEvaluator && Record.TimeAccumulator && Record.PlayRateMultiplier > 0.f) {
        if (const auto* Space = Cast<UBlendSpace>(Record.SourceAsset); Space && MatchesGait(*Space, FittedGait)) Best = &Gait;
        else if (MatchesClip(Cast<UAnimSequence>(Record.SourceAsset), &FittedIdle)) Best = &Idle;
    }
    if (!Best) UnsupportedWeight += Record.EffectiveBlendWeight;
    else if (!*Best || (*Best)->EffectiveBlendWeight < Record.EffectiveBlendWeight) *Best = &Record;
}

bool FGroundPlayers::Read(const UAnimSequence& FittedIdle, FMythicMassGroundPose& Out) const {
    if (!IsSupported()) return false;
    Out = {};
    const float IdleWeight = Idle ? Idle->EffectiveBlendWeight : 0.f;
    if (Idle) Out.IdlePhase = MythicMassGroundPose::Phase(*Idle->TimeAccumulator, FittedIdle.GetPlayLength());
    if (const auto* Player = Gait) {
        Out.GaitPhase = MythicMassGroundPose::Phase(*Player->TimeAccumulator, 1.f);
        Out.GaitWeight = Player->EffectiveBlendWeight / (Player->EffectiveBlendWeight + IdleWeight);
        Out.GaitRate = Player->PlayRateMultiplier;
        const auto* Space = CastChecked<UBlendSpace>(Player->SourceAsset);
        float Weight = 0.f;
        if (Player->BlendSpace.BlendSampleDataCache) {
            for (const auto& Sample : *Player->BlendSpace.BlendSampleDataCache) {
                if (!Space->GetBlendSamples().IsValidIndex(Sample.SampleDataIndex)) continue;
                const auto& Point = Space->GetBlendSample(Sample.SampleDataIndex).SampleValue;
                Out.BlendInput += FVector2f(Point.X, Point.Y) * Sample.GetClampedWeight();
                Weight += Sample.GetClampedWeight();
            }
        }
        if (Weight <= ZERO_ANIMWEIGHT_THRESH) return false;
        Out.BlendInput /= Weight;
    }
    return true;
}

bool FGroundPlayers::Seek(const UAnimSequence& FittedIdle, const FMythicMassGroundPose& Pose) const {
    if (!IsSupported() || (Pose.GaitWeight > .5f && !Gait)) return false;
    auto SetPosition = [](const FAnimTickRecord* Player, float Position) {
        if (!Player) return;
        *Player->TimeAccumulator = Position;
        if (Player->MarkerTickRecord) Player->MarkerTickRecord->Reset();
    };
    SetPosition(Idle, Pose.IdlePhase * FittedIdle.GetPlayLength());
    SetPosition(Gait, Pose.GaitPhase);
    return true;
}

FGroundPlayers FindPlayers(UAnimInstance& Anim, const UAnimSequence& Idle, const UBlendSpace& Gait) {
    FGroundPlayers Found;
    if (Anim.IsAnyMontagePlaying()) return Found;
    for (const auto& Record : Anim.GetUngroupedActivePlayersRead()) Found.Consider(Record, Idle, Gait);
    for (const auto& Group : Anim.GetSyncGroupMapRead()) {
        for (const auto& Record : Group.Value.ActivePlayers) Found.Consider(Record, Idle, Gait);
    }
    return Found;
}
}

float MythicMassGroundPose::CycleLength(const UBlendSpace& Space, FVector2f Input) {
    TArray<FBlendSampleData> Samples;
    int32 Triangle = 0;
    if (!Space.GetSamplesFromBlendInput(FVector(Input.X, Input.Y, 0.), Samples, Triangle, false)) return 0.f;
    return Space.GetAnimationLengthFromSampleData(Samples);
}

float MythicMassGroundPose::Phase(float Seconds, float Length) {
    if (Length <= UE_SMALL_NUMBER || !FMath::IsFinite(Seconds)) return 0.f;
    const float Cycles = Seconds / Length;
    return Cycles - FMath::FloorToFloat(Cycles);
}

bool MythicMassGroundPose::Read(UAnimInstance& Anim, const UAnimSequence& Idle, const UBlendSpace& Gait, FMythicMassGroundPose& Out) {
    return FindPlayers(Anim, Idle, Gait).Read(Idle, Out);
}

bool MythicMassGroundPose::ApplyToReturningClient(UAnimInstance& Anim, const UAnimSequence& Idle, const UBlendSpace& Gait,
    const FMythicMassGroundPose& Pose) {
    return FindPlayers(Anim, Idle, Gait).Seek(Idle, Pose);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassGroundPoseTest, "Mythic.Mass.Humanoids.GroundPoseHandoff",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassGroundPoseTest::RunTest(const FString&) {
    auto* FittedGait = LoadObject<UBlendSpace>(nullptr, TEXT("/Game/Mythic/LivingWorld/Mass/Humanoids/BS_HumanoidMassLocomotion.BS_HumanoidMassLocomotion"));
    auto* RichGait = LoadObject<UBlendSpace>(nullptr, TEXT("/Game/Mythic/Character/Appearance/Animation/Pack_BS_WalkRun.Pack_BS_WalkRun"));
    auto* FittedIdle = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Polyart/SharedResources/Characters/AnimationStuff/Animations/Locomotion/Male/MM_Idle.MM_Idle"));
    auto* RichIdle = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Mythic/Character/Appearance/Animation/Pack_MM_Idle.Pack_MM_Idle"));
    if (!TestNotNull(TEXT("Fitted gait"), FittedGait) || !TestNotNull(TEXT("Gameplay gait"), RichGait)
        || !TestNotNull(TEXT("Fitted idle"), FittedIdle) || !TestNotNull(TEXT("Gameplay idle"), RichIdle)) return false;

    const FVector Input(365.f, 0.f, 0.f);
    int32 Triangle = 0;
    TArray<FBlendSampleData> Samples;
    if (!TestTrue(TEXT("Walk/run transition samples"), RichGait->GetSamplesFromBlendInput(Input, Samples, Triangle, false))) return false;
    float IdleTime = RichIdle->GetPlayLength() * .3f;
    FAnimTickRecord IdleRecord;
    IdleRecord.SourceAsset = RichIdle;
    IdleRecord.bLooping = true;
    IdleRecord.TimeAccumulator = &IdleTime;
    IdleRecord.EffectiveBlendWeight = .25f;
    float GaitTime = .844f;
    FAnimTickRecord GaitRecord;
    GaitRecord.SourceAsset = RichGait;
    GaitRecord.bLooping = true;
    GaitRecord.TimeAccumulator = &GaitTime;
    GaitRecord.EffectiveBlendWeight = .75f;
    GaitRecord.PlayRateMultiplier = 1.2f;
    GaitRecord.BlendSpace.BlendSampleDataCache = &Samples;
    FAnimTickRecord FadingRecord = GaitRecord;
    float FadingTime = .409f;
    FadingRecord.TimeAccumulator = &FadingTime;
    FadingRecord.EffectiveBlendWeight = .1f;

    FGroundPlayers Players;
    FMythicMassGroundPose Pose;
    TestFalse(TEXT("An uninitialized body keeps its current presentation"), Players.Read(*FittedIdle, Pose));
    Players.Consider(IdleRecord, *FittedIdle, *FittedGait);
    TestTrue(TEXT("Idle-only crossing is supported"), Players.Read(*FittedIdle, Pose));
    TestEqual(TEXT("Idle-only has zero locomotion weight"), Pose.GaitWeight, 0.f);
    Players.Consider(GaitRecord, *FittedIdle, *FittedGait);
    Players.Consider(FadingRecord, *FittedIdle, *FittedGait);
    if (!TestTrue(TEXT("Both active fitted players are supported"), Players.Read(*FittedIdle, Pose))) return false;
    TestNearlyEqual(TEXT("Dominant rich player is selected"), Pose.GaitPhase, GaitTime);
    TestNearlyEqual(TEXT("Idle phase remains independent"), Pose.IdlePhase, .3f);
    TestNearlyEqual(TEXT("Crossfade weight"), Pose.GaitWeight, .75f);
    TestNearlyEqual(TEXT("Actual graph play rate"), Pose.GaitRate, 1.2f);
    TestNearlyEqual(TEXT("Driven gait coordinate"), Pose.BlendInput.X, 365.f, .01f);
    const float Length = MythicMassGroundPose::CycleLength(*FittedGait, Pose.BlendInput);
    TestNearlyEqual(TEXT("Native duration follows the rich weighted samples"), Length, RichGait->GetAnimationLengthFromSampleData(Samples), .001f);
    TestNearlyEqual(TEXT("Native seconds round-trip through the cycle"), MythicMassGroundPose::Phase(Length * Pose.GaitPhase, Length), GaitTime);
    TestNearlyEqual(TEXT("Walk cycle"), MythicMassGroundPose::CycleLength(*FittedGait, {230.f,0.f}), 2.733333f, .001f);
    TestNearlyEqual(TEXT("Run cycle"), MythicMassGroundPose::CycleLength(*FittedGait, {500.f,0.f}), 1.9f, .001f);
    Pose.GaitPhase = .236f;
    Pose.IdlePhase = .8f;
    TestTrue(TEXT("Returning graph accepts native clocks"), Players.Seek(*FittedIdle, Pose));
    TestNearlyEqual(TEXT("Locomotion graph time is normalized"), GaitTime, .236f);
    TestNearlyEqual(TEXT("Idle graph time is in seconds"), IdleTime, FittedIdle->GetPlayLength() * .8f);
    TestNearlyEqual(TEXT("Fading graph player is untouched"), FadingTime, .409f);
    FAnimTickRecord OneShot = GaitRecord;
    OneShot.bLooping = false;
    Players.Consider(OneShot, *FittedIdle, *FittedGait);
    TestFalse(TEXT("A contributing one-shot preserves ordinary gameplay presentation"), Players.Read(*FittedIdle, Pose));
    TestFalse(TEXT("Unsupported gameplay cannot be phase-seeded"), Players.Seek(*FittedIdle, Pose));
    return true;
}
#endif
