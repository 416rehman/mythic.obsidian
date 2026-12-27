#include "Misc/AutomationTest.h"
#include "Stats/MythicTags_Stats.h"
#include "GAS/Effects/MythicEffect.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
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
#include "Tests/World/MythicInfluenceStudy.h"
#include "World/Influence/MythicInfluenceSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBodyInfluencesTest, "Mythic.Death.BodyInfluences",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBodyInfluencesTest::RunTest(const FString &) {
#if WITH_EDITOR
    TArray<FText> Problems;
    GetDefault<UMythicWorldSimulationSettings>()->FindInfluenceProblems(Problems);
    for (const auto &Problem : Problems) AddError(Problem.ToString());
#endif
    const auto *Disease = MythicInfluenceStudy::FindFromBody(TAG_Influence_Disease);
    const auto *Filth = MythicInfluenceStudy::FindFromBody(TAG_Influence_Filth);
    const auto *Carrion = MythicInfluenceStudy::FindFromBody(TAG_Influence_Carrion);
    if (!TestTrue(TEXT("a body sickens, spoils food and draws scavengers"), Disease && Filth && Carrion)) return false;
    TestTrue(TEXT("only a rotten body sickens, and bones most of all"),
        Disease->Fresh == 0.f && Disease->Bloated == 0.f && Disease->Decayed > 0.f && Disease->Skeletal > Disease->Decayed);
    TestTrue(TEXT("a body spoils less food with every stage"),
        Filth->Fresh > Filth->Bloated && Filth->Bloated > Filth->Decayed && Filth->Decayed > Filth->Skeletal);
    TestTrue(TEXT("scavengers like it best half rotten and leave bones alone"),
        Carrion->Bloated > Carrion->Fresh && Carrion->Bloated >= Carrion->Decayed && Carrion->Skeletal == 0.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCarrionMapTest, "Mythic.Death.CarrionOnSlopes",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCarrionMapTest::RunTest(const FString &) {
    return RunNpcTest(*this, [](FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
        const auto &Grid = *Fixture.Living->GetTerritoryGrid();
        const FMythicCellCoord Home(Grid.GetWidth() / 2, Grid.GetHeight() / 2);
        const FVector Ground = Grid.CellToWorld(Home);
        const FVector Lift = FVector::UpVector * Grid.GetCellSize() * 2.;
        const auto *Row = MythicInfluenceStudy::FindFromBody(TAG_Influence_Carrion);
        const auto Read = [&](const FVector &Place) { return UMythicInfluenceSubsystem::Read(*Fixture.World)->TotalOnMap(TAG_Influence_Carrion, Place); };
        for (const auto &Location : {Ground + Lift, Ground - Lift}) {
            const auto Body = Fixture.LayBody(Location);
            if (!Test.TestTrue(TEXT("A body lies there"), Body.IsValid() && Row)) return false;
            Test.TestTrue(TEXT("Scavengers read the same source above and below sea level"), Row->Fresh > 0.f && Read(Ground) == Row->Fresh);
            Test.TestEqual(TEXT("Nothing beyond its reach"), Read(Ground + FVector(Row->Radius * 1.01, 0., 0.)), 0.f);
            Fixture.Living->GetCorpses()->Remove(Body);
        }
        return Test.TestEqual(TEXT("Nothing is left after the body goes away"), Read(Ground), 0.f);
    });
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldExposureTest, "Mythic.Arch.Combat.Status.WorldExposure",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldExposureTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    auto *State = Fixture.World->SpawnActor<AMythicStatusDamageTestGameState>();
    if (!TestNotNull(TEXT("the world state that owns every exposure"), State)) return false;
    Fixture.World->SetGameState(State);
    const auto *Rule = MythicInfluenceStudy::FindRule(TAG_Influence_Disease);
    const auto *Spread = MythicInfluenceStudy::FindFromBody(TAG_Influence_Disease);
    if (!TestTrue(TEXT("bodies spread a disease"), Rule && Spread)) return false;
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Disease = Registry ? Registry->FindStatus(Rule->Status) : nullptr;
    const auto *Effect = Disease ? Disease->EffectToApply.GetDefaultObject() : nullptr;
    if (!TestTrue(TEXT("an exposure uses a finite, single target stack"), Effect && Disease->bWorldExposure
        && Effect->Lifetime == EMassEffectLifetime::Timed
        && Effect->Stacking == EMassEffectGrouping::Target && Effect->StackLimit == 1
        && Effect->Duration.GetSuppliedTag() == GAS_SETBYCALLER_STATUS_DURATION)) return false;

    const float Early = Spread->Decayed;
    const float Late = Spread->Skeletal;
    auto *Target = Fixture.Combatant();
    FMythicTestBody::Join(*Target);
    const FMythicStat Power = STAT_POWER, Regen = STAT_HEALTH_REGEN_RATE;
    for (const auto &Attribute : {Power, Regen}) {
        const auto *Mod = Effect->Modifiers.FindByPredicate([&](const auto &Row) { return Row.Stat == Attribute; });
        float Initial = 0.f, Severe = 0.f;
        if (!TestTrue(TEXT("each channel scales independently from severity"), Mod && Mod->Operation == EMassAbilityOperation::AddBase
            && Mod->Amount.ReadNumber(Early, Initial)
            && Mod->Amount.ReadNumber(Late, Severe) && Severe < Initial && Initial < 0.f)) return false;
        Target->SetStatBase(Attribute, -Severe - Initial);
    }
    FMythicCombatQueryHit Exposed;
    Exposed.Kind = EMythicCombatQueryHitKind::Actor;
    Exposed.Actor = Target->GetOwner();
    const auto Expose = [&](float Severity) {
        return UMythicStatusRegistry::ApplyWorldExposure(*Fixture.World, Exposed, Disease, Severity, Rule->StatusSeconds);
    };
    if (!TestTrue(TEXT("the registry admits first exposure"),
                  Expose(Early))) return false;
    const float EarlyPower = Target->GetStat(Power);
    const float EarlyRegen = Target->GetStat(Regen);
    if (!TestTrue(TEXT("resampling refreshes the existing stack at the new severity"),
                  Expose(Late)
                  && Target->GetStat(Power) < EarlyPower && Target->GetStat(Regen) < EarlyRegen)) return false;
    const auto Active = FMythicTestBody::FindStatuses(*Target, *Disease);
    if (!TestEqual(TEXT("exactly one penalty"), Active.Num(), 1)) return false;
    const auto &Context = Active[0].Spec->Context;
    if (!TestTrue(TEXT("the world applied it and no actor caused it"),
        Context.GetInstigator() == State && !Context.GetEffectCauser())) return false;

    const float LatePower = Target->GetStat(Power);
    const float LateRegen = Target->GetStat(Regen);
    TArray<FMythicStatusSpill> Groups;
    if (!TestTrue(TEXT("body handoff stores severity and the world owner"), Registry->CaptureGroups(
        *Target, UMythicClockSubsystem::Now(*Fixture.World), Groups) && Groups.Num() == 1
        && Groups[0].bWorldSource && Groups[0].Level == Late && !Groups[0].Source.IsValid())) return false;
    if (!Registry->ClearCapturedGroups(*Target)) return false;
    const auto &Group = Groups[0];
    if (!TestTrue(TEXT("the next body takes the penalty over"),
                  Registry->ResumeGroup(*Target, Group, Group.Remaining, Group.FirstPulse))) return false;
    TestEqual(TEXT("Power survives handoff"), Target->GetStat(Power), LatePower);
    TestEqual(TEXT("regeneration survives handoff"), Target->GetStat(Regen), LateRegen);
    return true;
}

#endif
