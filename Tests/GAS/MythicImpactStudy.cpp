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

struct FCombination {
    bool bNatural = false;
    bool bProtected = false;
    bool bBonus = false;
};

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
    FCombination Gear{};
    bool bOverkill = false;
};

bool FImpactExecution::Describe(const UMythicItemizationDataRegistrySubsystem &Registry, TArray<FMassAbilityParameter> &Profile,
        TArray<FMassEffectSpec> &Specs, FText &Error) {
    const FGameplayAttribute Attributes[]{FDefense::GetShieldAttribute(), FLife::GetHealthAttribute()};
    static_assert(UE_ARRAY_COUNT(Attributes) == FBalance::Count);
    Profile.SetNum(FBalance::Count);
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
    Specs.SetNum(EffectCount);
    Specs[ShieldFirst].Calculation = UMassAbilityConsumeInOrder::StaticClass();
    Specs[ShieldFirst].Outputs = {Debit(Profile[FBalance::Shield].Key), {Profile[FBalance::Health].Key}};
    Specs[Bypass].Outputs = {Debit(Profile[FBalance::Health].Key)};
    return true;
}

bool FImpactExecution::Compile(const UMythicItemizationDataRegistrySubsystem &Registry, FText &Error) {
    TArray<FMassAbilityParameter> Profile;
    TArray<FMassEffectSpec> Specs;
    return Describe(Registry, Profile, Specs, Error) && Program.Compile(Profile, {}, Error, Specs) && Effects.Compile(Specs, Error);
}

bool FImpactExecution::Pay(FBalance &Balance, FParticipant Source, FParticipant Target, uint64 Incident, bool bShield, float Total) {
    return Pay({Balance.Values, {}}, Source, Target, Incident, bShield, Total, nullptr);
}

bool FImpactExecution::Pay(FMassAbilityRows Rows, FParticipant Source, FParticipant Target, uint64 Incident,
        bool bShield, float Total, TArray<FEffectSpend> *Receipts) {
    if (Total <= 0.f) {
        if (Receipts) Receipts->Reset();
        return true;
    }
    const FEffectRequest Request{bShield ? ShieldFirst : Bypass, Source, Target, Incident, 1, Total};
    if (Effects.Apply(Request, Rows.Values) != EEffectResult::Applied) return false;
    FEffectDelivery Due;
    FGameplayTag Signal;
    if (!Effects.Poll(Effects.GetTime(), Due) || Due.Get().Change != EEffectChange::Executed) return false;
    const auto &Spec = Due.Get().Effect.Spec;
    return Spec.Context == Incident && Spec.Source == Source && Spec.Target == Target
        && Effects.Resolve(Due, Rows, {}, [](int32, float &) { return true; }, Signal, Receipts)
        && !Effects.Poll(Effects.GetTime(), Due);
}

float FImpactExecution::Multiplier(const UMythicCombatSettings &Settings) {
    return FMythicStatDiminishingRules::ApplyToBonus(
        Settings.StatDiminishing, FOffense::GetCriticalHitDamageAttribute(), CriticalScale);
}

struct FDamageNotice {
    int32 Count = 0;
    float Total = 0.f;
    float Lost = 0.f;
    float Absorbed = 0.f;

    FDelegateHandle Listen(UAbilitySystemComponent &ASC, FGameplayTag Tag) {
        return ASC.GenericGameplayEventCallbacks.FindOrAdd(Tag).AddLambda([this, Tag](const FGameplayEventData *Data) {
            ++Count;
            if (!Data || Data->EventTag != Tag) return;
            if (const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Data->ContextHandle)) {
                Total = Data->EventMagnitude;
                Lost = Context->ResolvedDamage.HealthLost;
                Absorbed = Context->ResolvedDamage.ShieldAbsorbed;
            }
        });
    }

    bool Matches(float Expected, float Health, float Shield) const {
        return Count == int32(Expected > 0.f)
            && FMath::IsNearlyEqual(Total, Expected, UE_KINDA_SMALL_NUMBER)
            && FMath::IsNearlyEqual(Lost, Health, UE_KINDA_SMALL_NUMBER)
            && FMath::IsNearlyEqual(Absorbed, Shield, UE_KINDA_SMALL_NUMBER);
    }
};

struct FImpactTrial {
    static constexpr float BonusFraction = .25f;
    inline static const FGuid Protection{2, 0, 0, 0};
    inline static const FGuid Trigger{3, 0, 0, 0};
    inline static const FGuid Supplement{4, 0, 0, 0};

    inline static const FGuid OnDealt{5, 0, 0, 0};
    inline static const FGuid OnReceived{6, 0, 0, 0};

    FCohort &Group;
    FReactionBatch Batch;
    FImpactExecution Payments;
    TUniquePtr<FAbilityLoadout> Kit;
    FMythicImpactRules Contact;
    FMassAbilityWorkspace Work;
    TMap<FGameplayTag, float> Amounts;
    FConversionResult Converted;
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
    int32 Extra = 0;
    int32 Prevented = 0;
    int32 Notices = 0;
    int32 OnLoss = 0;
    int32 OnShield = 0;
    int32 Overkills = 0;

    static UMassAbilitySet *React(FGameplayTag Event, FGameplayTag Measure) {
        auto *Set = NewObject<UMassAbilitySet>();
        auto *Listener = NewObject<UMassAbilityReaction>(Set);
        auto &Rule = Listener->Reaction;
        Rule.Listen = Event;
        Rule.Tests.Add({Measure, EMassMeasureComparison::Above});
        Rule.Response = Measure;
        Rule.bScaleEvent = true;
        Rule.AmountSource = EMassReactionAmountSource::Measurement;
        Rule.AmountKey = Measure;
        Rule.Magnitude.Fixed = BonusFraction;
        Set->Reactions.Add(Measure.GetTagName(), Listener);
        return Set;
    }

    bool CompareEvents(int32 Index, const FDamageNotice &Delivered, const FDamageNotice &Received, float Total,
            float HealthBefore, const FBalance &Balance) {
        const float Lost = HealthBefore - Balance.GetHealth();
        const float Absorbed = Cases[Index].Shield - Balance.GetShield();
        if (!Delivered.Matches(Total, Lost, Absorbed) || !Received.Matches(Total, Lost, Absorbed)) return false;
        if (Total <= 0.f) return true;
        Contact.RecordPayment(HealthBefore, Balance.GetHealth(), Absorbed);
        const auto Attacker = Participant(Group, Cases.Num());
        const auto Defender = Participant(Group, Index);
        const auto Grant = Kit->Give(Defender, OnReceived, {}, Work);
        if (!Grant.IsValid() || !Batch.Reset()) return false;
        auto TargetContext = Contact.Settled;
        Swap(TargetContext.Source, TargetContext.Target);
        const auto Compare = [&](FParticipant Owner, FParticipant Other, FGameplayTag Event, FGameplayTag Key, float Expected) {
            const FReactionEvent Fact{Owner, Other, Event, uint64(Index) + 1, FTimespan::Zero(), Total};
            int32 Responses = 0;
            const auto &Context = Owner == Attacker ? Contact.Settled : TargetContext;
            const auto Result = Kit->Reactions.Dispatch(Batch, Fact, Context, {}, {}, [](auto, auto) { return 0.f; },
                [&](const FReactionResponse &Response) {
                    ++Responses;
                    return Response.Grant.Owner == Owner && Response.Target == Owner && Response.Tag == Key
                        && FMath::IsNearlyEqual(Response.Magnitude, Expected * BonusFraction, UE_KINDA_SMALL_NUMBER);
                }, nullptr, nullptr, {&Contact.Measurements});
            return Responses == int32(Expected > 0.f) && Result == (Expected > 0.f ? EDelivery::Applied : EDelivery::Ineligible);
        };
        if (!Compare(Attacker, Defender, GAS_EVENT_DMG_DELIVERED, GAS_MEASURE_HEALTH_LOST, Delivered.Lost)
            || !Compare(Defender, Attacker, GAS_EVENT_DMG_RECEIVED, GAS_MEASURE_SHIELD_ABSORBED, Received.Absorbed)
            || !Kit->Revoke(Grant, Defender, {}, Work)) return false;
        ++Notices;
        if (Delivered.Lost > 0.f) ++OnLoss;
        if (Received.Absorbed > 0.f) ++OnShield;
        if (Cases[Index].bOverkill) {
            if (Balance.GetHealth() != 0.f || Total <= Lost + Absorbed) return false;
            ++Overkills;
        }
        return true;
    }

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
        for (bool bBehind : {false, true}) {
            for (bool bNatural : {false, true}) {
                for (bool bProtected : {false, true}) {
                    for (bool bBonus : {false, true}) {
                        auto &Case = Cases.Add_GetRef({Attack, Amount, Amount / 4.f});
                        Case.bBehind = bBehind;
                        Case.Gear = {bNatural, bProtected, bBonus};
                    }
                }
            }
        }
        Cases.Add_GetRef({Attack, Amount, Amount / 4.f}).bOverkill = true;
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
        auto *Ward = NewObject<UMassAbilitySet>();
        auto &Protect = Ward->Outcomes.AddDefaulted_GetRef();
        Protect.Owner = EMassOutcomeSide::Target;
        Protect.Outcome = GAS_HIT_CRITICAL;
        Protect.Decision = EMassOutcomeDecision::Prevent;

        auto *Talent = NewObject<UMassAbilitySet>();
        auto &Bonus = Talent->Outcomes.AddDefaulted_GetRef();
        Bonus.Outcome = GAS_HIT_TALENT;
        Bonus.RequiresResults = FGameplayTagQuery::MakeQuery_MatchTag(GAS_HIT_CRITICAL);

        auto *Rune = NewObject<UMassAbilitySet>();
        auto &Gain = Rune->Conversions.AddDefaulted_GetRef();
        Gain.Action = FGameplayTagQuery::MakeQuery_MatchTag(GAS_HIT_TALENT);
        Gain.From = GAS_SETBYCALLER_DAMAGE;
        Gain.To = GAS_SETBYCALLER_GENERIC;
        Gain.Mode = EMassConversion::GainExtra;
        Gain.Fraction.Fixed = BonusFraction;

        const FAbilitySetSource Equipment[]{{FGuid(1, 0, 0, 0), Item}, {Protection, Ward}, {Trigger, Talent}, {Supplement, Rune},
            {OnDealt, React(GAS_EVENT_DMG_DELIVERED, GAS_MEASURE_HEALTH_LOST)},
            {OnReceived, React(GAS_EVENT_DMG_RECEIVED, GAS_MEASURE_SHIELD_ABSORBED)}};
        Kit = FAbilityLoadout::Compile(*NewObject<UMassAbilityProfile>(), Equipment, Error);
        if (!Kit) {
            Test.AddError(Error.ToString());
            return false;
        }
        const auto Attacker = Participant(Group, Cases.Num());
        return State && Source && Group.CheckRecipients(Test) && Kit->Give(Attacker, Equipment[0].Id, {}, Work).IsValid()
            && Kit->Give(Attacker, Supplement, {}, Work).IsValid() && Kit->Give(Attacker, OnDealt, {}, Work).IsValid();
    }

    bool ResolveContact(int32 Index, const MythicCombat::FHitRollKey &Key, float Chance, FMythicHitIntent &Critical, float &Damage) {
        const auto &Case = Cases[Index];
        const auto Attacker = Participant(Group, Cases.Num());
        const auto Recipient = Participant(Group, Index);
        const auto &Frame = Group.Manager->GetFragmentDataChecked<FTransformFragment>(Group.Subjects[Index].Entity).GetTransform();
        const auto Offset = Frame.GetRotation().GetForwardVector() * (Case.bBehind ? -Group.Radius : Group.Radius);
        FMassAbilityContext Event;
        Event.Action.AddTag(Case.Origin);
        const auto Talent = Case.Gear.bBonus ? Kit->Give(Attacker, Trigger, {}, Work) : FGrantHandle{};
        const auto Ward = Case.Gear.bProtected ? Kit->Give(Recipient, Protection, {}, Work) : FGrantHandle{};
        if (Case.Gear.bBonus != Talent.IsValid() || Case.Gear.bProtected != Ward.IsValid()) return false;
        if (!Contact.Resolve(*Kit, {Attacker, Recipient, Event, Frame.GetLocation() + Offset, Frame},
                {Key, {}, MakeArrayView(&Chance, 1), Settings.ProbabilitySoftCap}, MakeArrayView(&Critical, 1))) return false;
        const float Amount = Critical.bEnabled ? FMath::Max(0.f, Case.Amount * FImpactExecution::Multiplier(Settings)) : Case.Amount;
        Amounts.Add(GAS_SETBYCALLER_DAMAGE, Amount);
        if (!Kit->Convert({Attacker, Recipient, Contact.Settled, Contact.Measurements, Amounts, {}, {}}, Converted)) return false;
        Damage = Converted.Amounts().FindRef(GAS_SETBYCALLER_DAMAGE) + Converted.Amounts().FindRef(GAS_SETBYCALLER_GENERIC);
        return (!Ward.IsValid() || Kit->Revoke(Ward, Recipient, {}, Work))
            && (!Talent.IsValid() || Kit->Revoke(Talent, Attacker, {}, Work));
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

        if (Case.bOverkill) ASC->SetNumericAttributeBase(FLife::GetHealthAttribute(), Case.Amount / 4.f);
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
        const float Chance = Case.Gear.bNatural ? 1.f : 0.f;
        if (Case.Gear.bNatural) {
            const float Threshold = MythicCombat::DiminishProbability(Chance, Settings.ProbabilitySoftCap);
            if (!(Threshold > 0.f)) return false;
            while (!MythicCombat::RollSucceeds(Threshold, MythicCombat::FHitRolls(Key).Roll(MythicCombat::ERollLane::CriticalHit))) {
                ++Key.HitIndex;
            }
        }
        Hit->HitRolls = Hit->SourceRolls = Key;
        const bool bEligible = Case.bBehind || Case.Gear.bNatural;
        const bool bExpected = bEligible && !Case.Gear.bProtected;
        const bool bExtra = Case.Gear.bBonus && bExpected;
        if (bExtra) ++Extra;
        if (bEligible && Case.Gear.bProtected) ++Prevented;

        FMythicHitIntent Critical;
        float Damage = Case.Amount;
        if (!Case.bFixed) {
            auto Snapshot = MakeShared<FMythicAbilityActionSnapshot>();
            auto Data = MakeShared<FMythicAbilityActionSource>();
            const auto Outgoing = FOffense::GetOutgoingDamageMultiplierAttribute();
            Data->Stats.Add(Outgoing, Source->GetNumericAttribute(Outgoing));
            Data->Stats.Add(FOffense::GetCriticalHitDamageAttribute(), FImpactExecution::CriticalScale);
            Data->Stats.Add(FOffense::GetCriticalHitChanceAttribute(), Chance);
            if (Case.bBehind || Case.Gear.bProtected) Hit->SetCriticalHit(bExpected);
            if (bExtra) Hit->SetBonusDamageMultiplier(1.f + BonusFraction);
            if (!ResolveContact(Index, Key, Chance, Critical, Damage)) return false;
            if (!Test.TestEqual(TEXT("Only equipment can override the roll"), Critical.bOverridden, Case.bBehind || Case.Gear.bProtected)
                || !Test.TestEqual(TEXT("The second item depends on the final critical"), Contact.Settled.Action.HasTagExact(GAS_HIT_TALENT), bExtra)) return false;
            Snapshot->Source = Data;
            Snapshot->RolledDamage = Case.Amount;
            Hit->ActionSnapshot = Snapshot;
        } else {
            Contact.Measurements.Reset();
            Contact.Settled.Reset();
            Contact.Settled.Action.AddTag(Case.Origin);
        }
        FGameplayEffectSpec Spec(Effect, Handle, 1.f);
        if (Case.bFixed) Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Case.Amount);
        FDamageNotice Delivered, Received;
        const auto Sent = Delivered.Listen(*Source, GAS_EVENT_DMG_DELIVERED);
        const auto Taken = Received.Listen(*ASC, GAS_EVENT_DMG_RECEIVED);
        const bool bApplied = Source->ApplyGameplayEffectSpecToTarget(Spec, ASC).WasSuccessfullyApplied();
        Source->GenericGameplayEventCallbacks.FindChecked(GAS_EVENT_DMG_DELIVERED).Remove(Sent);
        ASC->GenericGameplayEventCallbacks.FindChecked(GAS_EVENT_DMG_RECEIVED).Remove(Taken);
        if (!bApplied) return false;

        if (!Test.TestEqual(TEXT("GAS applies the reference result"), Hit->IsCriticalHit(), bExpected)
            || !Test.TestEqual(TEXT("The actorless decision agrees with GAS"), Critical.bEnabled, Hit->IsCriticalHit())) return false;
        const float Attempted = Rules.Scale(Damage, Case.Incoming, 1.f);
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
        return Test.TestTrue(Label + TEXT(" both damage events and measured responses agree"),
                CompareEvents(Index, Delivered, Received, Payment.Total, Health, Balance))
            && Test.TestEqual(Label + TEXT(" accepted"), Result.bAccepted, bAccepted)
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
    Test.AddInfo(FString::Printf(TEXT("ImpactStudy cases=%d dodged=%d refused=%d shielded=%d split=%d wounded=%d nullified=%d extra=%d prevented=%d"),
        Trial.Cases.Num(), Trial.Dodged, Trial.Refused, Trial.Shielded, Trial.Split, Trial.Wounded, Trial.Nullified, Trial.Extra, Trial.Prevented));
    Test.AddInfo(FString::Printf(TEXT("ImpactEvents pairs=%d lost=%d absorbed=%d overkills=%d"),
        Trial.Notices, Trial.OnLoss, Trial.OnShield, Trial.Overkills));
    if (!Test.TestTrue(TEXT("Each side responds only to the amount it requested"),
        Trial.Notices == Trial.Wounded + Trial.Shielded + Trial.Split && Trial.OnLoss == Trial.Wounded + Trial.Split
        && Trial.OnShield == Trial.Shielded + Trial.Split && Trial.Overkills == 1)) return false;
    return Test.TestTrue(TEXT("Observed each outcome"), Trial.Dodged && Trial.Refused && Trial.Shielded && Trial.Split && Trial.Wounded && Trial.Nullified && Trial.Extra && Trial.Prevented);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPaymentStudy, "Mythic.GAS.MassExperiment.Impact",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPaymentStudy::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStatStudy(*this, &MythicPaymentStudy::CompareImpacts));
    return true;
}

#endif
