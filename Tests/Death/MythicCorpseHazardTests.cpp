#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Death/MythicCorpseHazardSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCorpseHazardTest,
    "Mythic.Death.CorpseHazard",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCorpseHazardTest::RunTest(const FString &Parameters) {
    using Rules = FMythicCorpseHazardRules;

    constexpr int32 Fresh = static_cast<int32>(EMythicDecompStage::Fresh);
    constexpr int32 Bloated = static_cast<int32>(EMythicDecompStage::Bloated);
    constexpr int32 Decayed = static_cast<int32>(EMythicDecompStage::Decayed);
    constexpr int32 Skeletal = static_cast<int32>(EMythicDecompStage::Skeletal);

    const auto *Simulation = GetDefault<UMythicWorldSimulationSettings>();
    const auto &Cfg = Simulation->CorpseHazards;
    const auto *Time = GetDefault<UMythicClockSettings>();
    const int32 Cadence = Time->FindCadence(Simulation->CorpseHazardCadenceId);
    if (!TestTrue(TEXT("Clock owns the disease cadence"), Time->Cadences.IsValidIndex(Cadence))
        || !TestNotNull(TEXT("World Simulation resolves a disease class"), Simulation->DiseaseEffectClass.Get())) {
        return false;
    }
    const auto &Row = Time->Cadences[Cadence];
    TestTrue(TEXT("cadence runs on both authority modes"), Row.IntervalSeconds > 0.
             && Row.BudgetFor(NM_DedicatedServer) > 0 && Row.BudgetFor(NM_ListenServer) > 0);
    TestTrue(TEXT("sickness lasts through the next sample"), Cfg.DiseaseDurationIntervals > 1.f);
    TestTrue(TEXT("bounded sampling and registry"), Cfg.MaxActiveCorpses > 0
             && Cfg.MaxDiseaseTargetsPerCorpse > 0 && Cfg.MaxDiseaseCorpsesPerTick > 0);

    const auto *Effect = Simulation->DiseaseEffectClass.GetDefaultObject();
    if (!TestTrue(TEXT("shipped disease has a duration and two modifiers"),
                  Effect->DurationPolicy == EGameplayEffectDurationType::HasDuration && Effect->Modifiers.Num() == 2)) {
        return false;
    }
    TestEqual(TEXT("duration binding"), Effect->DurationMagnitude.GetSetByCallerFloat().DataName, Cfg.DurationMagnitude);
    TestEqual(TEXT("power binding"), Effect->Modifiers[0].ModifierMagnitude.GetSetByCallerFloat().DataName, Cfg.PowerMagnitude);
    TestEqual(TEXT("regen binding"), Effect->Modifiers[1].ModifierMagnitude.GetSetByCallerFloat().DataName, Cfg.RegenMagnitude);

    {
        const float FreshNear = Rules::SanitationPenalty(Fresh, 0.0f, Cfg);
        TestTrue(TEXT("fresh + near → high penalty"), FreshNear > 0.0f);
        TestEqual(TEXT("fresh + zero distance → full SanitationPerFreshCorpse"), FreshNear, Cfg.SanitationPerFreshCorpse);

        TestEqual(TEXT("fresh at radius → 0"), Rules::SanitationPenalty(Fresh, Cfg.SanitationRadius, Cfg), 0.0f);
        TestEqual(TEXT("fresh beyond radius → 0"), Rules::SanitationPenalty(Fresh, Cfg.SanitationRadius * 2.0f, Cfg), 0.0f);

        const float SkeletalNear = Rules::SanitationPenalty(Skeletal, 0.0f, Cfg);
        TestTrue(TEXT("skeletal near < fresh near"), SkeletalNear < FreshNear);
        TestTrue(TEXT("skeletal near still > 0"), SkeletalNear > 0.0f);

        float PrevPenalty = Rules::SanitationPenalty(Fresh, 0.0f, Cfg);
        for (float D = 0.0f; D <= Cfg.SanitationRadius + 500.0f; D += 100.0f) {
            const float Cur = Rules::SanitationPenalty(Fresh, D, Cfg);
            TestTrue(*FString::Printf(TEXT("penalty non-increasing @dist %.0f"), D), Cur <= PrevPenalty + KINDA_SMALL_NUMBER);
            PrevPenalty = Cur;
        }

        float PrevStagePenalty = Rules::SanitationPenalty(Fresh, 100.0f, Cfg);
        for (int32 S = Bloated; S <= Skeletal; ++S) {
            const float Cur = Rules::SanitationPenalty(S, 100.0f, Cfg);
            TestTrue(*FString::Printf(TEXT("penalty non-increasing @stage %d"), S), Cur <= PrevStagePenalty + KINDA_SMALL_NUMBER);
            PrevStagePenalty = Cur;
        }

        auto NoRadius = Cfg;
        NoRadius.SanitationRadius = 0.0f;
        TestEqual(TEXT("zero radius → 0 penalty"), Rules::SanitationPenalty(Fresh, 0.0f, NoRadius), 0.0f);
    }

    {
        TestEqual(TEXT("Fresh → 0 severity"), Rules::DiseaseSeverity(Fresh, Cfg), 0.0f);
        TestEqual(TEXT("Bloated → 0 severity"), Rules::DiseaseSeverity(Bloated, Cfg), 0.0f);
        TestFalse(TEXT("Fresh → no disease emit"), Rules::ShouldEmitDisease(Fresh, Cfg));
        TestFalse(TEXT("Bloated → no disease emit"), Rules::ShouldEmitDisease(Bloated, Cfg));

        const float DecayedSev = Rules::DiseaseSeverity(Decayed, Cfg);
        TestTrue(TEXT("Decayed → emits disease"), Rules::ShouldEmitDisease(Decayed, Cfg));
        TestEqual(TEXT("Decayed severity == PerStage"), DecayedSev, Cfg.DiseaseSeverityPerStage);

        const float SkeletalSev = Rules::DiseaseSeverity(Skeletal, Cfg);
        TestTrue(TEXT("Skeletal severity > Decayed severity (rising)"), SkeletalSev > DecayedSev);
        TestTrue(TEXT("Skeletal → emits disease"), Rules::ShouldEmitDisease(Skeletal, Cfg));

        float PrevSev = Rules::DiseaseSeverity(Fresh, Cfg);
        for (int32 S = Bloated; S <= Skeletal; ++S) {
            const float Cur = Rules::DiseaseSeverity(S, Cfg);
            TestTrue(*FString::Printf(TEXT("severity non-decreasing @stage %d"), S), Cur >= PrevSev - KINDA_SMALL_NUMBER);
            PrevSev = Cur;
        }

        auto EarlyStart = Cfg;
        EarlyStart.DiseaseStartStage = EMythicDecompStage::Bloated;
        TestTrue(TEXT("start=Bloated → Bloated emits"), Rules::ShouldEmitDisease(Bloated, EarlyStart));
        TestFalse(TEXT("start=Bloated → Fresh still doesn't emit"), Rules::ShouldEmitDisease(Fresh, EarlyStart));
    }

    {
        const float A_Fresh = Rules::CarrionAttractiveness(Fresh, Cfg);
        const float A_Bloated = Rules::CarrionAttractiveness(Bloated, Cfg);
        const float A_Decayed = Rules::CarrionAttractiveness(Decayed, Cfg);
        const float A_Skeletal = Rules::CarrionAttractiveness(Skeletal, Cfg);

        const float MidPeak = FMath::Max(A_Bloated, A_Decayed);
        TestTrue(TEXT("mid-decay peak > fresh"), MidPeak > A_Fresh);
        TestTrue(TEXT("mid-decay peak > skeletal"), MidPeak > A_Skeletal);

        TestEqual(TEXT("skeletal → 0 attractiveness"), A_Skeletal, 0.0f);
        TestTrue(TEXT("bloated is the single peak"), A_Bloated >= A_Decayed && A_Bloated > A_Fresh);

        auto Scaled = Cfg;
        Scaled.CarrionAttractPerStage *= 2.0f;
        TestEqual(TEXT("attractiveness scales with CarrionAttractPerStage"),
                  Rules::CarrionAttractiveness(Bloated, Scaled), 2.0f * A_Bloated);
    }

    {
        const auto PickEviction = [](const TArray<float> &Ages, const TArray<bool> &Locked) {
            return Rules::PickEvictIndex(Ages.Num(), [&](int32 Index) {
                return Locked.IsValidIndex(Index) && Locked[Index] ? -1.f : Ages[Index];
            });
        };
        const int32 Cap = Cfg.MaxActiveCorpses;
        TestFalse(TEXT("under cap ? no evict"), Rules::ShouldEvictForCap(Cap - 1, Cap));
        TestFalse(TEXT("at cap ? no evict"), Rules::ShouldEvictForCap(Cap, Cap));
        TestTrue(TEXT("over cap ? evict"), Rules::ShouldEvictForCap(Cap + 1, Cap));
        TestFalse(TEXT("cap 0 disables"), Rules::ShouldEvictForCap(1000, 0));
        TestFalse(TEXT("negative cap disables"), Rules::ShouldEvictForCap(1000, -5));

        {
            const TArray<float> Ages = {10.0f, 300.0f, 45.0f};
            const TArray<bool> NoneLocked = {false, false, false};
            TestEqual(TEXT("picks the oldest (largest age)"), PickEviction(Ages, NoneLocked), 1);
        }

        {
            const TArray<float> Ages = {10.0f, 300.0f, 45.0f};
            const TArray<bool> OldestLocked = {false, true, false};
            TestEqual(TEXT("skips a locked oldest ? next-oldest unlocked"), PickEviction(Ages, OldestLocked), 2);
        }

        {
            const TArray<float> Ages = {10.0f, 300.0f};
            const TArray<bool> AllLocked = {true, true};
            TestEqual(TEXT("all locked ? INDEX_NONE"), PickEviction(Ages, AllLocked), static_cast<int32>(INDEX_NONE));
        }

        {
            const TArray<float> Empty;
            const TArray<bool> EmptyLocks;
            TestEqual(TEXT("empty ? INDEX_NONE"), PickEviction(Empty, EmptyLocks), static_cast<int32>(INDEX_NONE));
        }

        {
            const TArray<float> Ties = {50.0f, 50.0f, 50.0f};
            const TArray<bool> NoneLocked = {false, false, false};
            TestEqual(TEXT("age ties ? lowest index"), PickEviction(Ties, NoneLocked), 0);
        }

        {
            const TArray<float> Ages = {5.0f, 900.0f};
            const TArray<bool> ShortLocks;
            TestEqual(TEXT("missing lock entries ? unlocked"), PickEviction(Ages, ShortLocks), 1);
        }

        {
            const bool bOpen1 = false, bChannelLocked1 = true;
            const TArray<float> Ages = {10.0f, 900.0f, 300.0f};
            const TArray<bool> Locked = {false, bOpen1 || bChannelLocked1, false};
            TestEqual(TEXT("channel-locked (skinning) oldest is protected → next-oldest unlocked evicts"),
                      PickEviction(Ages, Locked), 2);
        }
        {
            const TArray<float> Ages = {120.0f, 900.0f};
            const TArray<bool> Locked = {true, false || true};
            TestEqual(TEXT("all bodies open-or-channel-locked → INDEX_NONE (cap yields)"),
                      PickEviction(Ages, Locked), static_cast<int32>(INDEX_NONE));
        }
    }

    return true;
}

#endif
