#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "Tests/Combat/MythicMassHit.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "GAS/MythicEffectContext.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicTags_Stats.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusProcTest, "Mythic.Combat.Status.RegistryDriven",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusProcTest::RunTest(const FString &) {
    using namespace MythicCombat;
    FAbilityCombatFixture Fixture;
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    if (!TestNotNull(TEXT("the shipped status registry"), Registry)) return false;
    const auto Procs = Registry->GetOnHit();
    auto Stats = UMythicStatusRegistry::GetStats();
    const auto *Combat = GetDefault<UMythicCombatSettings>();
    const float Chance = Combat->ProbabilitySoftCap;
    if (!TestTrue(TEXT("authored source and resistance lanes can both qualify"),
                  Chance > 0.f && Combat->MaxStatusResistance > 0.f && !Procs.IsEmpty())) return false;

    TSet<uint32> Seen;
    for (const auto &Row : Procs) {
        const auto *Owner = Registry->FindStatus(Row.Type);
        if (!TestTrue(TEXT("each row owns a unique roll and a reachable gauge"),
                      Owner && !Seen.Contains(Row.RollId) && Registry->FindStatusByMeter(Row.Meter) == Owner
                      && Stats.Chances.RemoveSingle(Row.Chance) == 1 && Stats.Resistances.RemoveSingle(Row.Resistance) == 1)) return false;
        Seen.Add(Row.RollId);
        auto *Source = Fixture.Combatant();
        auto *Target = Fixture.Combatant();
        Target->SetStatBase(STAT_MAX_HEALTH, Combat->BasePoise);
        UMythicCombatComponent::SeedHealth(*Target, Combat->BasePoise);
        Source->SetStatBase(STAT_DAMAGE_PER_HIT, Combat->MinChipDamage);
        Source->SetStatBase(Row.Chance, Chance);
        auto Key = ReserveHit(Source->GetAvatarActor(), Target->GetAvatarActor());
        const auto Qualifies = [&] {
            const auto Rolls = FHitRolls(Key).Branch(Row.RollId);
            return RollSucceeds(DiminishProbability(Chance, Chance), Rolls.Roll(ERollLane::StatusProc))
                && !RollSucceeds(1.f - Combat->MaxStatusResistance, Rolls.Roll(ERollLane::ResistStatus));
        };
        while (!Qualifies() && Key.HitIndex < MAX_uint8) ++Key.HitIndex;
        if (!TestTrue(TEXT("a source roll qualifies against open resistance"), Qualifies())) return false;
        const auto Strike = [&](float Resistance) {
            Target->SetStatBase(Row.Resistance, Resistance);
            auto Handle = Source->MakeEffectContext();
            auto *Context = Handle.Get();
            if (!Context) return false;
            Context->SourceRolls = Key;
            Context->HitRolls = Key;
            Context->DamageOrigin = GAS_HIT_DIRECTWEAPON;
            FMythicDamageCalculation::ResolveLiveSource(*Source, *Context, {});
            return Context->HasIntent(Row.Type) && MythicMassHit::ActorHitsActor(*Source, *Target->GetAvatarActor(), Handle)
                && Context->ResolvedDamage.bAccepted;
        };
        if (!TestTrue(*FString::Printf(TEXT("%s can be resisted"), *Row.Type.ToString()), Strike(Combat->MaxStatusResistance)
            && Target->ReadBuildup(Row.Meter) == 0.f)) return false;
        if (!TestTrue(*FString::Printf(TEXT("%s builds up"), *Row.Type.ToString()), Strike(0.f)
            && Target->ReadBuildup(Row.Meter) > 0.f)) return false;
    }
    TestTrue(TEXT("every on-hit chance is rolled for its status"), Stats.Chances.IsEmpty());
    return true;
}

#endif
