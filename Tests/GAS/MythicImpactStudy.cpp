#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GameModes/GameState/MythicGameState.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/GAS/MythicPaymentStudy.h"
#include "Tests/GAS/MythicStatusStudy.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace MythicPaymentStudy {
using namespace MythicStatusStudy;

struct FImpact {
    FGameplayTag Origin;
    float Amount;
    float Shield;
    float Incoming = 1.f;
    float Armor = 0.f;
    float Dodge = 0.f;
    bool bInvincible = false;
    bool bFixed = false;
};

struct FImpactTrial {
    FCohort Group;
    FPayments Payments;
    UMythicAbilitySystemComponent *Source = nullptr;
    const UMythicCombatSettings &Settings = *GetDefault<UMythicCombatSettings>();
    const UGameplayEffect *Fixed = nullptr;
    const AMythicGameState *State = nullptr;
    TArray<FImpact> Cases;
    int32 Dodged = 0;
    int32 Refused = 0;
    int32 Shielded = 0;
    int32 Split = 0;
    int32 Wounded = 0;
    int32 Nullified = 0;

    bool Initialize(FAutomationTestBase &Test) {
        if (Settings.Poise.ForcePerPoint <= 0.f) return false;
        const float Amount = Settings.BasePoise / Settings.Poise.ForcePerPoint;
        if (!FMath::IsFinite(Amount) || Amount <= 0.f || !Payments.Compile()) return false;
        const auto Attack = GAS_HIT_NATURALATTACK.GetTag();
        Cases.Add({Attack, Amount, 0.f});
        Cases.Add({Attack, Amount, Amount * 2.f});
        Cases.Add({Attack, Amount, Amount / 2.f});
        Cases.Add({Attack, Amount, 0.f, 0.f});
        Cases.Add({Attack, Amount, 0.f, 1.f, 0.f, 0.f, true});
        Cases.Add({Attack, Settings.MinChipDamage / 2.f, 0.f});
        Cases.Add({Attack, Amount, 0.f, .5f, Settings.BasePoise});
        for (const auto &Entry : Settings.DamageOrigins) {
            if (Entry.Key == GAS_HIT_PERIODIC || Entry.Key == GAS_HIT_FALL || Entry.Key == GAS_HIT_SELF) continue;
            for (bool bProtected : {true, false}) {
                Cases.Add({Entry.Key, Amount, Amount / 4.f, .75f, Settings.BasePoise, 0.f, bProtected, true});
            }
        }
        Cases.Add({Attack, Amount, 0.f, 1.f, 0.f, Settings.MaxDodgeChance});
        if (auto *Class = Settings.FallDamageEffect.LoadSynchronous()) Fixed = Class->GetDefaultObject<UGameplayEffect>();
        if (!Test.TestTrue(TEXT("Authored fixed execution"), Fixed && Fixed->Executions.ContainsByPredicate([](const auto &Rule) {
            return Rule.CalculationClass.Get() == UMythicFixedDamage::StaticClass();
        }))) return false;
        const int32 Held = UMythicPopulationSettings::Get().HuskPool.HuskLimit(Group.Fixture.World->GetNetMode());
        if (!Group.Create(Cases.Num() + 1, Held)) return false;
        auto *Clock = Group.Fixture.World->GetSubsystem<UMythicClockSubsystem>();
        if (!Clock) return false;
        Clock->SetPaused(true);
        State = Group.Fixture.World->GetGameState<AMythicGameState>();
        Source = Reference(Group, Cases.Num());
        return State && Source && Group.CheckRecipients(Test);
    }

    bool Apply(FAutomationTestBase &Test, int32 Index) {
        const auto &Case = Cases[Index];
        const auto *Origin = Settings.DamageOrigins.Find(Case.Origin);
        if (!Origin || !Group.Matches(Index) || !Group.Matches(Cases.Num())) return false;
        const FMythicTargetDamageRules Rules{*Origin};
        auto *ASC = Reference(Group, Index);
        ASC->SetNumericAttributeBase(FDefense::GetMaxShieldAttribute(), Case.Shield);
        ASC->SetNumericAttributeBase(FDefense::GetShieldAttribute(), Case.Shield);
        ASC->SetNumericAttributeBase(FDefense::GetArmorAttribute(), Case.Armor);
        ASC->SetNumericAttributeBase(FDefense::GetIncomingDamageMultiplierAttribute(), Case.Incoming);
        ASC->SetNumericAttributeBase(FDefense::GetDodgeChanceAttribute(), Case.Dodge);
        if (Case.bInvincible) ASC->AddLooseGameplayTag(GAS_BUFF_INVINCIBLE);

        FBalance Balance;
        const float Health = ASC->GetNumericAttribute(FLife::GetHealthAttribute());
        if (!Payments.Initialize(Balance, Health, Case.Shield)) return false;
        const auto *Effect = Case.bFixed ? Fixed : MythicWeaponDamage::GetApplicationEffectClass().GetDefaultObject();
        auto Handle = Source->MakeEffectContext();
        auto *Hit = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
        if (!Hit || !Effect) return false;
        Hit->DamageOrigin = Case.Origin;
        MythicCombat::FHitRollKey Key{FGuid::NewDeterministicGuid(Effect->GetPathName(), Index + 1), uint32(Index)};
        if (Case.Dodge > 0.f) {
            while (MythicCombat::FHitRolls(Key).Roll(MythicCombat::ERollLane::Dodge) > Case.Dodge) ++Key.HitIndex;
        }
        Hit->HitRolls = Hit->SourceRolls = Key;
        if (!Case.bFixed) {
            auto Snapshot = MakeShared<FMythicAbilityActionSnapshot>();
            auto Data = MakeShared<FMythicAbilityActionSource>();
            const auto Outgoing = FOffense::GetOutgoingDamageMultiplierAttribute();
            Data->Stats.Add(Outgoing, Source->GetNumericAttribute(Outgoing));
            Snapshot->Source = Data;
            Snapshot->RolledDamage = Case.Amount;
            Hit->ActionSnapshot = Snapshot;
        }
        FGameplayEffectSpec Spec(Effect, Handle, 1.f);
        if (Case.bFixed) Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Case.Amount);
        if (!Source->ApplyGameplayEffectSpecToTarget(Spec, ASC).WasSuccessfullyApplied()) return false;

        const float Attempted = Rules.Scale(Case.Amount, Case.Incoming, 1.f);
        const bool bBlocked = Rules.Blocks(Case.bInvincible);
        const bool bDodge = !Case.bFixed && !bBlocked && MythicCombat::RollSucceeds(
            MythicCombat::ClampProbability(Case.Dodge, Settings.MaxDodgeChance),
            MythicCombat::FHitRolls(Key).Roll(MythicCombat::ERollLane::Dodge));
        const auto Payment = bBlocked || bDodge ? FMythicDamagePayment{} :
            Rules.Settle(Attempted, State->GetArmorMitigation(Case.Armor), Settings.MinChipDamage, Balance.GetShield());
        if (!Payments.Pay(Balance, Payment)) return false;
        const auto &Result = Hit->ResolvedDamage;
        if (bBlocked) ++Refused;
        else if (bDodge) ++Dodged;
        else if (Payment.Shield > 0.f && Payment.Health() > 0.f) ++Split;
        else if (Payment.Shield > 0.f) ++Shielded;
        else if (Payment.Health() > 0.f) ++Wounded;
        else ++Nullified;
        const bool bAccepted = !bBlocked && (!Case.bFixed || Payment.Total > 0.f);
        const FString Label = FString::Printf(TEXT("Impact %d %s"), Index, *Case.Origin.ToString());
        return Test.TestEqual(Label + TEXT(" accepted"), Result.bAccepted, bAccepted)
            && Test.TestEqual(Label + TEXT(" dodge"), Result.bDodged, bDodge)
            && Test.TestEqual(Label + TEXT(" absorbed"), Result.ShieldAbsorbed, Payment.Shield, UE_KINDA_SMALL_NUMBER)
            && Test.TestEqual(Label + TEXT(" loss"), Result.HealthLost, Health - Balance.GetHealth(), UE_KINDA_SMALL_NUMBER)
            && Test.TestEqual(Label + TEXT(" shield"), ASC->GetNumericAttribute(FDefense::GetShieldAttribute()), Balance.GetShield())
            && Test.TestEqual(Label + TEXT(" health"), ASC->GetNumericAttribute(FLife::GetHealthAttribute()), Balance.GetHealth());
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPaymentStudy, "Mythic.GAS.MassExperiment.Impact",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPaymentStudy::RunTest(const FString &) {
    MythicPaymentStudy::FImpactTrial Trial;
    if (!TestTrue(TEXT("Load impact rules"), Trial.Initialize(*this))) return false;
    for (int32 I = 0; I < Trial.Cases.Num(); ++I) {
        if (!TestTrue(FString::Printf(TEXT("Compare impact %d"), I), Trial.Apply(*this, I))) return false;
    }
    AddInfo(FString::Printf(TEXT("ImpactStudy cases=%d dodged=%d refused=%d shielded=%d split=%d wounded=%d nullified=%d"),
        Trial.Cases.Num(), Trial.Dodged, Trial.Refused, Trial.Shielded, Trial.Split, Trial.Wounded, Trial.Nullified));
    return TestTrue(TEXT("Observed each outcome"), Trial.Dodged && Trial.Refused && Trial.Shielded && Trial.Split && Trial.Wounded && Trial.Nullified);
}

#endif
