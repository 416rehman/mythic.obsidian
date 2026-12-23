#include "Misc/AutomationTest.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "GAS/MythicEventComponent.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/GAS/MythicGA_RuneTestTypes.h"
#include "Tests/GAS/MythicHeldEffects.h"
#include "Tests/GAS/MythicModifierTrial.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Abilities/MythicGA_AbilityWindow.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "Serialization/BitWriter.h"
#include "Serialization/BitReader.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicVitalEffect.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "UI/ViewModels/MythicPlayerStatusViewModel.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Misc/ScopeExit.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Rewards/LootScaling.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicTestBody.h"
#include "Tests/Combat/MythicTestTalent.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Combat/MythicAbilityWindowTestProbe.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationTags.h"

namespace {
bool GiveHeal(UMythicCombatComponent &Target, float Amount, const FGameplayEffectContextHandle &Context) {
    return FMythicVitalEffect::Give(Target, *GetDefault<UMythicRuneTestHealMetaEffect>(), 1.f, Amount, Context, {});
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityOwnedShieldSeparationTest,"Mythic.Combat.Abilities.OwnedShieldSeparation",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityOwnedShieldSeparationTest::RunTest(const FString&) {
    const auto Exercise = [](FAutomationTestBase &Test, MythicEffectStudy::FCohort &Group,
                             const UMythicItemizationDataRegistrySubsystem &) {
        auto &F = Group.Fixture;
        for (const float Damage:{0.0f,35.0f}) {
            auto* ASC=F.Combatant(); auto* Source=ASC->GetAvatarActor();
            const FGuid Activation=FGuid::NewGuid();
            const FGuid A=ASC->GrantOwnedShield(Source,Activation,TEXT("Bell"),40,6);
            const FGuid B=ASC->GrantOwnedShield(Source,Activation,TEXT("Rune"),30,10);
            Test.TestTrue(TEXT("both source contributions are granted"),A.IsValid() && B.IsValid());
            Test.TestEqual(TEXT("the permanent maximum is unchanged"), ASC->GetNumericAttributeBase(UMythicAttributeSet_Defense::GetMaxShieldAttribute()), 0.f);
            if (Damage>0) {
                auto Context = ASC->MakeEffectContext();
                FMythicGameplayEffectContext::ExtractEffectContext(Context)->SetShieldAbsorbed(Damage);
                UMythicAttributeSet_Defense::SeedShield(*ASC, 70 - Damage, Context);
            }
            Test.TestTrue(TEXT("the second source can withdraw independently"), ASC->RemoveOwnedShield(B));
            Test.TestFalse(TEXT("a withdrawn grant cannot be paid twice"), ASC->RemoveOwnedShield(B));
            Test.TestEqual(TEXT("external removal leaves the other source's exact residual"),ASC->GetOwnedShieldRemaining(A),40-Damage);
            Test.TestEqual(TEXT("external removal does not subtract its cap loss twice"),ASC->GetSet<UMythicAttributeSet_Defense>()->GetShield(),40-Damage);
            Test.TestEqual(TEXT("removed source has no residual"),ASC->GetOwnedShieldRemaining(B),0.0f);
            ASC->GrantOwnedShield(Source,Activation,TEXT("Bell"),0,6);
            Test.TestEqual(TEXT("a zero replacement removes this pulse's previous shield"),ASC->GetOwnedShieldRemaining(A),0.0f);
            Test.TestEqual(TEXT("zero replacement leaves no owned shield"),ASC->GetSet<UMythicAttributeSet_Defense>()->GetShield(),0.0f);
        }
        auto* ASC=F.Combatant();
        ASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetMaxShieldAttribute(),1000);
        UMythicAttributeSet_Defense::SeedShield(*ASC, 20);
        const auto Shield=ASC->GrantOwnedShield(ASC->GetAvatarActor(),FGuid::NewGuid(),TEXT("Dawn"),20,4);
        Test.TestEqual(TEXT("a grant adds to the shield already there"),ASC->GetSet<UMythicAttributeSet_Defense>()->GetShield(),40.0f);
        ASC->RemoveOwnedShield(Shield);
        Test.TestEqual(TEXT("removal leaves the earlier shield"),ASC->GetSet<UMythicAttributeSet_Defense>()->GetShield(),20.0f);

        const auto Maximum = UMythicAttributeSet_Defense::GetMaxShieldAttribute();
        FMythicTestBody::Join(*ASC);
        auto Penalty = FMythicTestBody::ChangeStat(*ASC, Maximum, -1050.f);
        const FGuid Partial = ASC->GrantOwnedShield(ASC->GetAvatarActor(), FGuid::NewGuid(), TEXT("Dawn"), 100.f, 4.f);
        Test.TestEqual(TEXT("a negative modifier leaves room for half the grant"), ASC->GetOwnedShieldRemaining(Partial), 50.f);
        FMythicVitalSchedule::Drop(F.World, Penalty);
        Test.TestEqual(TEXT("recovering capacity does not refill the grant"), ASC->GetTotalOwnedShield(), 50.f);
        Test.TestEqual(TEXT("the grant still contributes its full maximum"), ASC->GetNumericAttribute(Maximum), 1100.f);
        ASC->RemoveOwnedShield(Partial);
        Test.TestEqual(TEXT("the original maximum returns"), ASC->GetNumericAttribute(Maximum), 1000.f);
        return true;
    };
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStatStudy(*this, Exercise));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityShieldHitReceiptTest,"Mythic.Combat.Abilities.ShieldHitReceipt",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityShieldHitReceiptTest::RunTest(const FString&) {
    const auto Exercise = [](FAutomationTestBase &Test, MythicEffectStudy::FCohort &Group,
                             const UMythicItemizationDataRegistrySubsystem &) {
        auto &F = Group.Fixture;
        auto *Source = F.Combatant();
        auto *Target = F.Combatant();
        Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(),10);
        const auto A=Target->GrantOwnedShield(Source->GetAvatarActor(),FGuid::NewGuid(),TEXT("Bell"),1000,6);
        const auto B=Target->GrantOwnedShield(Target->GetAvatarActor(),FGuid::NewGuid(),TEXT("Rune"),1000,10);
        int32 Receipts=0; float Absorbed=0;
        Target->OnOwnedShieldAbsorbed.AddLambda([&](FGuid Id,float Amount,const FGameplayEffectContextHandle&) {
            ++Receipts; Absorbed+=Amount;
            Test.TestEqual(TEXT("the earliest-expiring owner receives the absorption"),Id,A);
            Test.TestEqual(TEXT("health is settled before a shield reaction"),Target->GetSet<UMythicAttributeSet_Life>()->GetHealth(),100.0f);
            Target->RemoveOwnedShield(A);
        });
        auto Context=Source->MakeEffectContext();
        FMythicGameplayEffectContext::ExtractEffectContext(Context)->DamageOrigin=GAS_HIT_DIRECTWEAPON;
        Test.TestTrue(TEXT("the weapon hit lands"),MythicMassHit::ActorHitsActor(*Source,*Target->GetAvatarActor(),Context));
        Test.TestTrue(TEXT("a canonical hit produces an actual absorption receipt"),Absorbed>0);
        Test.TestEqual(TEXT("one hit publishes one source receipt"),Receipts,1);
        Test.TestEqual(TEXT("reentrant removal cannot spend another shield"),Target->GetOwnedShieldRemaining(B),1000.0f);
        Test.TestEqual(TEXT("the other shield stays intact"),Target->GetSet<UMythicAttributeSet_Defense>()->GetShield(),1000.0f);
        Target->PublishOwnedShieldDamage(Context);
        Test.TestEqual(TEXT("the same context cannot publish its receipt twice"),Receipts,1);
        Target->OnOwnedShieldAbsorbed.Clear();

        int32 Withdrawn = 0;
        Target->OnOwnedShieldRemoved.AddLambda([&](FGuid Id) {
            ++Withdrawn;
            Test.TestEqual(TEXT("only the second grant remains at avatar change"), Id, B);
            const auto Retry = Target->GrantOwnedShield(Source->GetAvatarActor(), FGuid::NewGuid(), TEXT("Bell"), 1.f, 1.f);
            Test.TestFalse(TEXT("a callback cannot put a new shield on the departing avatar"), Retry.IsValid());
        });
        Target->SetAvatar(nullptr);
        Target->OnOwnedShieldRemoved.Clear();
        Test.TestEqual(TEXT("avatar change withdrew the remaining grant once"), Withdrawn, 1);
        Test.TestEqual(TEXT("no shield passes to the next avatar"), Target->GetTotalOwnedShield(), 0.f);
        return true;
    };
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStatStudy(*this, Exercise));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityHealReceiptTest,"Mythic.Combat.Abilities.HealReceiptReentrancy",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityHealReceiptTest::RunTest(const FString&) {
    FAbilityCombatFixture F; auto* ASC=F.Combatant();
    FMythicTestBody::Join(*ASC);
    UMythicAttributeSet_Life::SeedHealth(*ASC, 90);
    const auto Heal=[&](const FGameplayEffectContextHandle& Context) { return GiveHeal(*ASC,50,Context); };
    int32 Calls=0;
    UMythicEventComponent::On(*ASC, GAS_EVENT_HEAL_RECEIVED).AddLambda([&](const FGameplayEventData*) {
        if (++Calls==1) {
            UMythicAttributeSet_Life::SeedHealth(*ASC, 10);
            TestTrue(TEXT("a heal can start inside another"),Heal(ASC->MakeEffectContext()));
        }
    });
    auto Context=ASC->MakeEffectContext(); TestTrue(TEXT("the heal lands"),Heal(Context));
    const auto* Receipt=FMythicGameplayEffectContext::ExtractEffectContext(Context);
    TestEqual(TEXT("the original heal records its own actual gain"),Receipt->ResolvedHealing.Gained,10.0f);
    TestEqual(TEXT("overheal belongs only to that resolved application"),Receipt->ResolvedHealing.Unused,40.0f);
    TestEqual(TEXT("nested healing really ran after the first heal"),ASC->GetSet<UMythicAttributeSet_Life>()->GetHealth(),60.0f);
    UMythicEventComponent::On(*ASC, GAS_EVENT_HEAL_RECEIVED).Clear();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityLootFractionTest,"Mythic.Itemization.Abilities.CrownFractionalDrops",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityLootFractionTest::RunTest(const FString&) {
    FLootTierBonus Bonus; Bonus.AbilityDropScale=1.25f;
    TestEqual(TEXT("a one-item roll can earn its fractional ability bonus"),FMythicLootScaling::ResolveDropCount(1,Bonus,1,.24f),2);
    TestEqual(TEXT("the remaining rolls retain the ordinary item"),FMythicLootScaling::ResolveDropCount(1,Bonus,1,.26f),1);
    Bonus.DropCountScale=0;
    TestEqual(TEXT("Crown cannot defeat a rune's no-drop rule"),FMythicLootScaling::ResolveDropCount(1,Bonus,1,0),0);
    Bonus.DropCountScale=1; Bonus.AbilityDropScale=100;
    TestEqual(TEXT("ability contribution is capped at25 percent"),FMythicLootScaling::ResolveDropCount(4,Bonus,1,1),5);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAttributeReadTest, "Mythic.Combat.Attributes.DescriptorReads",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicAttributeReadTest::RunTest(const FString &) {
    using FDefense = UMythicAttributeSet_Defense;
    const FGameplayAttribute &Resistance = FDefense::GetBurnResistanceAttribute();
    FProperty *Field = Resistance.GetUProperty();
    if (!TestNotNull(TEXT("resistance resolves on the native class"), Field)) {
        return false;
    }
    TestTrue(TEXT("the cached descriptor matches the current class"),
             Field == FDefense::StaticClass()->FindPropertyByName(Field->GetFName()));
    TestEqual(TEXT("the GAS name matches reflection"), Resistance.GetName(), Field->GetName());

    int32 Reads = 0;
    if (FParse::Value(FCommandLine::Get(), TEXT("MythicAttributeReads="), Reads) && Reads > 0) {
        const FGameplayAttribute Compared(Field);
        const auto Measure = [&](const TCHAR *Label, auto Read) {
            int32 Matches = 0;
            const uint64 Start = FPlatformTime::Cycles64();
            for (int32 Index = 0; Index < Reads; ++Index) {
                Matches += Read() == Compared;
            }
            const double Milliseconds = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - Start);
            TestEqual(Label, Matches, Reads);
            AddInfo(FString::Printf(TEXT("%s, %d attribute comparisons in %.4f ms"), Label, Reads, Milliseconds));
        };
        Measure(TEXT("GAS construction from a cached field"), [Field] { return FGameplayAttribute(Field); });
        Measure(TEXT("Mythic getter"), []() -> const FGameplayAttribute & { return FDefense::GetBurnResistanceAttribute(); });
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusAttributeTest, "Mythic.Combat.Attributes.StatusBuildup",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicStatusAttributeTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    UMythicCombatComponent *ASC = Fixture.Combatant();
    auto *Defense = const_cast<UMythicAttributeSet_Defense *>(ASC->GetSet<UMythicAttributeSet_Defense>());
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    if (!TestNotNull(TEXT("defense is registered"), Defense) || !TestNotNull(TEXT("status registry exists"), Registry)) {
        return false;
    }
    const float Amount = GetDefault<UMythicCombatSettings>()->StatusBuildupPerProc;
    const float Rate = GetDefault<UMythicCombatSettings>()->StatusBuildupDecayPerSecond;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    if (!TestTrue(TEXT("shipped buildup decays"), Clock && Amount > 0 && Rate > 0)) {
        return false;
    }

    Clock->SetPaused(true);
    TArray<EMythicStatusMeter> Meters;
    TestNull(TEXT("a direct effect has no meter"), Registry->FindStatusByMeter(EMythicStatusMeter::None));
    TestNull(TEXT("an unset type has no definition"), Registry->FindStatus({}));
    for (const auto &Mod : GetDefault<UMythicCombatSettings>()->WeatherCombat.Mods) {
        if (!Mod.AddStatusTag.IsValid()) continue;
        const auto *Owner = Registry->FindStatus(Mod.AddStatusTag);
        TestTrue(TEXT("every weather bonus borrows its own status gauge"), Owner && Owner->OnHitChanceAttribute.IsValid()
            && Registry->FindStatusByMeter(Owner->Meter) == Owner);
    }
    for (const auto *Status : Registry->GetAllStatuses()) {
        const auto Meter = Status->Meter;
        if (Meter == EMythicStatusMeter::None) continue;
        TestTrue(TEXT("lookup returns the exact shipped definition"), Registry->FindStatusByMeter(Meter) == Status);
        TestTrue(TEXT("status type routes back to the exact definition"), Registry->FindStatus(Status->StatusType) == Status);
        Defense->ReceiveBuildup(Meter, -Amount, ASC->MakeEffectContext());
        TestEqual(TEXT("buildup cannot be negative"), Defense->ReadBuildup(Meter), 0.f);
        Defense->ReceiveBuildup(Meter, Amount, ASC->MakeEffectContext());
        if (Meter == EMythicStatusMeter::Stagger) {
            TestTrue(TEXT("Poise is measured in force points"), Defense->ClampCurrentValue(
                Status->ResistanceAttribute, Amount, nullptr) == Amount);
            TestEqual(TEXT("an unpriced hit cannot break a stance"), Defense->ReadBuildup(Meter), 0.f);
            continue;
        }
        TestEqual(TEXT("resistance is capped"),
                  Defense->ClampCurrentValue(Status->ResistanceAttribute, 1.0f + Amount, nullptr), 1.0f);
        Meters.Add(Meter);
    }
    TestEqual(TEXT("all meters except force take ordinary buildup"), Meters.Num(), FMythicStatusMeters::Count - 1);
    ASC->GetOwner()->SetRole(ROLE_AutonomousProxy);
    Defense->ResetCcAndBuildupState();
    for (const auto Meter : Meters) {
        Defense->ReceiveBuildup(Meter, Amount, ASC->MakeEffectContext());
        TestEqual(TEXT("clients cannot clear or add points"), Defense->ReadBuildup(Meter), Amount);
    }
    ASC->GetOwner()->SetRole(ROLE_Authority);
    Clock->Restore(Clock->GetWorldTime() + Amount / (2. * Rate), true);
    for (const auto Meter : Meters) {
        TestEqual(TEXT("meters decay on the world clock"), Defense->ReadBuildup(Meter), Amount / 2.f, UE_KINDA_SMALL_NUMBER);
    }
    Defense->ResetCcAndBuildupState();
    for (const auto Meter : Meters) {
        TestEqual(TEXT("a reset removes remaining points"), Defense->ReadBuildup(Meter), 0.f);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicIncomingBuildupTest, "Mythic.Combat.Attributes.IncomingBuildup",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicIncomingBuildupTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    auto *ASC = Fixture.Combatant();
    auto *Defense = const_cast<UMythicAttributeSet_Defense *>(ASC->GetSet<UMythicAttributeSet_Defense>());
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    if (!Defense || !Registry) return false;
    Fixture.World->GetSubsystem<UMythicClockSubsystem>()->SetPaused(true);
    const float Threshold = Defense->ComputeBuildupThreshold(0.f);
    const float Hit = Threshold / 10.f;
    for (const auto Meter : {EMythicStatusMeter::Bleed, EMythicStatusMeter::Poison}) {
        const auto *Status = Registry->FindStatusByMeter(Meter);
        if (!TestTrue(TEXT("armor stat bound"), Status && Status->IncomingBuildupMultiplier.IsValid())) return false;
        const auto &Stat = Status->IncomingBuildupMultiplier;
        TestEqual(TEXT("a naked target takes full buildup"), ASC->GetNumericAttribute(Stat), 1.f);
        float MassPoints = 0.f;
        for (float Scale : {.8f, .65f}) {
            FString Refusal;
            if (!TestTrue(TEXT("armor is equipped"), ASC->SetPermanentStats(
                    {{FGuid(1, 0, 0, 0), Stat, EGameplayModOp::MultiplyCompound, Scale}}, Refusal))) return false;
            TestEqual(TEXT("equipping leaves earlier hits untouched"), Defense->ReadBuildup(Meter), MassPoints);
            Defense->ReceiveBuildup(Meter, Hit, ASC->MakeEffectContext());
            const float Expected = MassPoints + Hit * Scale;
            FMythicStatusMeters::Accumulate(MassPoints, Hit, Scale, Threshold, false);
            TestEqual(TEXT("the shared rule scales only the new hit"), MassPoints, Expected, UE_KINDA_SMALL_NUMBER);
            if (!TestTrue(TEXT("armor comes off"), ASC->SetPermanentStats({}, Refusal))) return false;
            TestEqual(TEXT("taking armor off leaves the same scaled points"), Defense->ReadBuildup(Meter), Expected, UE_KINDA_SMALL_NUMBER);
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLazyRateTest, "Mythic.Values.RateAttribute.Lazy",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicLazyRateTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    if (!Fixture.World->SetGameMode(FURL())) return false;
    Fixture.World->InitializeActorsForPlay(FURL());
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *ASC = Fixture.Combatant();
    auto *Defense = const_cast<UMythicAttributeSet_Defense *>(ASC->GetSet<UMythicAttributeSet_Defense>());
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const float Amount = GetDefault<UMythicCombatSettings>()->StatusBuildupPerProc;
    const float Rate = GetDefault<UMythicCombatSettings>()->StatusBuildupDecayPerSecond;
    if (!TestTrue(TEXT("the real settings and defense set resolve"), Clock && Registry && Defense && Amount > 0.f && Rate > 0.f)) return false;

    const auto Poison = EMythicStatusMeter::Poison;
    const auto Burn = EMythicStatusMeter::Burn;
    if (!TestTrue(TEXT("the status library includes both gauges"),
            Registry->FindStatusByMeter(Poison) && Registry->FindStatusByMeter(Burn))) return false;
    const auto Apply = [&](EMythicStatusMeter Meter, float Gain) {
        Defense->ReceiveBuildup(Meter, Gain, ASC->MakeEffectContext());
    };
    Clock->SetPaused(true);
    const double Start = Clock->GetWorldTime();
    const double Window = static_cast<double>(Amount) / Rate;
    ASC->AddSet(*NewObject<UMythicAttributeSet_Utility>(ASC->GetOwner()));
    TStrongObjectPtr<UMythicPlayerStatusViewModel> HUD(NewObject<UMythicPlayerStatusViewModel>());
    HUD->InitializeForASC(ASC);
    Apply(Poison, Amount);
    Clock->Restore(Start + Window / 2., true);
    TestEqual(TEXT("the curve projects halfway"), Defense->ReadBuildup(Poison), Amount / 2.f, UE_KINDA_SMALL_NUMBER);
    TestTrue(TEXT("the local HUD projects the active rate"), HUD->ProjectBuildups());
    const auto *Definition = Registry->FindStatusByMeter(Poison);
    const auto *Badge = HUD->GetStatusBadges().FindByPredicate([Definition](const FMythicStatusBadgeEntry &Entry) {
        return Entry.StatusType == Definition->StatusType;
    });
    if (!Badge) return false;
    TestEqual(TEXT("the HUD shows the same half-decayed fraction"), Badge->BuildupFraction,
        Defense->ReadBuildup(Poison) / Defense->ComputeBuildupThreshold(0.f), UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("reads preserve the original sample"), Defense->GetMeters()->Samples[static_cast<int32>(Poison)].Value, Amount);
    Apply(Poison, Amount / 2.f);
    Apply(Burn, Amount);
    TestEqual(TEXT("the next hit settles elapsed decay"), Defense->ReadBuildup(Poison), Amount, UE_KINDA_SMALL_NUMBER);
    const auto Advance = [&](double Time) {
        Clock->Restore(Time, true);
        Fixture.World->Tick(LEVELTICK_All, 0.f);
    };
    Advance(Start + Window);
    TestEqual(TEXT("a refresh leaves half the new points at the old expiry"), Defense->ReadBuildup(Poison), Amount / 2.f, UE_KINDA_SMALL_NUMBER);
    Advance(Start + Window * 2.);
    TestEqual(TEXT("poison reaches zero"), Defense->ReadBuildup(Poison), 0.f);
    TestEqual(TEXT("burn reaches zero"), Defense->ReadBuildup(Burn), 0.f);
    TestFalse(TEXT("the HUD stops projecting settled channels"), HUD->ProjectBuildups());
    Advance(Clock->GetWorldTime() + Window);

    const auto *Stun = Registry->FindStatusByMeter(EMythicStatusMeter::Stun);
    const auto *Stagger = Registry->FindStatusByMeter(EMythicStatusMeter::Stagger);
    if (!TestTrue(TEXT("the status library includes stun and stagger"), Stun && Stagger)) return false;
    const auto IsLit = [&](FGameplayTag Tag) {
        return HUD->GetStatusBadges().ContainsByPredicate([Tag](const FMythicStatusBadgeEntry &Entry) {
            return Entry.bActive && Entry.GrantedStateTag == Tag;
        });
    };
    UMythicTagComponent::Add(*ASC, FGameplayTagContainer(Stagger->GrantedStateTag));
    TestTrue(TEXT("stagger lights its own badge"), IsLit(Stagger->GrantedStateTag));
    TestFalse(TEXT("stagger alone leaves stun dark"), IsLit(Stun->GrantedStateTag));
    UMythicTagComponent::Add(*ASC, FGameplayTagContainer(Stun->GrantedStateTag));
    TestTrue(TEXT("a separate stun lights both"), IsLit(Stun->GrantedStateTag) && IsLit(Stagger->GrantedStateTag));
    UMythicTagComponent::Remove(*ASC, FGameplayTagContainer(Stun->GrantedStateTag));
    TestFalse(TEXT("stun can expire while stagger is still active"), IsLit(Stun->GrantedStateTag));
    UMythicTagComponent::Remove(*ASC, FGameplayTagContainer(Stagger->GrantedStateTag));
    TestFalse(TEXT("the last badge clears"), IsLit(Stagger->GrantedStateTag));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusReadTest, "Mythic.Combat.Attributes.StatusReads",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicStatusReadTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Slow = Registry ? Registry->FindStatusByMeter(EMythicStatusMeter::Slow) : nullptr;
    if (!TestNotNull(TEXT("the status library contains Slow"), Slow)) {
        return false;
    }
    const auto *Settings = GetDefault<UMythicCombatSettings>();
    auto *Target = Fixture.Combatant();
    FMythicTestBody::Join(*Target);
    const auto Read = [&] {
        return UMythicStatusRegistry::GetControlReductionMultiplier(Target, Slow->GrantedStateTag, Settings->MaxControlReduction);
    };
    TestEqual(TEXT("an absent effect never applies the fallback"), Read(), 1.0f);
    for (auto *Source : {Fixture.Combatant(), Fixture.Combatant()}) {
        auto *Actor = Source->GetAvatarActor();
        if (!TestTrue(TEXT("each applier owns a Slow stack"), UMythicStatusRegistry::ApplyStatusEffect(
            Target, Slow, Actor, Actor, Settings->MaxStatusDurationSeconds + Settings->StatusBaseDurationSeconds))) {
            return false;
        }
    }
    const auto Active = FMythicTestBody::FindStatuses(*Target, *Slow);
    if (!TestEqual(TEXT("two appliers keep separate stacks"), Active.Num(), 2)) return false;
    const auto Now = FTimespan::FromSeconds(UMythicClockSubsystem::Now(*Fixture.World));
    float Expected = 1.0f;
    for (const auto &Stack : Active) {
        TestEqual(TEXT("the authored duration cap applies"), float(Stack.Remaining(Now)), Settings->MaxStatusDurationSeconds, .01f);
        const float Magnitude = Stack.Spec.Data->GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE);
        Expected *= 1.0f - FMath::Min(Settings->MaxControlReduction, Magnitude);
    }
    TestEqual(TEXT("independent source groups multiply once each"), Read(), FMath::Max(Settings->MinControlMultiplier, Expected));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLiveIntentTest, "Mythic.Combat.WeaponDamage.LiveSourceIntents",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicLiveIntentTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    auto *Source = Fixture.Combatant();
    const auto Handle = Source->MakeEffectContext();
    auto *Result = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!TestNotNull(TEXT("hit context"), Result)) return false;
    const float Chance = GetDefault<UMythicCombatSettings>()->ProbabilitySoftCap;
    if (!TestTrue(TEXT("the shipped soft cap permits procs"), Chance > 0.f)) {
        return false;
    }
    const auto Procs = UMythicStatusRegistry::OnHitFor(Source);
    const auto *BurnProc = Procs.FindByPredicate([](const auto &Row) {
        return Row.Meter == EMythicStatusMeter::Burn;
    });
    if (!TestNotNull(TEXT("the library owns the Burn roll"), BurnProc)) return false;
    auto Key = MythicCombat::ReserveHit(Source->GetAvatarActor(), nullptr);
    const auto Qualifies = [&]() {
        return MythicCombat::RollSucceeds(MythicCombat::DiminishProbability(Chance, Chance),
                                          MythicCombat::FHitRolls(Key).Branch(BurnProc->RollId).Roll(MythicCombat::ERollLane::StatusProc));
    };
    while (!Qualifies() && Key.HitIndex < MAX_uint8) {
        ++Key.HitIndex;
    }
    if (!TestTrue(TEXT("one reserved source roll qualifies"), Qualifies())) {
        return false;
    }

    const auto &Attribute = UMythicAttributeSet_Offense::GetApplyBurnOnHitChanceAttribute();
    const auto Check = [&](const TCHAR *Label, bool bExpected) {
        Result->SourceRolls = Key;
        Result->SetCalculatedIntent(BurnProc->Type, false);
        UMythicDamageCalculation::ResolveLiveSource(*Source, *Result, FGameplayTagContainer(GAS_ABILITY_TYPE_SKILL));
        TestEqual(Label, Result->HasIntent(BurnProc->Type), bExpected);
        TestTrue(TEXT("the reserved roll is never redrawn"), Result->SourceRolls == Key);
    };
    FString Refusal;
    Check(TEXT("an attacker without the chance never burns"), false);
    if (!TestTrue(TEXT("the attacker gains the chance"), Source->SetPermanentStats(
            {{FGuid(1, 0, 0, 0), Attribute, EGameplayModOp::AddBase, Chance}}, Refusal))) return false;
    Check(TEXT("the next contact burns with the attacker's live chance"), true);
    if (!TestTrue(TEXT("the attacker loses the chance"), Source->SetPermanentStats({}, Refusal))) return false;
    Check(TEXT("the contact after that no longer burns"), false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTargetContextTest, "Mythic.Combat.WeaponDamage.TargetContexts",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicTargetContextTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    auto *Source = Fixture.Combatant();
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), GetDefault<UMythicCombatSettings>()->MinChipDamage);
    TArray<FHitResult> Hits;
    TArray<FGameplayEffectContextHandle> Received;
    for (auto *Target : {Fixture.Combatant(), Fixture.Combatant()}) {
        AActor *Actor = Target->GetAvatarActor();
        Hits.Emplace(Actor, nullptr, Actor->GetActorLocation(), FVector::UpVector);
        UMythicEventComponent::On(*Target, GAS_EVENT_DMG_RECEIVED).AddLambda([&, Actor](const FGameplayEventData *Event) {
            const FHitResult *Hit = Event->ContextHandle.GetHitResult();
            TestTrue(TEXT("each recipient gets its own hit"), Hit && Hit->GetActor() == Actor);
            Received.Add(Event->ContextHandle);
        });
    }
    int32 Announced = 0;
    UMythicEventComponent::On(*Source, GAS_EVENT_DMG_PRE).AddLambda([&](const FGameplayEventData *) { ++Announced; });
    const FMythicDamageAction Strike{*Source, *Source, FGameplayTagContainer::EmptyContainer};
    const auto Handle = Source->MakeEffectContext();
    FMythicGameplayEffectContext::ExtractEffectContext(Handle)->DamageOrigin = GAS_HIT_DIRECTWEAPON;
    TestTrue(TEXT("the swing lands"), Strike.Apply(MythicWeaponDamage::MakeDamageContainer(), Handle, Hits, {}));
    TestEqual(TEXT("one swing announces itself once"), Announced, 1);
    TestNull(TEXT("the shared context keeps no target's hit"), Handle.GetHitResult());
    if (TestEqual(TEXT("one damage event per target"), Received.Num(), Hits.Num())) {
        TestTrue(TEXT("settlement contexts are independent"), Received[0].Get() != Received[1].Get());
    }
    TestFalse(TEXT("a swing at nothing does nothing"), Strike.Apply(MythicWeaponDamage::MakeDamageContainer(), Handle, {}, {}));
    TestEqual(TEXT("and announces nothing"), Announced, 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityDirectControlTest,"Mythic.Combat.Abilities.DirectControlAdmission",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityDirectControlTest::RunTest(const FString&) {
    FAbilityCombatFixture F; auto* Source=F.Combatant();
    auto* Player=F.World->SpawnActor<AMythicPlayerState>(); InitializeAbilityTestPlayer(Player);
    if (!TestNotNull(TEXT("a possessed player receives the control"),InitializeAbilityTestAvatar(Player))) return false;
    auto* ASC=Player->GetCombatComponent();
    const auto* Stun=LoadObject<UMythicStatusEffectDefinition>(nullptr,TEXT("/Game/Mythic/GAS/Statuses/DA_Status_Stun.DA_Status_Stun"));
    if (!TestNotNull(TEXT("canonical stun is authored"),Stun)) return false;
    const auto Config=FMythicCrowdControlRules::ConfigForTier(GetDefault<UMythicCombatSettings>()->CcEscalationByTier,-1);
    int32 ApplyEvents=0;
    UMythicEventComponent::On(*ASC, FGameplayTag::RequestGameplayTag(TEXT("Event.ApplyStatus"))).AddLambda([&](const FGameplayEventData*){++ApplyEvents;});
    TestFalse(TEXT("actorless status without a world source is rejected"),UMythicStatusRegistry::ApplyStatusEffect(ASC,Stun,nullptr,nullptr,1));
    TestEqual(TEXT("failed status does not advertise an application"),ApplyEvents,0);
    for (int32 i=1;i<Config.ImmunityTriggerCount;++i) {
        TestTrue(TEXT("valid direct control participates in the common escalation window"),UMythicStatusRegistry::ApplyStatusEffect(ASC,Stun,Source->GetAvatarActor(),nullptr,1));
        const auto Clock=FMythicVitalSchedule::ForStatus(*ASC);
        if (!TestTrue(TEXT("the player's Mass record holds the stun"),Clock && CountHeldEffects(*ASC,Stun->EffectToApply)==1)) return false;
        FMythicPlayerEffect Held;
        Clock->VisitEffects(*ASC,[&](const FMythicPlayerEffect& Effect){if (Effect.Definition==Stun->EffectToApply.GetDefaultObject()) Held=Effect;});
        TestTrue(TEXT("authored one-second duration reaches the effect"),Held.Remaining>0 && Held.Remaining<=1.01);
        Clock->RemoveStatus(*ASC,Held.Handle);
    }
    TestFalse(TEXT("the immunity-triggering application does not stun"),UMythicStatusRegistry::ApplyStatusEffect(ASC,Stun,Source->GetAvatarActor(),nullptr,1));
    TestTrue(TEXT("direct ability control grants control immunity"),UMythicTagComponent::Has(ASC, GAS_IMMUNE_HARDCC));
    TestFalse(TEXT("immunity blocks the next direct application"),UMythicStatusRegistry::ApplyStatusEffect(ASC,Stun,Source->GetAvatarActor(),nullptr,1));
    TestEqual(TEXT("only successful applications publish ApplyStatus"),ApplyEvents,Config.ImmunityTriggerCount-1);
    auto* NoDefense=F.Combatant(false);
    TestFalse(TEXT("missing control policy fails closed"),UMythicStatusRegistry::ApplyStatusEffect(NoDefense,Stun,Source->GetAvatarActor(),nullptr,1));
    UMythicEventComponent::On(*ASC, FGameplayTag::RequestGameplayTag(TEXT("Event.ApplyStatus"))).Clear();
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityCueOwnershipTest,"Mythic.Combat.Abilities.SharedRecipientCueOwnership",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityCueOwnershipTest::RunTest(const FString&) {
    TWeakObjectPtr<UWorld> CueWorld;
    ON_SCOPE_EXIT {
        TestTrue(TEXT("deferred cues cannot re-enter the released recipient world"),
                 !CueWorld.IsValid() || CueWorld->bIsTearingDown);
    };
    FAbilityCombatFixture F;
    CueWorld = F.World;
    auto* Target=F.Combatant(); auto* A=F.Combatant(); auto* B=F.Combatant();
    const FGameplayTag Tag=FGameplayTag::RequestGameplayTag(TEXT("GameplayCue.Ability.BellOfLastStand.WindowTarget"));
    FGameplayCueParameters First; First.Instigator=A->GetAvatarActor(); First.EffectContext=A->MakeEffectContext();
    FGameplayCueParameters Second; Second.Instigator=B->GetAvatarActor(); Second.EffectContext=B->MakeEffectContext();
    FMythicGameplayEffectContext::ExtractEffectContext(First.EffectContext)->SourceActivationId=FGuid::NewGuid();
    FMythicGameplayEffectContext::ExtractEffectContext(Second.EffectContext)->SourceActivationId=FGuid::NewGuid();
    const int32 FirstId=Target->AddAbilityGameplayCue(Tag,First),SecondId=Target->AddAbilityGameplayCue(Tag,Second);
    TestTrue(TEXT("two allied casters retain distinct cue entries"),FirstId!=INDEX_NONE && SecondId!=INDEX_NONE && FirstId!=SecondId);
    TestEqual(TEXT("repeating the same activation does not add a cue"),Target->AddAbilityGameplayCue(Tag,First),FirstId);
    auto* Window=NewObject<UMythicAbilityWindowTestProbe>(Target->GetOwner());
    Window->bCleaned=false; Window->Cues.Add({Target,Tag,FirstId});
    Window->InvalidatedActors.Add(Target->GetAvatarActor());
    Window->CleanupWindow();
    TestFalse(TEXT("duplicate cleanup cannot remove another caster's cue"),Target->RemoveAbilityGameplayCue(FirstId));
    Target->SetAvatar(F.World->SpawnActor<AActor>());
    TestFalse(TEXT("avatar replacement cannot resurrect a removed source cue"),Target->RemoveAbilityGameplayCue(FirstId));
    TestTrue(TEXT("second caster can independently end its cue"),Target->RemoveAbilityGameplayCue(SecondId));
    TestFalse(TEXT("an ended cue cannot end twice"),Target->RemoveAbilityGameplayCue(SecondId));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityTalentDurationTest,"Mythic.Combat.Abilities.TalentStatusDuration",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityTalentDurationTest::RunTest(const FString&) {
    FAbilityCombatFixture F;
    auto* Player=F.World->SpawnActor<AMythicPlayerState>(); InitializeAbilityTestPlayer(Player);
    if (!TestNotNull(TEXT("the player has a body on Mass"),InitializeAbilityTestAvatar(Player))) return false;
    auto* ASC=Player->GetCombatComponent();
    const auto* Slow=LoadObject<UMythicStatusEffectDefinition>(nullptr,TEXT("/Game/Mythic/GAS/Statuses/DA_Status_Slow.DA_Status_Slow"));
    if (!TestNotNull(TEXT("canonical slow is authored"),Slow)) return false;
    auto *Talent = NewObject<UTalentDefinition>(Player);
    auto &Clause = Talent->Triggers.AddDefaulted_GetRef();
    Clause.TriggerEvent = GAS_EVENT_KILL;
    Clause.Target = EMythicTriggerTarget::Self;
    Clause.StatusToApply = Slow->StatusType;
    Clause.Duration = 1.25f;
    const FMythicTestTalent Worn(*ASC, *Talent);
    if (!TestTrue(TEXT("The player wears a talent that applies a status"), Worn.IsWorn())) return false;
    FGameplayEventData Event; Event.EventTag=GAS_EVENT_KILL; Event.Instigator=Player;
    Event.ContextHandle=ASC->MakeEffectContext();
    auto* Parent=FMythicGameplayEffectContext::ExtractEffectContext(Event.ContextHandle);
    Parent->SourceActivationId = FGuid::NewGuid();
    const auto Root = Event.ContextHandle;
    FGameplayEffectContextHandle AppliedContext;
    Parent->ActionSnapshot=MakeShared<FMythicAbilityActionSnapshot>(); Parent->ActionId=TEXT("ParentDirectHit");
    Parent->ActionFacets.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Ability.Action.Reach.Ranged")));
    int32 AppliedStatuses=0;
    const auto StatusEvent=FGameplayTag::RequestGameplayTag(TEXT("Event.ApplyStatus"));
    const auto Listener=UMythicEventComponent::On(*ASC, StatusEvent).AddLambda([&](const FGameplayEventData* Applied) {
        ++AppliedStatuses;
        const auto* Child=FMythicGameplayEffectContext::ExtractEffectContext(Applied->ContextHandle);
        AppliedContext = Applied->ContextHandle;
        TestTrue(TEXT("A status keeps its cast and the talent that applied it"), Child
            && Child->SourceActivationId == Parent->SourceActivationId && Child->GetReactions().Num() == 1);
        TestTrue(TEXT("periodic status owns its payload without inheriting parent action damage or facets"),Child && Child->DamageOrigin==GAS_HIT_PERIODIC && !Child->ActionSnapshot && Child->ActionId.IsNone() && Child->ActionFacets.IsEmpty());
    });
    ON_SCOPE_EXIT { UMythicEventComponent::On(*ASC, StatusEvent).Remove(Listener); };
    UMythicEventComponent::Send(*ASC, Event);
    const auto Active=FMythicTestBody::FindStatuses(*ASC,*Slow);
    const auto Now=FTimespan::FromSeconds(UMythicClockSubsystem::Now(*F.World));
    TestTrue(TEXT("a real talent event applies its authored duration instead of the status default"),
        Active.Num()==1 && Active[0].Remaining(Now)>1.2 && Active[0].Remaining(Now)<=1.251);
    TestEqual(TEXT("status-only talent emitted exactly one admitted application"),AppliedStatuses,1);
    TestTrue(TEXT("the slow runs out"),FMythicTestBody::Expire(*ASC,*Slow));
    Event.ContextHandle = AppliedContext;
    UMythicEventComponent::Send(*ASC, Event);
    TestEqual(TEXT("The status cannot trigger its own grant again"), AppliedStatuses, 1);
    TestFalse(TEXT("The cycle cannot reapply slow"), UMythicTagComponent::Has(ASC, Slow->GrantedStateTag));
    Event.ContextHandle = Root;
    UMythicEventComponent::Send(*ASC, Event);
    TestEqual(TEXT("A separate hit still triggers the same grant"), AppliedStatuses, 2);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityActionSnapshotTest,"Mythic.Combat.Abilities.ActionSnapshotAndSettlement",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityActionSnapshotTest::RunTest(const FString&) {
    FAbilityCombatFixture F; auto* Source=F.Combatant(); auto* Target=F.Combatant();
    FMythicTestBody::Join(*Target);
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute(),1);
    auto Sealed=MakeShared<FMythicAbilityActionSource>();
    GetDefault<UMythicDamageApplication>()->CaptureActionAttributes(Source,*Sealed);
    GetDefault<UMythicDamageCalculation>()->CaptureActionAttributes(Source,*Sealed);
    const auto Power = UMythicAttributeSet_Offense::GetPowerAttribute();
    const FMythicAbilityActionSource Sibling = *Sealed;
    TestTrue(TEXT("profiles share the same stat rules"), Sibling.FindCapture(Power)
        && Sibling.FindCapture(Power) == Sealed->FindCapture(Power));
    Sealed->FinishCapture();
    TestTrue(TEXT("Fixed stats need no capture on either action"),
        !Sibling.FindCapture(Power) && !Sealed->FindCapture(Power) && Sibling.Stats.Contains(Power));
    auto Action=MakeShared<FMythicAbilityActionSnapshot>(); Action->Source=Sealed; Action->ActionId=TEXT("TestAction"); Action->RolledDamage=100;
    const auto Strike=[&](const FGameplayEffectContextHandle& Hit) {
        TestTrue(TEXT("the action lands"),MythicMassHit::ActorHitsActor(*Source,*Target->GetAvatarActor(),Hit));
    };
    const auto HealOne=[&](const FGameplayEffectContextHandle& Context) {
        TestTrue(TEXT("the heal lands"),GiveHeal(*Target,1,Context));
    };
    auto MakeContext=[&]() {
        auto Handle=Source->MakeEffectContext(); auto* C=FMythicGameplayEffectContext::ExtractEffectContext(Handle);
        C->ActionSnapshot=Action; C->ActionId=Action->ActionId; C->ActionGroupId=FGuid::NewGuid(); C->ActionOccurrenceId=FGuid::NewGuid();
        C->DamageOrigin=GAS_HIT_SKILL;
        return Handle;
    };
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(),9000);
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute(),50);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute(),.5f);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetMaxShieldAttribute(),100);
    UMythicAttributeSet_Defense::SeedShield(*Target, 30);
    auto First=MakeContext(); Strike(First);
    const auto* C=FMythicGameplayEffectContext::ExtractEffectContext(First);
    TestTrue(TEXT("authored action is accepted"),C->ResolvedDamage.bAccepted);
    TestEqual(TEXT("weapon and postcommit offensive gear do not replace sealed action damage"),C->ResolvedDamage.Attempted,50.0f);
    TestEqual(TEXT("current target shield absorbs its exact share"),C->ResolvedDamage.ShieldAbsorbed,30.0f);
    TestEqual(TEXT("the remaining action damage reaches health"),C->ResolvedDamage.HealthLost,20.0f);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute(),1);
    UMythicAttributeSet_Life::SeedHealth(*Target, 10);
    auto DeathPre=UMythicEventComponent::On(*Target, GAS_EVENT_DEATH_PRE).AddLambda([&](const FGameplayEventData*) {
        HealOne(Target->MakeEffectContext());
    });
    auto Second=MakeContext(); Strike(Second);
    const auto* D=FMythicGameplayEffectContext::ExtractEffectContext(Second);
    TestEqual(TEXT("recipient mitigation is read at impact"),D->ResolvedDamage.Attempted,100.0f);
    TestEqual(TEXT("overkill records actual health loss before the separate death-pre heal"),D->ResolvedDamage.HealthLost,10.0f);
    TestFalse(TEXT("death prevention is not reported as a kill"),D->ResolvedDamage.bKilled);
    TestEqual(TEXT("death-pre heal remains real health"),Target->GetSet<UMythicAttributeSet_Life>()->GetHealth(),1.0f);
    UMythicEventComponent::On(*Target, GAS_EVENT_DEATH_PRE).Remove(DeathPre);
    UMythicAttributeSet_Life::SeedHealth(*Target, 10);
    bool bHealed=false; float NestedGain=0;
    auto &HealthEvents = Target->GetSet<UMythicAttributeSet_Life>()->OnHealthSampleChanged;
    const auto OnHealth = HealthEvents.AddLambda([&](float, float After) {
        if (bHealed || After>0) return;
        bHealed=true; auto HealingContext=Target->MakeEffectContext();
        HealOne(HealingContext);
        NestedGain=FMythicGameplayEffectContext::ExtractEffectContext(HealingContext)->ResolvedHealing.Gained;
    });
    auto Third=MakeContext(); Strike(Third);
    HealthEvents.Remove(OnHealth);
    const auto* E=FMythicGameplayEffectContext::ExtractEffectContext(Third);
    TestTrue(TEXT("health-change reentry was exercised"),bHealed);
    TestEqual(TEXT("attribute callbacks cannot overwrite the outer health-loss receipt"),E->ResolvedDamage.HealthLost,10.0f);
    TestEqual(TEXT("nested healing keeps its own gain"),NestedGain,1.0f);
    TestFalse(TEXT("health-change death prevention does not publish a kill"),E->ResolvedDamage.bKilled);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityActionContextTest,"Mythic.Combat.Abilities.ActionContextReplication",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityActionContextTest::RunTest(const FString&) {
    FMythicGameplayEffectContext Source,Loaded;
    Source.ActionId=TEXT("TestAction"); Source.ActionGroupId=FGuid::NewGuid(); Source.ActionOccurrenceId=FGuid::NewGuid();
    Source.ActionFacets.AddTag(GAS_ABILITY_TYPE_SKILL); Source.SourceActivationId=FGuid::NewGuid(); Source.DamageOrigin=GAS_HIT_SKILL;
    Source.ActionSnapshot=MakeShared<FMythicAbilityActionSnapshot>();
    Source.ResolvedDamage.HealthLost=42; Source.ActionShare=.5f;
    const auto RoundTrip=[&](FMythicGameplayEffectContext& Value) {
        FBitWriter Writer(8192,true); bool Saved=false; Value.NetSerialize(Writer,nullptr,Saved);
        FBitReader Reader(Writer.GetData(),Writer.GetNumBits()); bool Read=false; Loaded.NetSerialize(Reader,nullptr,Read);
        return Saved && Read && !Reader.IsError();
    };
    TestTrue(TEXT("action metadata serializes"),RoundTrip(Source));
    TestEqual(TEXT("local action name survives the bit archive"),Loaded.ActionId,Source.ActionId);
    TestTrue(TEXT("activation, group and occurrence identity survive"),Loaded.SourceActivationId==Source.SourceActivationId && Loaded.ActionGroupId==Source.ActionGroupId && Loaded.ActionOccurrenceId==Source.ActionOccurrenceId);
    TestTrue(TEXT("truthful action facets survive"),Loaded.ActionFacets==Source.ActionFacets);
    TestFalse(TEXT("private source snapshot never replicates"),Loaded.ActionSnapshot.IsValid());
    TestEqual(TEXT("server settlement never becomes a client work receipt"),Loaded.ResolvedDamage.HealthLost,0.0f);
    TestEqual(TEXT("server work share never replicates"),Loaded.ActionShare,1.0f);
    Loaded.ActionSnapshot=Source.ActionSnapshot; Loaded.ResolvedDamage.HealthLost=42;
    FMythicGameplayEffectContext Empty;
    TestTrue(TEXT("absent action serializes into a reused destination"),RoundTrip(Empty));
    TestTrue(TEXT("stale metadata and server pointers reset"),Loaded.ActionId.IsNone() && !Loaded.ActionGroupId.IsValid() && Loaded.ActionFacets.IsEmpty() && !Loaded.ActionSnapshot);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityNestedKillTest,"Mythic.Combat.Abilities.NestedKillOwnership",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityNestedKillTest::RunTest(const FString&) {
    FAbilityCombatFixture F; auto* Source=F.Combatant(); auto* Target=F.Combatant();
    auto Sealed=MakeShared<FMythicAbilityActionSource>(); GetDefault<UMythicDamageApplication>()->CaptureActionAttributes(Source,*Sealed);
    const auto MakeContext=[&](float Amount) {
        auto Handle=Source->MakeEffectContext(); auto* C=FMythicGameplayEffectContext::ExtractEffectContext(Handle);
        auto Snapshot=MakeShared<FMythicAbilityActionSnapshot>(); Snapshot->Source=Sealed; Snapshot->RolledDamage=Amount;
        C->ActionSnapshot=Snapshot; C->DamageOrigin=GAS_HIT_SKILL; return Handle;
    };
    const auto Strike=[&](const FGameplayEffectContextHandle& Hit) {
        return MythicMassHit::ActorHitsActor(*Source,*Target->GetAvatarActor(),Hit);
    };
    UMythicAttributeSet_Life::SeedHealth(*Target, 10);
    int32 Deaths=0,Kills=0; bool Nested=false; auto Child=MakeContext(10);
    const auto D=UMythicEventComponent::On(*Target, GAS_EVENT_DEATH).AddLambda([&](const FGameplayEventData*){++Deaths;});
    const auto K=UMythicEventComponent::On(*Source, GAS_EVENT_KILL).AddLambda([&](const FGameplayEventData*){++Kills;});
    auto &HealthEvents = Target->GetSet<UMythicAttributeSet_Life>()->OnHealthSampleChanged;
    const auto H = HealthEvents.AddLambda([&](float, float After) {
        if (Nested || After!=5) return;
        Nested=Strike(Child);
    });
    auto Parent=MakeContext(5); TestTrue(TEXT("the first hit lands"),Strike(Parent));
    HealthEvents.Remove(H);
    UMythicEventComponent::On(*Target, GAS_EVENT_DEATH).Remove(D);
    UMythicEventComponent::On(*Source, GAS_EVENT_KILL).Remove(K);
    const auto* A=FMythicGameplayEffectContext::ExtractEffectContext(Parent); const auto* B=FMythicGameplayEffectContext::ExtractEffectContext(Child);
    TestTrue(TEXT("a separate lethal child hit ran inside the health change"),Nested);
    TestEqual(TEXT("parent owns only its actual health loss"),A->ResolvedDamage.HealthLost,5.0f);
    TestFalse(TEXT("parent does not claim the child's kill"),A->ResolvedDamage.bKilled);
    TestEqual(TEXT("child owns the remaining health loss"),B->ResolvedDamage.HealthLost,5.0f);
    TestTrue(TEXT("child owns the lethal transition"),B->ResolvedDamage.bKilled);
    TestEqual(TEXT("death is published exactly once"),Deaths,1);
    TestEqual(TEXT("kill is published exactly once"),Kills,1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityKillReceiptTest, "Mythic.Combat.Abilities.KillReceipts",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FAbilityKillReceiptTest::RunTest(const FString&) {
    FAbilityCombatFixture Fixture;
    UMythicCombatComponent *Source = Fixture.Combatant();
    UMythicCombatComponent *Target = Fixture.Combatant();
    AActor *Victim = Target->GetAvatarActor();
    auto *Presentation = NewObject<UMythicEntityPresentationComponent>(Victim);
    Victim->AddInstanceComponent(Presentation);
    Presentation->RegisterComponent();
    FMythicPublicIdentitySnapshot Appearance;
    Appearance.PublicKindTag = MythicEntityPresentationTags::EntityKindNpc;
    const auto Prepare = [&] {
        return Presentation->AuthorityPrepareEmbodiment(FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid()), Appearance);
    };
    if (!TestTrue(TEXT("victim embodiment prepared and active"), Prepare() && Presentation->AuthorityActivateEmbodiment())) {
        return false;
    }
    const FMythicEntityPresentationInstance VictimInstance = Presentation->GetPresentationInstance();
    FGameplayEffectContextHandle Hit = Source->MakeEffectContext();
    FGameplayEffectContextHandle Parent = Source->MakeEffectContext();
    FGameplayEffectContextHandle Child = Source->MakeEffectContext();
    FGameplayEffectContextHandle Lethal = Source->MakeEffectContext();
    auto *ParentContext = FMythicGameplayEffectContext::ExtractEffectContext(Parent);
    auto *ChildContext = FMythicGameplayEffectContext::ExtractEffectContext(Child);
    auto *LethalContext = FMythicGameplayEffectContext::ExtractEffectContext(Lethal);
    if (!ParentContext || !ChildContext || !LethalContext) {
        AddError(TEXT("the project GAS context factory is required"));
        return false;
    }
    auto Sealed = MakeShared<FMythicAbilityActionSource>();
    GetDefault<UMythicDamageApplication>()->CaptureActionAttributes(Source, *Sealed);
    const auto Apply = [&](const FGameplayEffectContextHandle &Handle, float Amount) {
        auto Snapshot = MakeShared<FMythicAbilityActionSnapshot>();
        Snapshot->Source = Sealed;
        Snapshot->RolledDamage = Amount;
        auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
        Context->ActionSnapshot = Snapshot;
        Context->DamageOrigin = GAS_HIT_SKILL;
        MythicMassHit::ActorHitsActor(*Source, *Victim, Handle);
    };

    int32 Delivered = 0, Received = 0, PreDeath = 0, Death = 0, Kills = 0;
    TOptional<FMythicTerminalKill> Receipt;
    FGameplayEventData CopiedKillEvent;
    UMythicEventComponent::On(*Source, GAS_EVENT_DMG_DELIVERED).AddLambda([&](const FGameplayEventData *) { ++Delivered; });
    UMythicEventComponent::On(*Target, GAS_EVENT_DMG_RECEIVED).AddLambda([&](const FGameplayEventData *Event) {
        ++Received;
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle);
        // The event reports the whole blow. A lethal one can only take the health that is left.
        TestTrue(TEXT("received is backed by accepted health loss"), Context && Context->ResolvedDamage.bAccepted
            && Context->ResolvedDamage.HealthLost > 0.f && Context->ResolvedDamage.HealthLost <= Event->EventMagnitude);
    });
    UMythicEventComponent::On(*Target, GAS_EVENT_DEATH_PRE).AddLambda([&](const FGameplayEventData *) { ++PreDeath; });
    UMythicEventComponent::On(*Target, GAS_EVENT_DEATH).AddLambda([&](const FGameplayEventData *) {
        ++Death;
        Presentation->AuthorityDeactivateEmbodiment();
    });
    UMythicEventComponent::On(*Source, GAS_EVENT_KILL).AddLambda([&](const FGameplayEventData *Event) {
        ++Kills;
        CopiedKillEvent = *Event;
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle);
        const auto *ActiveReceipt = Context ? Context->GetTerminalKill(*Event) : nullptr;
        if (TestNotNull(TEXT("the canonical dispatch stamps a terminal receipt"), ActiveReceipt)) {
            Receipt = *ActiveReceipt;
            TestTrue(TEXT("kill retains the old victim incarnation after deactivation"), ActiveReceipt->Instance == VictimInstance
                && ActiveReceipt->IsSameVictim(Victim) && !Presentation->GetPresentationInstance().IsValid());
            TestNull(TEXT("a copied event cannot replay a terminal receipt"), Context->GetTerminalKill(CopiedKillEvent));
            const auto Duplicate = Event->ContextHandle.Duplicate();
            const auto *DuplicateContext = FMythicGameplayEffectContext::ExtractEffectContext(Duplicate);
            TestTrue(TEXT("a derived effect cannot inherit a terminal receipt"), DuplicateContext && !DuplicateContext->GetTerminalKill(*Event));
        }
    });

    Apply(Hit, 14.f);
    bool bNested = false;
    auto &HealthEvents = Target->GetSet<UMythicAttributeSet_Life>()->OnHealthSampleChanged;
    const auto Nested = HealthEvents.AddLambda(
        [&](float, float) {
            if (!bNested) {
                bNested = true;
                Apply(Child, 8.f);
            }
        });
    Apply(Parent, 7.f);
    HealthEvents.Remove(Nested);
    TestEqual(TEXT("parent owns its seven points despite nested work"), ParentContext->ResolvedDamage.HealthLost, 7.f);
    TestEqual(TEXT("child owns its eight points"), ChildContext->ResolvedDamage.HealthLost, 8.f);
    Apply(Lethal, 200.f);

    TestEqual(TEXT("each hit is delivered once"), Delivered, 4);
    TestEqual(TEXT("each loss is received once"), Received, 4);
    TestEqual(TEXT("one PreDeath"), PreDeath, 1);
    TestEqual(TEXT("one Death"), Death, 1);
    TestEqual(TEXT("one Kill"), Kills, 1);
    TestTrue(TEXT("the last hit owns the kill"), LethalContext->ResolvedDamage.bKilled);
    TestNull(TEXT("the terminal receipt expires on return"), LethalContext->GetTerminalKill(CopiedKillEvent));
    TestTrue(TEXT("the same actor can prepare a new pooled incarnation"), Prepare() && Presentation->AuthorityActivateEmbodiment());
    TestTrue(TEXT("an old terminal receipt rejects the pooled actor's new incarnation"), Receipt && !Receipt->IsSameVictim(Victim));
    TSet<UMythicGA_AbilityWindow::FVisitedTarget> Visits;
    const UMythicGA_AbilityWindow::FVisitedTarget Original{Victim, VictimInstance};
    const UMythicGA_AbilityWindow::FVisitedTarget Reused{Victim, Presentation->GetPresentationInstance()};
    Visits.Add(Original);
    TestTrue(TEXT("terminal bookkeeping recognizes a previously visited victim generation"), Visits.Contains(Original));
    TestFalse(TEXT("terminal bookkeeping does not alias pooled incarnations"), Visits.Contains(Reused));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilitySavedCastTest,"Mythic.Combat.Abilities.SavedCastKeepsStats",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilitySavedCastTest::RunTest(const FString&) {
    FAbilityCombatFixture F; auto* Source=F.Combatant(); auto* Target=F.Combatant();
    const auto Ranged=FGameplayTag::RequestGameplayTag(TEXT("Ability.Action.Reach.Ranged"));
    const auto Outgoing=UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute();
    const auto Burn=UMythicAttributeSet_Offense::GetApplyBurnOnHitChanceAttribute();
    auto Snapshot=MakeShared<FMythicAbilityActionSnapshot>(); Snapshot->RolledDamage=100;
    Snapshot->Facets.AddTag(Ranged);
    FMythicGameplayEffectContext Live;
    const auto CheckLive = [&](const TCHAR *Label, float Expected) {
        float Current;
        TestTrue(Label, Live.ReadSource(*Source, Outgoing, Snapshot->Facets, {}, Current) && Current == Expected);
    };
    CheckLive(TEXT("The first contact sees the unmodified base"), 1.f);
    FString Refusal;
    if (!TestTrue(TEXT("the caster wears the bonuses"), Source->SetPermanentStats({
            {FGuid(1, 0, 0, 0), Outgoing, EGameplayModOp::AddBase, .75f},
            {FGuid(2, 0, 0, 0), UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute(), EGameplayModOp::AddBase, .75f},
            {FGuid(3, 0, 0, 0), Burn, EGameplayModOp::AddBase, .75f}}, Refusal))) return false;
    auto Sealed=MakeShared<FMythicAbilityActionSource>(); Sealed->StateTags = UMythicTagComponent::Read(Source);
    GetDefault<UMythicDamageApplication>()->CaptureActionAttributes(Source,*Sealed);
    GetDefault<UMythicDamageCalculation>()->CaptureActionAttributes(Source,*Sealed);
    Snapshot->Source=Sealed;
    Sealed->FinishCapture();
    CheckLive(TEXT("The next contact gains the bonus"), 1.75f);
    const auto Procs = UMythicStatusRegistry::OnHitFor(Source);
    const auto *BurnProc = Procs.FindByPredicate([&](const auto &Row) {
        return Row.Chance.AttributeToCapture == Burn;
    });
    if (!TestNotNull(TEXT("the sealed Burn roll is registered"), BurnProc)) return false;
    auto Key = MythicCombat::ReserveHit(Source->GetAvatarActor(), nullptr);
    const float Cap = GetDefault<UMythicCombatSettings>()->ProbabilitySoftCap;
    const float Bound = MythicCombat::DiminishProbability(.75f, Cap);
    const auto Qualifies = [&] {
        const MythicCombat::FHitRolls Rolls(Key);
        return MythicCombat::RollSucceeds(Bound, Rolls.Roll(MythicCombat::ERollLane::CriticalHit))
            && MythicCombat::RollSucceeds(Bound, Rolls.Branch(BurnProc->RollId).Roll(MythicCombat::ERollLane::StatusProc));
    };
    while (!Qualifies() && Key.HitIndex < MAX_uint8) ++Key.HitIndex;
    if (!TestTrue(TEXT("one reserved roll qualifies for both chances"), Qualifies())) return false;
    if (!TestTrue(TEXT("the caster takes the bonuses off"), Source->SetPermanentStats({}, Refusal))) return false;
    CheckLive(TEXT("The live contact loses the bonus"), 1.f);
    Source->SetNumericAttributeBase(Outgoing,50);
    CheckLive(TEXT("A subsequent contact reads the changed base"), 50.f);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(),10000);
    UMythicAttributeSet_Life::SeedHealth(*Target, 10000);
    const auto Strike=[&]() {
        auto Context=Source->MakeEffectContext(); auto* C=FMythicGameplayEffectContext::ExtractEffectContext(Context);
        C->ActionSnapshot=Snapshot; C->ActionFacets=Snapshot->Facets; C->DamageOrigin=GAS_HIT_SKILL;
        C->SetCriticalHit(false); C->SetIntent(BurnProc->Type, false);
        MythicMassHit::ActorHitsActor(*Source,*Target->GetAvatarActor(),Context);
        return C->ResolvedDamage.HealthLost;
    };
    TestEqual(TEXT("the saved cast keeps the bonus its caster has since lost"),Strike(),175.0f);
    FMythicGameplayEffectContext Intents; Intents.ActionSnapshot=Snapshot; Intents.SourceRolls=Key;
    const FGameplayTagContainer Nobody;
    UMythicDamageCalculation::ResolveActionIntents(Intents, &Nobody, Procs);
    TestTrue(TEXT("the saved chances still qualify"),Intents.IsCriticalHit() && Intents.HasIntent(BurnProc->Type));
    Intents.SetCriticalHit(true); Intents.SetIntent(BurnProc->Type, false);
    UMythicDamageCalculation::ResolveActionIntents(Intents, &Nobody, Procs);
    TestTrue(TEXT("a rune's explicit critical override is preserved"),Intents.IsCriticalHit());
    TestFalse(TEXT("an explicit proc veto is preserved"),Intents.HasIntent(BurnProc->Type));
    return true;
}
#endif
