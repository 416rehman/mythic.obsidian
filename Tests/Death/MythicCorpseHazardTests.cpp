#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SphereComponent.h"
#include "Engine/OverlapResult.h"
#include "Interaction/MythicInteractionComponent.h"
#include "Player/MythicCharacter_Player.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Death/MythicCorpseHazardSubsystem.h"
#include "World/Death/MythicCorpse.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "Tests/Combat/MythicStatusDamagePresentationTestTypes.h"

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
    TestTrue(TEXT("bounded sampling and registry"), Cfg.MaxActiveCorpses > 0
             && Cfg.MaxDiseaseTargetsPerCorpse > 0 && Cfg.MaxDiseaseCorpsesPerTick > 0);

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCarrionMapTest, "Mythic.Death.CarrionOnSlopes",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCarrionMapTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    const auto *Settings = UMythicWorldSimulationSettings::Get().TerritorySettings.LoadSynchronous();
    auto *Hazards = Fixture.World->GetSubsystem<UMythicCorpseHazardSubsystem>();
    auto *Body = Fixture.World->SpawnActor<AMythicCorpse>();
    if (!TestTrue(TEXT("The shipped grid and corpse hazards are available"), Settings && Hazards && Body)) return false;
    auto *Grid = NewObject<UMythicTerritoryGrid>(Fixture.World);
    Grid->Initialize(Settings);
    const FMythicCellCoord Home(Grid->GetWidth() / 2, Grid->GetHeight() / 2);
    const FVector Ground = Grid->CellToWorld(Home);
    const FVector Lift = FVector::UpVector * Grid->GetCellSize() * 2.;
    const float Expected = FMythicCorpseHazardRules::CarrionAttractiveness(
        static_cast<int32>(Body->GetDecompStage()), Hazards->GetConfig());
    TMap<FMythicCellCoord, float> Cells;
    Hazards->RegisterCorpse(Body);
    for (const auto &Location : {Ground + Lift, Ground - Lift}) {
        Body->SetActorLocation(Location);
        Hazards->CollectCarrion(*Grid, Cells);
        TestTrue(TEXT("Scavengers read the same source above and below sea level"), Expected > 0.f && Cells.FindRef(Home) == Expected);
        TestFalse(TEXT("Outside the carrion radius"), Cells.Contains(FMythicCellCoord(Home.X + 1, Home.Y + 1)));
    }
    Hazards->UnregisterCorpse(Body);
    Hazards->CollectCarrion(*Grid, Cells);
    return TestTrue(TEXT("No stale pressure after the source goes away"), Cells.IsEmpty());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCorpseReachTest, "Mythic.Arch.Interaction.CorpseReach",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCorpseReachTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    auto *Pawn = Fixture.World->SpawnActor<AMythicCharacter_Player>();
    auto *Body = Fixture.World->SpawnActor<AMythicCorpse>();
    const auto *Bounds = Body ? Body->FindComponentByClass<USphereComponent>() : nullptr;
    if (!Pawn || !Bounds) return false;

    const float Reach = GetDefault<UMythicInteractionComponent>()->InteractionRange;
    Body->SetActorLocation(Pawn->GetActorLocation() + FVector::ForwardVector * Reach);
    TestTrue(TEXT("A body at the prompt limit is in reach"),
        UMythicInteractionComponent::IsWithinInteractionRange(*Pawn, *Body) && Body->IsActorInRange(Pawn));
    Body->AddActorWorldOffset(FVector::ForwardVector * Bounds->GetScaledSphereRadius());
    TestFalse(TEXT("A body beyond prompt range cannot be searched or harvested"),
        UMythicInteractionComponent::IsWithinInteractionRange(*Pawn, *Body) || Body->IsActorInRange(Pawn));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCorpseSightTest, "Mythic.Arch.Interaction.CorpseSight",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCorpseSightTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    auto *World = Fixture.World;
    auto *Near = World->SpawnActor<AMythicCorpse>();
    auto *Far = World->SpawnActor<AMythicCorpse>();
    auto *Bounds = Near ? Near->FindComponentByClass<USphereComponent>() : nullptr;
    if (!Far || !Bounds) return false;
    const float Radius = Bounds->GetScaledSphereRadius();
    const FVector Center = Bounds->GetComponentLocation();
    const FVector Eye = Center + FVector::UpVector * (Radius * 2.f);
    const FVector Target = Center - FVector::UpVector * Radius;
    Far->SetActorLocation(Target);

    TArray<FOverlapResult> Contacts;
    World->OverlapMultiByChannel(Contacts, Center, FQuat::Identity, ECC_Visibility, FCollisionShape::MakeSphere(Radius));
    for (auto *Body : {Near, Far}) {
        TestTrue(TEXT("Both bodies can receive interaction focus"),
            Contacts.ContainsByPredicate([Body](const auto &Hit) { return Hit.GetActor() == Body; }));
    }
    FCollisionQueryParams Sight(SCENE_QUERY_STAT(MythicCorpseSight), true, Far);
    TestFalse(TEXT("The nearer prompt leaves the farther body visible"),
        World->LineTraceTestByChannel(Eye, Target, ECC_Visibility, Sight));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldExposureTest, "Mythic.Arch.Combat.Status.WorldExposure",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldExposureTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    auto *State = Fixture.World->SpawnActor<AMythicStatusDamageTestGameState>();
    auto *Corpse = Fixture.World->SpawnActor<AMythicCorpse>();
    if (!TestTrue(TEXT("the world owns its source and a physical corpse"), State && Corpse)) return false;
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
    if (!TestTrue(TEXT("the registry admits first exposure"),
                  Registry->ApplyWorldExposure(*Target, Disease, *Corpse, Early, Duration))) return false;
    const float EarlyPower = Target->GetNumericAttribute(Power);
    const float EarlyRegen = Target->GetNumericAttribute(Regen);
    if (!TestTrue(TEXT("resampling refreshes the existing stack at the new severity"),
                  Registry->ApplyWorldExposure(*Target, Disease, *Corpse, Late, Duration)
                  && Target->GetNumericAttribute(Power) < EarlyPower && Target->GetNumericAttribute(Regen) < EarlyRegen)) return false;
    FGameplayEffectQuery Query;
    Query.EffectDefinition = Disease->EffectToApply;
    const auto Handles = Target->GetActiveEffects(Query);
    if (!TestEqual(TEXT("exactly one penalty"), Handles.Num(), 1)) return false;
    const auto *Active = Target->GetActiveGameplayEffect(Handles[0]);
    if (!TestTrue(TEXT("the world applied it and the corpse caused it"), Active
        && Active->Spec.GetContext().GetOriginalInstigator() == State
        && Active->Spec.GetContext().GetEffectCauser() == Corpse)) return false;

    const float LatePower = Target->GetNumericAttribute(Power);
    const float LateRegen = Target->GetNumericAttribute(Regen);
    TArray<FMythicStatusSpill> Groups;
    if (!TestTrue(TEXT("body handoff stores severity and the world owner"), Registry->CaptureGroups(
        *Target, UMythicClockSubsystem::Now(*Fixture.World), Groups) && Groups.Num() == 1
        && Groups[0].bWorldSource && Groups[0].Level == Late && !Groups[0].Source.IsValid())) return false;
    if (!Registry->ClearCapturedGroups(*Target)) return false;
    Corpse->Destroy();
    const auto &Group = Groups[0];
    if (!TestTrue(TEXT("the original corpse need not survive the handoff"),
                  Registry->ResumeGroup(*Target, Group, Group.Remaining, Group.FirstPulse))) return false;
    TestEqual(TEXT("Power survives handoff"), Target->GetNumericAttribute(Power), LatePower);
    TestEqual(TEXT("regeneration survives handoff"), Target->GetNumericAttribute(Regen), LateRegen);
    return true;
}

#endif
