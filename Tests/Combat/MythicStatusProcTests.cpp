#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Settings/MythicCombatSettings.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusProcTest, "Mythic.Combat.Status.RegistryDriven",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusProcTest::RunTest(const FString &) {
    using namespace MythicCombat;
    FAbilityCombatFixture Fixture;
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    if (!TestNotNull(TEXT("the shipped status registry"), Registry)) return false;
    const auto Procs = Registry->GetOnHit();
    TArray<FGameplayEffectAttributeCaptureDefinition> Captures;
    UMythicStatusRegistry::AppendCaptures(Captures, EGameplayEffectAttributeCaptureSource::Source);
    UMythicStatusRegistry::AppendCaptures(Captures, EGameplayEffectAttributeCaptureSource::Target);
    const auto *Combat = GetDefault<UMythicCombatSettings>();
    const float Chance = Combat->ProbabilitySoftCap;
    if (!TestTrue(TEXT("authored source and resistance lanes can both qualify"),
                  Chance > 0.f && Combat->MaxStatusResistance > 0.f && !Procs.IsEmpty())) return false;

    TSet<uint32> Seen;
    for (const auto &Row : Procs) {
        const auto *Owner = Registry->FindStatus(Row.Type);
        if (!TestTrue(TEXT("each row owns a unique roll and a reachable gauge"),
                      Owner && !Seen.Contains(Row.RollId) && Registry->FindStatusByMeter(Row.Meter) == Owner
                      && Captures.RemoveSingle(Row.Chance) == 1 && Captures.RemoveSingle(Row.Resistance) == 1)) return false;
        Seen.Add(Row.RollId);
        auto *Source = Fixture.Combatant();
        auto *Target = Fixture.Combatant();
        Target->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), Combat->BasePoise);
        UMythicAttributeSet_Life::SeedHealth(*Target, Combat->BasePoise);
        Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), Combat->MinChipDamage);
        Source->SetNumericAttributeBase(Row.Chance.AttributeToCapture, Chance);
        auto Key = ReserveHit(Source->GetAvatarActor(), Target->GetAvatarActor());
        const auto Qualifies = [&] {
            const auto Rolls = FHitRolls(Key).Branch(Row.RollId);
            return RollSucceeds(DiminishProbability(Chance, Chance), Rolls.Roll(ERollLane::StatusProc))
                && !RollSucceeds(1.f - Combat->MaxStatusResistance, Rolls.Roll(ERollLane::ResistStatus));
        };
        while (!Qualifies() && Key.HitIndex < MAX_uint8) ++Key.HitIndex;
        if (!TestTrue(TEXT("a source roll qualifies against open resistance"), Qualifies())) return false;
        const auto Strike = [&](float Resistance) {
            Target->SetNumericAttributeBase(Row.Resistance.AttributeToCapture, Resistance);
            auto Handle = Source->MakeEffectContext();
            auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
            if (!Context) return false;
            Context->SourceRolls = Key;
            Context->HitRolls = Key;
            Context->DamageOrigin = GAS_HIT_ENVIRONMENT;
            const auto Calculate = Source->MakeOutgoingSpec(MythicWeaponDamage::GetCalculationEffectClass(), 1.f, Handle);
            const auto Apply = Source->MakeOutgoingSpec(MythicWeaponDamage::GetApplicationEffectClass(), 1.f, Handle);
            if (!Calculate.IsValid() || !Apply.IsValid()) return false;
            Source->ApplyGameplayEffectSpecToSelf(*Calculate.Data);
            if (!Context->HasIntent(Row.Type)) return false;
            Source->ApplyGameplayEffectSpecToTarget(*Apply.Data, Target);
            return Context->ResolvedDamage.bAccepted;
        };
        if (!TestTrue(*FString::Printf(TEXT("%s can be resisted"), *Row.Type.ToString()), Strike(Combat->MaxStatusResistance)
            && Target->GetSet<UMythicAttributeSet_Defense>()->ReadBuildup(Row.Meter) == 0.f)) return false;
        if (!TestTrue(*FString::Printf(TEXT("%s builds through GAS"), *Row.Type.ToString()), Strike(0.f)
            && Target->GetSet<UMythicAttributeSet_Defense>()->ReadBuildup(Row.Meter) > 0.f)) return false;
    }
    TestTrue(TEXT("every reflected capture is bound to a definition"), Captures.IsEmpty());
    return true;
}

#endif
