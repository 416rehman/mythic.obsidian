#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GameModes/GameState/MythicGameState.h"
#include "GAS/Combat/MythicImpactRules.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicStatDiminishing.h"
#include "MassAbilitySet.h"
#include "MassCommonFragments.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/GAS/MythicModifierTrial.h"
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
    bool bBehind = false;
};

struct FImpactExecution {
    enum EEffect { ShieldFirst, Bypass, EffectCount };
    FMassAbilityProgram Program;
    FEffectRuntime Effects{Program};

    bool Compile(const UMythicItemizationDataRegistrySubsystem &Registry, FText &Error) {
        const FGameplayAttribute Attributes[]{FDefense::GetShieldAttribute(), FLife::GetHealthAttribute()};
        static_assert(UE_ARRAY_COUNT(Attributes) == FBalance::Count);
        FMassAbilityParameter Profile[FBalance::Count];
        for (int32 I = 0; I < FBalance::Count; ++I) {
            const auto &Attribute = Attributes[I];
            const auto *Stat = Registry.FindStat(Attribute);
            const auto *Set = Attribute.GetAttributeSetClass()->GetDefaultObject<UMythicAttributeSet>();
            const auto *Pair = Set->FindBoundedPairByCurrent(Attribute);
            if (!Stat || !Pair) {
                Error = FText::FromString(FString::Printf(TEXT("Missing stat or bounds for %s."), *Attribute.GetName()));
                return false;
            }
            Profile[I].Key = Stat->StatTag;
            Profile[I].Minimum = {EMassAbilityLimitMode::Fixed, Pair->CurrentFloor, {}, true};
        }

        const auto Debit = [](FGameplayTag Key) {
            return FMassEffectOutput{Key, EMassAbilityOperation::AddBase, -1.f, {}, {}, true};
        };
        FMassEffectSpec Specs[EffectCount];
        Specs[ShieldFirst].Calculation = UMassAbilityConsumeInOrder::StaticClass();
        Specs[ShieldFirst].Outputs = {Debit(Profile[FBalance::Shield].Key), {Profile[FBalance::Health].Key}};
        Specs[Bypass].Outputs = {Debit(Profile[FBalance::Health].Key)};
        return Program.Compile(Profile, {}, Error, Specs) && Effects.Compile(Specs, Error);
    }

    bool Pay(FBalance &Balance, FParticipant Source, FParticipant Target, uint64 Incident, bool bShield, float Total) {
        if (Total <= 0.f) return true;
        const FEffectRequest Request{bShield ? ShieldFirst : Bypass, Source, Target, Incident, 1, Total};
        if (Effects.Apply(Request, Balance.Values) != EEffectResult::Applied) return false;
        FEffectDelivery Due;
        FGameplayTag Signal;
        if (!Effects.Poll(FTimespan::Zero(), Due) || Due.Get().Change != EEffectChange::Executed) return false;
        const auto &Spec = Due.Get().Effect.Spec;
        return Spec.Context == Incident && Spec.Source == Source && Spec.Target == Target
            && Effects.Resolve(Due, {Balance.Values, {}}, {}, [](int32, float &) { return true; }, Signal)
            && !Effects.Poll(FTimespan::Zero(), Due);
    }
};

struct FImpactTrial {
    FCohort &Group;
    FImpactExecution Payments;
    TUniquePtr<FAbilityLoadout> Kit;
    FMythicImpactRules Contact;
    static constexpr float CriticalScale = 2.f;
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

    bool Initialize(FAutomationTestBase &Test, const UMythicItemizationDataRegistrySubsystem &Registry) {
        if (Settings.Poise.ForcePerPoint <= 0.f) return false;
        const float Amount = Settings.BasePoise / Settings.Poise.ForcePerPoint;
        if (!FMath::IsFinite(Amount) || Amount <= 0.f) return false;
        FText Error;
        if (!Payments.Compile(Registry, Error)) {
            Test.AddError(FString::Printf(TEXT("Cannot compile impact payments. %s"), *Error.ToString()));
            return false;
        }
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
        Cases.Add({Attack, Amount, .5f * Amount, 1.f, 0.f, 0.f, false, false, true});
        Cases.Add({Attack, Amount, 0.f, 1.f, 0.f, 0.f, true, false, true});
        Cases.Add({Attack, Amount, 0.f, 1.f, 0.f, Settings.MaxDodgeChance, false, false, true});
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
        auto *Item = NewObject<UMassAbilitySet>();
        auto &Rule = Item->Outcomes.AddDefaulted_GetRef();
        Rule.Outcome = GAS_HIT_CRITICAL;
        Rule.Tests.Add({GAS_MEASURE_IMPACT_FACING, EMassMeasureComparison::Below});
        const FAbilitySetSource Equipment{FGuid(1, 0, 0, 0), Item};
        Kit = FAbilityLoadout::Compile(*NewObject<UMassAbilityProfile>(), MakeArrayView(&Equipment, 1), Error);
        FMassAbilityWorkspace Work;
        return State && Source && Group.CheckRecipients(Test) && Kit
            && Kit->Give(Participant(Group, Cases.Num()), Equipment.Id, {}, Work).IsValid();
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
        Balance.Values[FBalance::Health] = {Health, Health};
        Balance.Values[FBalance::Shield] = {Case.Shield, Case.Shield};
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
            Data->Stats.Add(FOffense::GetCriticalHitDamageAttribute(), CriticalScale);
            const auto &Frame = Group.Manager->GetFragmentDataChecked<FTransformFragment>(Group.Subjects[Index].Entity).GetTransform();
            const FVector Direction = Frame.GetRotation().GetForwardVector() * (Case.bBehind ? -Group.Radius : Group.Radius);
            FMassAbilityContext Context;
            Context.Action.AddTag(Case.Origin);
            if (!Contact.Evaluate(*Kit, Participant(Group, Cases.Num()), Participant(Group, Index), Context,
                    Frame.GetLocation() + Direction, Frame)) return false;
            for (const auto &[Tag, Choice] : Contact.Decisions.All()) Hit->SetIntent(Tag, Choice.Guaranteed());
            Snapshot->Source = Data;
            Snapshot->RolledDamage = Case.Amount;
            Hit->ActionSnapshot = Snapshot;
        }
        FGameplayEffectSpec Spec(Effect, Handle, 1.f);
        if (Case.bFixed) Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Case.Amount);
        if (!Source->ApplyGameplayEffectSpecToTarget(Spec, ASC).WasSuccessfullyApplied()) return false;

        if (!Test.TestEqual(TEXT("The damage execution keeps the item's decision"), Hit->IsCriticalHit(), Case.bBehind)) return false;
        const float Factor = Case.bBehind ? FMythicStatDiminishingRules::ApplyToBonus(
            Settings.StatDiminishing, FOffense::GetCriticalHitDamageAttribute(), CriticalScale) : 1.f;
        const float Attempted = Rules.Scale(Case.Amount * Factor, Case.Incoming, 1.f);
        const bool bBlocked = Rules.Blocks(Case.bInvincible);
        const bool bDodge = !Case.bFixed && !bBlocked && MythicCombat::RollSucceeds(
            MythicCombat::ClampProbability(Case.Dodge, Settings.MaxDodgeChance),
            MythicCombat::FHitRolls(Key).Roll(MythicCombat::ERollLane::Dodge));
        const auto Payment = bBlocked || bDodge ? FMythicDamagePayment{} :
            Rules.Settle(Attempted, State->GetArmorMitigation(Case.Armor), Settings.MinChipDamage, Balance.GetShield());
        if (!Payments.Pay(Balance, Participant(Group, Cases.Num()), Participant(Group, Index), uint64(Index) + 1,
                Origin->bShield, Payment.Total)) return false;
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

bool CompareImpacts(FAutomationTestBase &Test, FCohort &Group, const UMythicItemizationDataRegistrySubsystem &Registry) {
    FImpactTrial Trial{Group};
    if (!Test.TestTrue(TEXT("Load impact rules"), Trial.Initialize(Test, Registry))) return false;
    for (int32 I = 0; I < Trial.Cases.Num(); ++I) {
        if (!Test.TestTrue(FString::Printf(TEXT("Compare impact %d"), I), Trial.Apply(Test, I))) return false;
    }
    Test.AddInfo(FString::Printf(TEXT("ImpactStudy cases=%d dodged=%d refused=%d shielded=%d split=%d wounded=%d nullified=%d"),
        Trial.Cases.Num(), Trial.Dodged, Trial.Refused, Trial.Shielded, Trial.Split, Trial.Wounded, Trial.Nullified));
    return Test.TestTrue(TEXT("Observed each outcome"), Trial.Dodged && Trial.Refused && Trial.Shielded && Trial.Split && Trial.Wounded && Trial.Nullified);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPaymentStudy, "Mythic.GAS.MassExperiment.Impact",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPaymentStudy::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStatStudy(*this, &MythicPaymentStudy::CompareImpacts));
    return true;
}

#endif
