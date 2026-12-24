#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Death/MythicCorpseHazardSubsystem.h"
#include "World/Death/MythicCorpses.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Combat/MythicStatusDamagePresentationTestTypes.h"
#include "Tests/Combat/MythicTestBody.h"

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
        || !TestTrue(TEXT("World Simulation names an exposure"), Simulation->DiseaseStatus.IsValid())) {
        return false;
    }
    const auto &Row = Time->Cadences[Cadence];
    TestTrue(TEXT("cadence runs on both authority modes"), Row.IntervalSeconds > 0.
             && Row.BudgetFor(NM_DedicatedServer) > 0 && Row.BudgetFor(NM_ListenServer) > 0);
    TestTrue(TEXT("sickness lasts through the next sample"), Cfg.DiseaseDurationIntervals > 1.f);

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

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCarrionMapTest, "Mythic.Death.CarrionOnSlopes",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCarrionMapTest::RunTest(const FString &) {
    return RunNpcTest(*this, [](FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
        const auto *Hazards = Fixture.World->GetSubsystem<UMythicCorpseHazardSubsystem>();
        const auto &Grid = *Fixture.Living->GetTerritoryGrid();
        const FMythicCellCoord Home(Grid.GetWidth() / 2, Grid.GetHeight() / 2);
        const FVector Ground = Grid.CellToWorld(Home);
        const FVector Lift = FVector::UpVector * Grid.GetCellSize() * 2.;
        const float Expected = FMythicCorpseHazardRules::CarrionAttractiveness(
            static_cast<int32>(EMythicDecompStage::Fresh), Hazards->GetConfig());
        TMap<FMythicCellCoord, float> Cells;
        for (const auto &Location : {Ground + Lift, Ground - Lift}) {
            const auto Body = Fixture.LayBody(Location);
            if (!Test.TestTrue(TEXT("A body lies there"), Body.IsValid())) return false;
            Hazards->CollectCarrion(Grid, Cells);
            Test.TestTrue(TEXT("Scavengers read the same source above and below sea level"), Expected > 0.f && Cells.FindRef(Home) == Expected);
            Test.TestFalse(TEXT("Outside the carrion radius"), Cells.Contains(FMythicCellCoord(Home.X + 1, Home.Y + 1)));
            Fixture.Living->GetCorpses()->Remove(Body);
        }
        Hazards->CollectCarrion(Grid, Cells);
        return Test.TestTrue(TEXT("No stale pressure after the source goes away"), Cells.IsEmpty());
    });
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldExposureTest, "Mythic.Arch.Combat.Status.WorldExposure",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldExposureTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    auto *State = Fixture.World->SpawnActor<AMythicStatusDamageTestGameState>();
    if (!TestNotNull(TEXT("the world state that owns every exposure"), State)) return false;
    Fixture.World->SetGameState(State);
    const auto *Settings = GetDefault<UMythicWorldSimulationSettings>();
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Disease = Registry ? Registry->FindStatus(Settings->DiseaseStatus) : nullptr;
    const auto *Effect = Disease ? Disease->EffectToApply.GetDefaultObject() : nullptr;
    if (!TestTrue(TEXT("an exposure uses a finite, single target stack"), Effect && Disease->bWorldExposure
        && Effect->DurationPolicy == EGameplayEffectDurationType::HasDuration
        && Effect->GetStackingType() == EGameplayEffectStackingType::AggregateByTarget && Effect->StackLimitCount == 1
        && Effect->DurationMagnitude.GetSetByCallerFloat().DataTag == GAS_SETBYCALLER_STATUS_DURATION)) return false;

    const auto &Config = Settings->CorpseHazards;
    const float Early = FMythicCorpseHazardRules::DiseaseSeverity(static_cast<int32>(Config.DiseaseStartStage), Config);
    const float Late = FMythicCorpseHazardRules::DiseaseSeverity(FMythicCorpseHazardRules::MaxStageInt, Config);
    const auto &Power = UMythicAttributeSet_Offense::GetPowerAttribute();
    const auto &Regen = UMythicAttributeSet_Defense::GetHealthRegenRateAttribute();
    auto *Target = Fixture.Combatant();
    FMythicTestBody::Join(*Target);
    for (const auto &Attribute : {Power, Regen}) {
        const auto *Mod = Effect->Modifiers.FindByPredicate([&](const auto &Row) { return Row.Attribute == Attribute; });
        float Initial = 0.f, Severe = 0.f;
        if (!TestTrue(TEXT("each channel scales independently from severity"), Mod && Mod->ModifierOp == EGameplayModOp::Additive
            && Mod->ModifierMagnitude.GetStaticMagnitudeIfPossible(Early, Initial)
            && Mod->ModifierMagnitude.GetStaticMagnitudeIfPossible(Late, Severe) && Severe < Initial && Initial < 0.f)) return false;
        Target->SetNumericAttributeBase(Attribute, -Severe - Initial);
    }
    const auto *Time = GetDefault<UMythicClockSettings>();
    const int32 Index = Time->FindCadence(Settings->CorpseHazardCadenceId);
    if (!Time->Cadences.IsValidIndex(Index)) return false;
    const float Duration = static_cast<float>(Time->Cadences[Index].IntervalSeconds * Config.DiseaseDurationIntervals);
    FMythicCombatQueryHit Exposed;
    Exposed.Kind = EMythicCombatQueryHitKind::Actor;
    Exposed.Actor = Target->GetOwner();
    const auto Expose = [&](float Severity) {
        return UMythicStatusRegistry::ApplyWorldExposure(*Fixture.World, Exposed, Disease, Severity, Duration);
    };
    if (!TestTrue(TEXT("the registry admits first exposure"),
                  Expose(Early))) return false;
    const float EarlyPower = Target->GetNumericAttribute(Power);
    const float EarlyRegen = Target->GetNumericAttribute(Regen);
    if (!TestTrue(TEXT("resampling refreshes the existing stack at the new severity"),
                  Expose(Late)
                  && Target->GetNumericAttribute(Power) < EarlyPower && Target->GetNumericAttribute(Regen) < EarlyRegen)) return false;
    const auto Active = FMythicTestBody::FindStatuses(*Target, *Disease);
    if (!TestEqual(TEXT("exactly one penalty"), Active.Num(), 1)) return false;
    const auto &Context = Active[0].Spec.Data->GetContext();
    if (!TestTrue(TEXT("the world applied it and no actor caused it"),
        Context.GetOriginalInstigator() == State && !Context.GetEffectCauser())) return false;

    const float LatePower = Target->GetNumericAttribute(Power);
    const float LateRegen = Target->GetNumericAttribute(Regen);
    TArray<FMythicStatusSpill> Groups;
    if (!TestTrue(TEXT("body handoff stores severity and the world owner"), Registry->CaptureGroups(
        *Target, UMythicClockSubsystem::Now(*Fixture.World), Groups) && Groups.Num() == 1
        && Groups[0].bWorldSource && Groups[0].Level == Late && !Groups[0].Source.IsValid())) return false;
    if (!Registry->ClearCapturedGroups(*Target)) return false;
    const auto &Group = Groups[0];
    if (!TestTrue(TEXT("the next body takes the penalty over"),
                  Registry->ResumeGroup(*Target, Group, Group.Remaining, Group.FirstPulse))) return false;
    TestEqual(TEXT("Power survives handoff"), Target->GetNumericAttribute(Power), LatePower);
    TestEqual(TEXT("regeneration survives handoff"), Target->GetNumericAttribute(Regen), LateRegen);
    return true;
}

#endif
