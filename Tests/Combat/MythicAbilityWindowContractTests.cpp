#include "Misc/AutomationTest.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/GAS/MythicHeldEffects.h"
#include "Tests/GAS/MythicModifierTrial.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameplayEffect.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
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
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "UI/ViewModels/MythicPlayerStatusViewModel.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Misc/ScopeExit.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Rewards/LootScaling.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Combat/MythicTestEffects.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Combat/MythicAbilityWindowTestProbe.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationTags.h"

namespace {
UGameplayEffect* AttributeEffect(FGameplayAttribute Attribute,float Amount,EGameplayEffectDurationType Duration=EGameplayEffectDurationType::Instant,EGameplayModOp::Type Op=EGameplayModOp::Additive) {
    auto* GE=NewObject<UGameplayEffect>(); GE->DurationPolicy=Duration;
    auto& Modifier=GE->Modifiers.AddDefaulted_GetRef(); Modifier.Attribute=Attribute;
    Modifier.ModifierOp=Op; Modifier.ModifierMagnitude=FGameplayEffectModifierMagnitude(FScalableFloat(Amount));
    return GE;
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
            const auto Before = ASC->GetActiveEffects(FGameplayEffectQuery());
            const FGuid A=ASC->GrantOwnedShield(Source,Activation,TEXT("Bell"),40,6);
            const FGuid B=ASC->GrantOwnedShield(Source,Activation,TEXT("Rune"),30,10);
            Test.TestTrue(TEXT("both source contributions are granted"),A.IsValid() && B.IsValid());
            Test.TestTrue(TEXT("neither grant allocates a GAS effect"), Before == ASC->GetActiveEffects(FGameplayEffectQuery()));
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
        UMythicAttributeSet_Defense::SeedShield(*ASC, 10);
        ASC->ApplyGameplayEffectToSelf(AttributeEffect(UMythicAttributeSet_Defense::GetShieldChangeAttribute(), 2,
            EGameplayEffectDurationType::Instant, EGameplayModOp::Multiplicitive), 1, ASC->MakeEffectContext());
        Test.TestEqual(TEXT("A multiplier scales the existing points once"), ASC->GetSet<UMythicAttributeSet_Defense>()->GetShield(), 20.f);
        const auto Shield=ASC->GrantOwnedShield(ASC->GetAvatarActor(),FGuid::NewGuid(),TEXT("Dawn"),20,4);
        Test.TestEqual(TEXT("grant amounts use evaluated shield units"),ASC->GetSet<UMythicAttributeSet_Defense>()->GetShield(),40.0f);
        ASC->RemoveOwnedShield(Shield);
        Test.TestEqual(TEXT("removal preserves the unrelated multiplied shield"),ASC->GetSet<UMythicAttributeSet_Defense>()->GetShield(),20.0f);

        const auto Maximum = UMythicAttributeSet_Defense::GetMaxShieldAttribute();
        const auto Penalty = ASC->ApplyGameplayEffectToSelf(AttributeEffect(Maximum, -1050.f, EGameplayEffectDurationType::Infinite),
            1.f, ASC->MakeEffectContext());
        const FGuid Partial = ASC->GrantOwnedShield(ASC->GetAvatarActor(), FGuid::NewGuid(), TEXT("Dawn"), 100.f, 4.f);
        Test.TestEqual(TEXT("a negative modifier leaves room for half the grant"), ASC->GetOwnedShieldRemaining(Partial), 50.f);
        ASC->RemoveActiveGameplayEffect(Penalty);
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
        auto* GE=NewObject<UGameplayEffect>(); GE->DurationPolicy=EGameplayEffectDurationType::Instant;
        GE->Executions.AddDefaulted_GetRef().CalculationClass=UMythicDamageApplication::StaticClass();
        auto Context=Source->MakeEffectContext();
        FMythicGameplayEffectContext::ExtractEffectContext(Context)->DamageOrigin=GAS_HIT_DIRECTWEAPON;
        Source->ApplyGameplayEffectToTarget(GE,Target,1,Context);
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
        Target->InitAbilityActorInfo(Target->GetOwner(), nullptr);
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
    UMythicAttributeSet_Life::SeedHealth(*ASC, 90);
    auto* Heal=AttributeEffect(UMythicAttributeSet_Life::GetHealingAttribute(),50);
    int32 Calls=0;
    ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_HEAL_RECEIVED).AddLambda([&](const FGameplayEventData*) {
        if (++Calls==1) {
            UMythicAttributeSet_Life::SeedHealth(*ASC, 10);
            ASC->ApplyGameplayEffectToSelf(Heal,1,ASC->MakeEffectContext());
        }
    });
    auto Context=ASC->MakeEffectContext(); ASC->ApplyGameplayEffectToSelf(Heal,1,Context);
    const auto* Receipt=FMythicGameplayEffectContext::ExtractEffectContext(Context);
    TestEqual(TEXT("the original heal records its own actual gain"),Receipt->ResolvedHealing.Gained,10.0f);
    TestEqual(TEXT("overheal belongs only to that resolved application"),Receipt->ResolvedHealing.Unused,40.0f);
    TestEqual(TEXT("nested healing really ran after the first heal"),ASC->GetSet<UMythicAttributeSet_Life>()->GetHealth(),60.0f);
    ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_HEAL_RECEIVED).Clear();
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
    UMythicAbilitySystemComponent *ASC = Fixture.Combatant();
    ASC->SetIsReplicated(true);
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
    ASC->CacheIsNetSimulated();
    Defense->ResetCcAndBuildupState();
    for (const auto Meter : Meters) {
        Defense->ReceiveBuildup(Meter, Amount, ASC->MakeEffectContext());
        TestEqual(TEXT("clients cannot clear or add points"), Defense->ReadBuildup(Meter), Amount);
    }
    ASC->GetOwner()->SetRole(ROLE_Authority);
    ASC->CacheIsNetSimulated();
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
            auto *Armor = AttributeEffect(Stat, Scale, EGameplayEffectDurationType::Infinite, EGameplayModOp::MultiplyCompound);
            const auto Equipped = ASC->ApplyGameplayEffectToSelf(Armor, 1.f, ASC->MakeEffectContext());
            if (!TestTrue(TEXT("armor is equipped"), Equipped.IsValid())) return false;
            TestEqual(TEXT("equipping leaves earlier hits untouched"), Defense->ReadBuildup(Meter), MassPoints);
            Defense->ReceiveBuildup(Meter, Hit, ASC->MakeEffectContext());
            const float Expected = MassPoints + Hit * Scale;
            FMythicStatusMeters::Accumulate(MassPoints, Hit, Scale, Threshold, false);
            TestEqual(TEXT("the shared rule scales only the new hit"), MassPoints, Expected, UE_KINDA_SMALL_NUMBER);
            ASC->RemoveActiveGameplayEffect(Equipped);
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
    int32 Commits = 0;
    const auto Handle = ASC->OnGameplayEffectAppliedDelegateToSelf.AddLambda(
        [&Commits](UAbilitySystemComponent *, const FGameplayEffectSpec &, FActiveGameplayEffectHandle) { ++Commits; });
    ON_SCOPE_EXIT { ASC->OnGameplayEffectAppliedDelegateToSelf.Remove(Handle); };

    Clock->SetPaused(true);
    const double Start = Clock->GetWorldTime();
    const double Window = static_cast<double>(Amount) / Rate;
    ASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Utility>(ASC->GetOwnerActor()));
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
    TestTrue(TEXT("no periodic or active GE performs the work"), ASC->GetActiveEffects(FGameplayEffectQuery()).IsEmpty());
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
    TestEqual(TEXT("neither buildup nor expiry applies an effect"), Commits, 0);

    const auto *Stun = Registry->FindStatusByMeter(EMythicStatusMeter::Stun);
    const auto *Stagger = Registry->FindStatusByMeter(EMythicStatusMeter::Stagger);
    if (!TestTrue(TEXT("the status library includes stun and stagger"), Stun && Stagger)) return false;
    const auto IsLit = [&](FGameplayTag Tag) {
        return HUD->GetStatusBadges().ContainsByPredicate([Tag](const FMythicStatusBadgeEntry &Entry) {
            return Entry.bActive && Entry.GrantedStateTag == Tag;
        });
    };
    ASC->AddLooseGameplayTag(Stagger->GrantedStateTag);
    TestTrue(TEXT("stagger lights its own badge"), IsLit(Stagger->GrantedStateTag));
    TestFalse(TEXT("stagger alone leaves stun dark"), IsLit(Stun->GrantedStateTag));
    ASC->AddLooseGameplayTag(Stun->GrantedStateTag);
    TestTrue(TEXT("a separate stun lights both"), IsLit(Stun->GrantedStateTag) && IsLit(Stagger->GrantedStateTag));
    ASC->RemoveLooseGameplayTag(Stun->GrantedStateTag);
    TestFalse(TEXT("stun can expire while stagger is still active"), IsLit(Stun->GrantedStateTag));
    ASC->RemoveLooseGameplayTag(Stagger->GrantedStateTag);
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
    const auto Query = FGameplayEffectQuery::MakeQuery_MatchAnyOwningTags(Slow->GrantedStateTag.GetSingleTagContainer());
    const auto Handles = Target->GetActiveEffects(Query);
    if (!TestEqual(TEXT("two appliers retain distinct effects"), Handles.Num(), 2)) {
        return false;
    }
    float Expected = 1.0f;
    for (const auto Handle : Handles) {
        const auto *Effect = Target->GetActiveGameplayEffect(Handle);
        if (!TestNotNull(TEXT("the live effect resolves"), Effect)) {
            return false;
        }
        TestEqual(TEXT("the authored duration cap applies"), Effect->GetDuration(), Settings->MaxStatusDurationSeconds);
        const float Magnitude = Effect->Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE);
        Expected *= 1.0f - FMath::Min(Settings->MaxControlReduction, Magnitude);
    }
    TestEqual(TEXT("independent source groups multiply once each"), Read(), FMath::Max(Settings->MinControlMultiplier, Expected));
    int32 Reads = 0;
    if (FParse::Value(FCommandLine::Get(), TEXT("MythicStatusReads="), Reads) && Reads > 0) {
        const auto Measure = [&](const TCHAR *Label, auto ReadFactor) {
            double Total = 0.0;
            const uint64 Start = FPlatformTime::Cycles64();
            for (int32 Index = 0; Index < Reads; ++Index) {
                Total += ReadFactor();
            }
            const double Milliseconds = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - Start);
            AddInfo(FString::Printf(TEXT("%s, %d Slow reads in %.4f ms"), Label, Reads, Milliseconds));
            return Total;
        };
        const double Queried = Measure(TEXT("GAS owning-tag query and handle lookups"), [&] {
            float Product = 1.0f;
            for (const auto Handle : Target->GetActiveEffects(Query)) {
                const auto *Effect = Target->GetActiveGameplayEffect(Handle);
                const float Value = Effect->Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE);
                Product *= 1.0f - FMath::Min(Settings->MaxControlReduction, Value);
            }
            return FMath::Max(Settings->MinControlMultiplier, Product);
        });
        TestEqual(TEXT("both paths read the same combined control"), Measure(TEXT("status registry"), Read), Queried);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLiveIntentTest, "Mythic.Combat.WeaponDamage.LiveSourceIntents",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicLiveIntentTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    auto *Source = Fixture.Combatant();
    const auto Class = MythicWeaponDamage::GetCalculationEffectClass();
    auto Direct = Source->MakeOutgoingSpec(Class, 1, Source->MakeEffectContext());
    auto Applied = Source->MakeOutgoingSpec(Class, 1, Source->MakeEffectContext());
    if (!TestTrue(TEXT("both native calculation specs exist"), Direct.IsValid() && Applied.IsValid())) {
        return false;
    }
    auto *Result = FMythicGameplayEffectContext::ExtractEffectContext(Direct.Data->GetContext());
    auto *Reference = FMythicGameplayEffectContext::ExtractEffectContext(Applied.Data->GetContext());
    if (!TestNotNull(TEXT("direct context"), Result) || !TestNotNull(TEXT("applied context"), Reference)) {
        return false;
    }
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
    auto *Talent = AttributeEffect(Attribute, Chance, EGameplayEffectDurationType::Infinite);
    Talent->Modifiers[0].SourceTags.RequireTags.AddTag(GAS_ABILITY_TYPE_SKILL);
    Talent->Modifiers[0].TargetTags.RequireTags.AddTag(GAS_STATE_HEALTH_CRITICAL);
    const auto Handle = Source->ApplyGameplayEffectToSelf(Talent, 1, Source->MakeEffectContext());
    const auto Compare = [&](const TCHAR *Label, bool bExpected) {
        Result->SourceRolls = Reference->SourceRolls = Key;
        Result->SetCalculatedIntent(BurnProc->Type, false);
        Reference->SetCalculatedIntent(BurnProc->Type, false);
        TestTrue(TEXT("pure source pass uses the existing captures"), UMythicDamageCalculation::TryResolveSource(*Source, Direct));
        TestTrue(TEXT("instant reference calculation executes"), Source->ApplyGameplayEffectSpecToSelf(*Applied.Data).WasSuccessfullyApplied());
        TestEqual(Label, Result->HasIntent(BurnProc->Type), bExpected);
        TestEqual(TEXT("source roll agrees with full GAS application"), Result->HasIntent(BurnProc->Type), Reference->HasIntent(BurnProc->Type));
        TestTrue(TEXT("neither path redraws the reserved roll"), Result->SourceRolls == Key && Reference->SourceRolls == Key);
    };
    Source->AddLooseGameplayTag(GAS_STATE_HEALTH_CRITICAL);
    Compare(TEXT("a missing spec facet suppresses the proc"), false);
    Direct.Data->CapturedSourceTags.GetSpecTags().AddTag(GAS_ABILITY_TYPE_SKILL);
    Applied.Data->CapturedSourceTags.GetSpecTags().AddTag(GAS_ABILITY_TYPE_SKILL);
    Compare(TEXT("an equipped talent added after capture applies"), true);
    Source->RemoveLooseGameplayTag(GAS_STATE_HEALTH_CRITICAL);
    Compare(TEXT("the current self tags qualify the target half of a modifier"), false);
    Source->RemoveActiveGameplayEffect(Handle);
    Direct.Data->DynamicGrantedTags.AddTag(GAS_STATE_HEALTH_CRITICAL);
    TestFalse(TEXT("a spec with granted tags stays with the ASC"), UMythicDamageCalculation::TryResolveSource(*Source, Direct));
    TestFalse(TEXT("a target application never runs as an intent calculation"),
              UMythicDamageCalculation::CanResolveSourceDirectly(*Source, MythicWeaponDamage::GetApplicationEffectClass().GetDefaultObject()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTargetContextTest, "Mythic.Combat.WeaponDamage.TargetContexts",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicTargetContextTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    auto *Source = Fixture.Combatant();
    const auto AbilityHandle = Source->GiveAbility(FGameplayAbilitySpec(UMythicGameplayAbility::StaticClass()));
    if (!TestTrue(TEXT("damage ability activates"), Source->TryActivateAbility(AbilityHandle))) {
        return false;
    }
    auto *Granted = Source->FindAbilitySpecFromHandle(AbilityHandle);
    auto *Ability = Granted ? Cast<UMythicGameplayAbility>(Granted->GetPrimaryInstance()) : nullptr;
    if (!TestNotNull(TEXT("damage ability is instanced"), Ability)) {
        return false;
    }
    const auto *Settings = GetDefault<UMythicCombatSettings>();
    Source->ApplyGameplayEffectToSelf(AttributeEffect(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), Settings->MinChipDamage),
                                      1.0f, Source->MakeEffectContext());
    auto Spec = Ability->MakeDamageContainerSpec(MythicWeaponDamage::MakeDamageContainer());
    TArray<FHitResult> Hits;
    TArray<FGameplayEffectContextHandle> Received;
    for (auto *Target : {Fixture.Combatant(), Fixture.Combatant()}) {
        AActor *Actor = Target->GetAvatarActor();
        Hits.Emplace(Actor, nullptr, Actor->GetActorLocation(), FVector::UpVector);
        Target->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED).AddLambda([&, Actor](const FGameplayEventData *Event) {
            const FHitResult *Hit = Event->ContextHandle.GetHitResult();
            TestTrue(TEXT("each recipient gets its own hit"), Hit && Hit->GetActor() == Actor);
            Received.Add(Event->ContextHandle);
        });
    }
    Ability->AddTargetsToDamageContainerSpec(Spec, Hits, {});
    const auto Effects = Ability->ApplyDamageContainerSpec(Spec);
    TestTrue(TEXT("the calculation still returns a completed instant handle"),
             Effects.Num() == Hits.Num() + 1 && Effects[0].WasSuccessfullyApplied() && !Effects[0].IsValid());
    TestNull(TEXT("the shared context remains free of target data"), Spec.EffectContextHandle.GetHitResult());
    if (TestEqual(TEXT("one damage event per target"), Received.Num(), Hits.Num())) {
        TestTrue(TEXT("settlement contexts are independent"), Received[0].Get() != Received[1].Get());
    }
    int32 Applied = 0;
    const auto Listener = Source->OnGameplayEffectAppliedDelegateToSelf.AddLambda(
        [&](UAbilitySystemComponent *, const FGameplayEffectSpec &Effect, FActiveGameplayEffectHandle) {
            Applied += Effect.Def == GetDefault<UMythicGE_WeaponDamageCalculation>();
        });
    Ability->ApplyDamageContainerSpec(Spec);
    TestEqual(TEXT("observed calculations still notify the ASC"), Applied, 1);
    Source->OnGameplayEffectAppliedDelegateToSelf.Remove(Listener);
    Source->GameplayEffectApplicationQueries.Add(FGameplayEffectApplicationQuery::CreateLambda(
        [](const FActiveGameplayEffectsContainer &, const FGameplayEffectSpec &Effect) {
            return Effect.Def != GetDefault<UMythicGE_WeaponDamageCalculation>();
        }));
    int32 Emitted = 0;
    auto &Pre = Source->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_PRE);
    const auto BeforeHit = Pre.AddLambda([&](const FGameplayEventData *) { ++Emitted; });
    const int32 PriorHits = Received.Num();
    const auto Blocked = Ability->ApplyDamageContainerSpec(Spec);
    Source->GenericGameplayEventCallbacks.FindChecked(GAS_EVENT_DMG_PRE).Remove(BeforeHit);
    TestEqual(TEXT("a blocked calculation emits no pre-hit event"), Emitted, 0);
    TestEqual(TEXT("a blocked calculation stops every target"), Received.Num(), PriorHits);
    TestTrue(TEXT("an immunity query can still deny the source calculation"),
             Blocked.Num() == 1 && !Blocked[0].WasSuccessfullyApplied());
    Source->GameplayEffectApplicationQueries.Pop();
    Source->ClearAbility(AbilityHandle);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityDirectControlTest,"Mythic.Combat.Abilities.DirectControlAdmission",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityDirectControlTest::RunTest(const FString&) {
    FAbilityCombatFixture F; auto* Source=F.Combatant();
    auto* Player=F.World->SpawnActor<AMythicPlayerState>(); InitializeAbilityTestPlayer(Player);
    if (!TestNotNull(TEXT("a possessed player receives the control"),InitializeAbilityTestAvatar(Player))) return false;
    auto* ASC=Player->GetMythicAbilitySystemComponent();
    const auto* Stun=LoadObject<UMythicStatusEffectDefinition>(nullptr,TEXT("/Game/Mythic/GAS/Statuses/DA_Status_Stun.DA_Status_Stun"));
    if (!TestNotNull(TEXT("canonical stun is authored"),Stun)) return false;
    const auto Config=FMythicCrowdControlRules::ConfigForTier(GetDefault<UMythicCombatSettings>()->CcEscalationByTier,-1);
    int32 ApplyEvents=0;
    ASC->GenericGameplayEventCallbacks.FindOrAdd(FGameplayTag::RequestGameplayTag(TEXT("Event.ApplyStatus"))).AddLambda([&](const FGameplayEventData*){++ApplyEvents;});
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
    TestTrue(TEXT("direct ability control grants canonical immunity"),ASC->HasMatchingGameplayTag(GAS_IMMUNE_HARDCC));
    TestFalse(TEXT("immunity blocks the next direct application"),UMythicStatusRegistry::ApplyStatusEffect(ASC,Stun,Source->GetAvatarActor(),nullptr,1));
    TestEqual(TEXT("only successful applications publish ApplyStatus"),ApplyEvents,Config.ImmunityTriggerCount-1);
    auto* NoDefense=F.Combatant(false);
    TestFalse(TEXT("missing control policy fails closed"),UMythicStatusRegistry::ApplyStatusEffect(NoDefense,Stun,Source->GetAvatarActor(),nullptr,1));
    ASC->GenericGameplayEventCallbacks.FindOrAdd(FGameplayTag::RequestGameplayTag(TEXT("Event.ApplyStatus"))).Clear();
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
    TestEqual(TEXT("both cues are represented in GAS"),Target->GetTagCount(Tag),2);
    TestEqual(TEXT("repeating the same activation does not add a cue"),Target->AddAbilityGameplayCue(Tag,First),FirstId);
    auto* Window=NewObject<UMythicAbilityWindowTestProbe>(Target->GetOwner());
    Window->bCleaned=false; Window->Cues.Add({Target,Tag,FirstId});
    Window->InvalidatedActors.Add(Target->GetAvatarActor());
    Window->CleanupWindow();
    TestEqual(TEXT("the second caster's cue remains"),Target->GetTagCount(Tag),1);
    TestFalse(TEXT("duplicate cleanup cannot remove another caster's cue"),Target->RemoveAbilityGameplayCue(FirstId));
    Target->InitAbilityActorInfo(Target->GetOwner(),F.World->SpawnActor<AActor>());
    TestFalse(TEXT("avatar replacement cannot resurrect a removed source cue"),Target->RemoveAbilityGameplayCue(FirstId));
    TestTrue(TEXT("second caster can independently end its cue"),Target->RemoveAbilityGameplayCue(SecondId));
    TestEqual(TEXT("all owned cue state is released"),Target->GetTagCount(Tag),0);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityTalentDurationTest,"Mythic.Combat.Abilities.TalentStatusDuration",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityTalentDurationTest::RunTest(const FString&) {
    FAbilityCombatFixture F;
    auto* Player=F.World->SpawnActor<AMythicPlayerState>(); InitializeAbilityTestPlayer(Player);
    auto* ASC=Player->GetMythicAbilitySystemComponent();
    const auto* Slow=LoadObject<UMythicStatusEffectDefinition>(nullptr,TEXT("/Game/Mythic/GAS/Statuses/DA_Status_Slow.DA_Status_Slow"));
    if (!TestNotNull(TEXT("canonical slow is authored"),Slow)) return false;
    auto *Talent = NewObject<UTalentDefinition>(Player);
    auto &Clause = Talent->Triggers.AddDefaulted_GetRef();
    Clause.TriggerEvent = GAS_EVENT_KILL;
    Clause.Target = EMythicTriggerTarget::Self;
    Clause.StatusToApply = Slow->StatusType;
    Clause.Duration = 1.25f;
    const auto Handle = ASC->GiveAbility(FGameplayAbilitySpec(UMythicTestTriggeredAbility::StaticClass(), 1, INDEX_NONE, Talent));
    const auto *Spec = ASC->FindAbilitySpecFromHandle(Handle);
    if (!TestTrue(TEXT("A status talent activates"), Spec && Spec->IsActive())) return false;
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
    const auto Listener=ASC->GenericGameplayEventCallbacks.FindOrAdd(StatusEvent).AddLambda([&](const FGameplayEventData* Applied) {
        ++AppliedStatuses;
        const auto* Child=FMythicGameplayEffectContext::ExtractEffectContext(Applied->ContextHandle);
        AppliedContext = Applied->ContextHandle;
        TestTrue(TEXT("A status keeps its cast and the talent that applied it"), Child
            && Child->SourceActivationId == Parent->SourceActivationId && Child->GetReactions().Num() == 1);
        TestTrue(TEXT("periodic status owns its payload without inheriting parent action damage or facets"),Child && Child->DamageOrigin==GAS_HIT_PERIODIC && !Child->ActionSnapshot && Child->ActionId.IsNone() && Child->ActionFacets.IsEmpty());
    });
    ON_SCOPE_EXIT { ASC->GenericGameplayEventCallbacks.FindOrAdd(StatusEvent).Remove(Listener); };
    ASC->HandleGameplayEvent(GAS_EVENT_KILL,&Event);
    const auto Times=ASC->GetActiveEffectsTimeRemaining(FGameplayEffectQuery::MakeQuery_MatchAnyOwningTags(Slow->GrantedStateTag.GetSingleTagContainer()));
    TestTrue(TEXT("a real talent event applies its authored duration instead of the status default"),
        Times.ContainsByPredicate([](float Seconds){return Seconds>1.2f && Seconds<=1.251f;}));
    TestEqual(TEXT("status-only talent emitted exactly one admitted application"),AppliedStatuses,1);
    ASC->RemoveActiveEffectsWithGrantedTags(Slow->GrantedStateTag.GetSingleTagContainer());
    Event.ContextHandle = AppliedContext;
    ASC->HandleGameplayEvent(GAS_EVENT_KILL, &Event);
    TestEqual(TEXT("The status cannot trigger its own grant again"), AppliedStatuses, 1);
    TestFalse(TEXT("The cycle cannot reapply slow"), ASC->HasMatchingGameplayTag(Slow->GrantedStateTag));
    Event.ContextHandle = Root;
    ASC->HandleGameplayEvent(GAS_EVENT_KILL, &Event);
    TestEqual(TEXT("A separate hit still triggers the same grant"), AppliedStatuses, 2);
    ASC->ClearAbility(Handle);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityActionSnapshotTest,"Mythic.Combat.Abilities.ActionSnapshotAndSettlement",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityActionSnapshotTest::RunTest(const FString&) {
    FAbilityCombatFixture F; auto* Source=F.Combatant(); auto* Target=F.Combatant();
    auto* GE=NewObject<UGameplayEffect>(); GE->DurationPolicy=EGameplayEffectDurationType::Instant;
    GE->Executions.AddDefaulted_GetRef().CalculationClass=UMythicDamageApplication::StaticClass();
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
    auto First=MakeContext(); Source->ApplyGameplayEffectToTarget(GE,Target,1,First);
    const auto* C=FMythicGameplayEffectContext::ExtractEffectContext(First);
    TestTrue(TEXT("authored action is accepted"),C->ResolvedDamage.bAccepted);
    TestEqual(TEXT("weapon and postcommit offensive gear do not replace sealed action damage"),C->ResolvedDamage.Attempted,50.0f);
    TestEqual(TEXT("current target shield absorbs its exact share"),C->ResolvedDamage.ShieldAbsorbed,30.0f);
    TestEqual(TEXT("the remaining action damage reaches health"),C->ResolvedDamage.HealthLost,20.0f);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute(),1);
    UMythicAttributeSet_Life::SeedHealth(*Target, 10);
    auto DeathPre=Target->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DEATH_PRE).AddLambda([&](const FGameplayEventData*) {
        Target->ApplyGameplayEffectToSelf(AttributeEffect(UMythicAttributeSet_Life::GetHealingAttribute(),1),1,Target->MakeEffectContext());
    });
    auto Second=MakeContext(); Source->ApplyGameplayEffectToTarget(GE,Target,1,Second);
    const auto* D=FMythicGameplayEffectContext::ExtractEffectContext(Second);
    TestEqual(TEXT("recipient mitigation is read at impact"),D->ResolvedDamage.Attempted,100.0f);
    TestEqual(TEXT("overkill records actual health loss before the separate death-pre heal"),D->ResolvedDamage.HealthLost,10.0f);
    TestFalse(TEXT("death prevention is not reported as a kill"),D->ResolvedDamage.bKilled);
    TestEqual(TEXT("death-pre heal remains real health"),Target->GetSet<UMythicAttributeSet_Life>()->GetHealth(),1.0f);
    Target->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DEATH_PRE).Remove(DeathPre);
    UMythicAttributeSet_Life::SeedHealth(*Target, 10);
    bool bHealed=false; float NestedGain=0;
    auto &HealthEvents = Target->GetSet<UMythicAttributeSet_Life>()->OnHealthSampleChanged;
    const auto OnHealth = HealthEvents.AddLambda([&](float, float After) {
        if (bHealed || After>0) return;
        bHealed=true; auto HealingContext=Target->MakeEffectContext();
        Target->ApplyGameplayEffectToSelf(AttributeEffect(UMythicAttributeSet_Life::GetHealingAttribute(),1),1,HealingContext);
        NestedGain=FMythicGameplayEffectContext::ExtractEffectContext(HealingContext)->ResolvedHealing.Gained;
    });
    auto Third=MakeContext(); Source->ApplyGameplayEffectToTarget(GE,Target,1,Third);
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
    auto* GE=NewObject<UGameplayEffect>(); GE->DurationPolicy=EGameplayEffectDurationType::Instant;
    GE->Executions.AddDefaulted_GetRef().CalculationClass=UMythicDamageApplication::StaticClass();
    auto Sealed=MakeShared<FMythicAbilityActionSource>(); GetDefault<UMythicDamageApplication>()->CaptureActionAttributes(Source,*Sealed);
    const auto MakeContext=[&](float Amount) {
        auto Handle=Source->MakeEffectContext(); auto* C=FMythicGameplayEffectContext::ExtractEffectContext(Handle);
        auto Snapshot=MakeShared<FMythicAbilityActionSnapshot>(); Snapshot->Source=Sealed; Snapshot->RolledDamage=Amount;
        C->ActionSnapshot=Snapshot; return Handle;
    };
    UMythicAttributeSet_Life::SeedHealth(*Target, 10);
    int32 Deaths=0,Kills=0; bool Nested=false; auto Child=MakeContext(10);
    const auto D=Target->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DEATH).AddLambda([&](const FGameplayEventData*){++Deaths;});
    const auto K=Source->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_KILL).AddLambda([&](const FGameplayEventData*){++Kills;});
    auto &HealthEvents = Target->GetSet<UMythicAttributeSet_Life>()->OnHealthSampleChanged;
    const auto H = HealthEvents.AddLambda([&](float, float After) {
        if (Nested || After!=5) return;
        Nested=true; Source->ApplyGameplayEffectToTarget(GE,Target,1,Child);
    });
    auto Parent=MakeContext(5); Source->ApplyGameplayEffectToTarget(GE,Target,1,Parent);
    HealthEvents.Remove(H);
    Target->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DEATH).Remove(D);
    Source->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_KILL).Remove(K);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityDirectHealthSettlementTest, "Mythic.Combat.Abilities.DirectHealthEventSettlement",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FAbilityDirectHealthSettlementTest::RunTest(const FString&) {
    FAbilityCombatFixture Fixture;
    UMythicAbilitySystemComponent *Source = Fixture.Combatant();
    UMythicAbilitySystemComponent *Target = Fixture.Combatant();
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
    FGameplayEffectContextHandle Periodic = Source->MakeEffectContext();
    FGameplayEffectContextHandle Lethal = Source->MakeEffectContext();
    auto *HitContext = FMythicGameplayEffectContext::ExtractEffectContext(Hit);
    auto *ParentContext = FMythicGameplayEffectContext::ExtractEffectContext(Parent);
    auto *ChildContext = FMythicGameplayEffectContext::ExtractEffectContext(Child);
    auto *PeriodicContext = FMythicGameplayEffectContext::ExtractEffectContext(Periodic);
    auto *LethalContext = FMythicGameplayEffectContext::ExtractEffectContext(Lethal);
    if (!HitContext || !ParentContext || !ChildContext || !PeriodicContext || !LethalContext) {
        AddError(TEXT("the project GAS context factory is required"));
        return false;
    }
    HitContext->DamageOrigin = GAS_HIT_DIRECTWEAPON;
    ParentContext->bDamagePreDispatched = true;
    PeriodicContext->DamageOrigin = GAS_HIT_PERIODIC;
    const auto Apply = [&](const FGameplayEffectContextHandle &Context, float Amount) {
        UGameplayEffect *Effect = AttributeEffect(UMythicAttributeSet_Life::GetHealthChangeAttribute(), -Amount);
        Source->ApplyGameplayEffectToTarget(Effect, Target, 1.f, Context);
    };

    int32 Pre = 0, Delivered = 0, Received = 0, PreDeath = 0, Death = 0, Kills = 0;
    TOptional<FMythicTerminalKill> Receipt;
    FGameplayEventData CopiedKillEvent;
    Source->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_PRE).AddLambda([&](const FGameplayEventData *Event) {
        ++Pre;
        if (const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle)) {
            TestTrue(TEXT("raw health writes never advertise a weapon pre-hit"), Context->DamageOrigin != GAS_HIT_DIRECTWEAPON);
        }
    });
    Source->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_DELIVERED).AddLambda([&](const FGameplayEventData *) { ++Delivered; });
    Target->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED).AddLambda([&](const FGameplayEventData *Event) {
        ++Received;
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle);
        TestTrue(TEXT("received is backed by accepted health loss"), Context && Context->ResolvedDamage.bAccepted
            && FMath::IsNearlyEqual(Context->ResolvedDamage.HealthLost, Event->EventMagnitude));
    });
    Target->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DEATH_PRE).AddLambda([&](const FGameplayEventData *) { ++PreDeath; });
    Target->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DEATH).AddLambda([&](const FGameplayEventData *) {
        ++Death;
        Presentation->AuthorityDeactivateEmbodiment();
    });
    Source->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_KILL).AddLambda([&](const FGameplayEventData *Event) {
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
    Apply(Periodic, 3.f);
    Apply(Lethal, 200.f);

    TestEqual(TEXT("external direct Pre fires once unless already dispatched or periodic"), Pre, 3);
    TestEqual(TEXT("four external nonperiodic hits deliver"), Delivered, 4);
    TestEqual(TEXT("all five accepted losses are received"), Received, 5);
    TestEqual(TEXT("one PreDeath"), PreDeath, 1);
    TestEqual(TEXT("one Death"), Death, 1);
    TestEqual(TEXT("one Kill"), Kills, 1);
    TestTrue(TEXT("lethal direct Health write owns the kill"), LethalContext->ResolvedDamage.bKilled);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityActionRecipientConditionsTest,"Mythic.Combat.Abilities.ActionRecipientConditions",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityActionRecipientConditionsTest::RunTest(const FString&) {
    FAbilityCombatFixture F; auto* Source=F.Combatant(); auto* Target=F.Combatant();
    const auto Ranged=FGameplayTag::RequestGameplayTag(TEXT("Ability.Action.Reach.Ranged"));
    const auto Outgoing=UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute();
    FGameplayTagContainer LiveTags(Ranged);
    LiveTags.AddTag(GAS_ABILITY_TYPE_SKILL);
    const FGameplayTagContainer Wounded(GAS_STATE_HEALTH_CRITICAL);
    FMythicGameplayEffectContext Live;
    const auto CheckLive = [&](const TCHAR *Label, float Expected) {
        float Current;
        TestTrue(Label, Live.ReadSource(*Source, Outgoing, LiveTags, Wounded, Current) && Current == Expected);
    };
    CheckLive(TEXT("The first contact sees the unmodified base"), 1.f);
    auto* Talent=AttributeEffect(Outgoing,.75f,EGameplayEffectDurationType::Infinite);
    Talent->Modifiers[0].SourceTags.RequireTags.AddTag(Ranged);
    Talent->Modifiers[0].SourceTags.TagQuery = FGameplayTagQuery::MakeQuery_MatchTag(GAS_ABILITY_TYPE_SKILL);
    Talent->Modifiers[0].TargetTags.RequireTags.AddTag(GAS_STATE_HEALTH_CRITICAL);
    Talent->Modifiers[0].TargetTags.IgnoreTags.AddTag(GAS_STATE_MOVING);
    const auto TalentHandle=Source->ApplyGameplayEffectToSelf(Talent,1,Source->MakeEffectContext());
    auto* ProcTalent=AttributeEffect(UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute(),.75f,EGameplayEffectDurationType::Infinite);
    ProcTalent->Modifiers[0].TargetTags.RequireTags.AddTag(GAS_STATE_HEALTH_CRITICAL);
    auto& Burn=ProcTalent->Modifiers.AddDefaulted_GetRef(); Burn=ProcTalent->Modifiers[0];
    Burn.Attribute=UMythicAttributeSet_Offense::GetApplyBurnOnHitChanceAttribute();
    const auto ProcHandle=Source->ApplyGameplayEffectToSelf(ProcTalent,1,Source->MakeEffectContext());
    auto Sealed=MakeShared<FMythicAbilityActionSource>(); Source->GetOwnedGameplayTags(Sealed->StateTags);
    GetDefault<UMythicDamageApplication>()->CaptureActionAttributes(Source,*Sealed);
    GetDefault<UMythicDamageCalculation>()->CaptureActionAttributes(Source,*Sealed);
    auto Snapshot=MakeShared<FMythicAbilityActionSnapshot>(); Snapshot->Source=Sealed; Snapshot->RolledDamage=100;
    Snapshot->Facets.AddTag(Ranged);
    Sealed->FinishCapture();
    CheckLive(TEXT("A conditional bonus changes the next contact even when the owner's displayed stat stays the same"), 1.75f);
    TestTrue(TEXT("A new contact can reuse the rules saved by the action"),
        UMythicAttributeSet::CaptureCombatStat(*Source, Outgoing).Get() == Sealed->FindCapture(Outgoing));
    TestTrue(TEXT("Only recipient rules need another calculation"),
        Sealed->FindCapture(Outgoing) && Sealed->FindCapture(Burn.Attribute)
        && !Sealed->FindCapture(UMythicAttributeSet_Offense::GetPowerAttribute()));
    const auto Procs = UMythicStatusRegistry::OnHitFor(Source);
    const auto *BurnProc = Procs.FindByPredicate([&](const auto &Row) {
        return Row.Chance.AttributeToCapture == Burn.Attribute;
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
    if (!TestTrue(TEXT("the reserved group can qualify both conditional modifiers"), Qualifies())) return false;
    // Changing the caster after commitment cannot change the saved cast, including its conditional modifiers.
    Source->RemoveActiveGameplayEffect(TalentHandle); Source->RemoveActiveGameplayEffect(ProcHandle);
    CheckLive(TEXT("The live contact loses the bonus when the grant ends"), 1.f);
    Source->SetNumericAttributeBase(Outgoing,50);
    CheckLive(TEXT("A subsequent contact reads the changed base"), 50.f);
    const TWeakObjectPtr<UGameplayEffect> OriginalTalent=Talent,OriginalProc=ProcTalent;
    Talent=nullptr; ProcTalent=nullptr;
    TStrongObjectPtr<UGameInstance> KeepFixture(F.Game);
    CollectGarbage(RF_NoFlags);
    TestFalse(TEXT("the saved cast does not keep the caster's effects alive after removal"),
        OriginalTalent.IsValid() || OriginalProc.IsValid());
    auto* Hit=NewObject<UGameplayEffect>(); Hit->DurationPolicy=EGameplayEffectDurationType::Instant;
    Hit->Executions.AddDefaulted_GetRef().CalculationClass=UMythicDamageApplication::StaticClass();
    Target->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(),10000);
    UMythicAttributeSet_Life::SeedHealth(*Target, 10000);
    const auto Strike=[&]() {
        auto Context=Source->MakeEffectContext(); auto* C=FMythicGameplayEffectContext::ExtractEffectContext(Context);
        C->ActionSnapshot=Snapshot; C->ActionFacets=Snapshot->Facets; C->DamageOrigin=GAS_HIT_SKILL;
        C->SetCriticalHit(false); C->SetIntent(BurnProc->Type, false); // Isolate the target-qualified outgoing modifier below.
        Source->ApplyGameplayEffectToTarget(Hit,Target,1,Context);
        return C->ResolvedDamage.HealthLost;
    };
    TestEqual(TEXT("healthy recipient excludes the saved conditional talent"),Strike(),100.0f);
    Target->AddLooseGameplayTag(GAS_STATE_HEALTH_CRITICAL);
    TestEqual(TEXT("current recipient tags qualify the talent removed from the caster after capture"),Strike(),175.0f);
    Target->AddLooseGameplayTag(GAS_STATE_MOVING);
    TestEqual(TEXT("an excluded tag still vetoes a matching recipient"), Strike(), 100.f);
    Target->RemoveLooseGameplayTag(GAS_STATE_MOVING);
    float Value;
    const auto &Tags = Target->GetOwnedGameplayTags();
    TestTrue(TEXT("the cast needs both the ranged tag and the source query"),
        Sealed->EvaluateStat(Outgoing, Snapshot->Facets, &Tags, Value) && Value == 1.f
        && Sealed->EvaluateStat(Outgoing, FGameplayTagContainer(GAS_ABILITY_TYPE_SKILL), &Tags, Value) && Value == 1.f);
    Target->RemoveLooseGameplayTag(GAS_STATE_HEALTH_CRITICAL);
    TestEqual(TEXT("another healthy impact does not inherit previous recipient qualification"),Strike(),100.0f);
    FMythicGameplayEffectContext Intents; Intents.ActionSnapshot=Snapshot; Intents.SourceRolls=Key;
    FGameplayTagContainer Healthy,Critical(GAS_STATE_HEALTH_CRITICAL);
    UMythicDamageCalculation::ResolveActionIntents(Intents, &Healthy, Procs);
    TestFalse(TEXT("healthy recipient does not qualify the saved critical chance"),Intents.IsCriticalHit());
    TestFalse(TEXT("healthy recipient does not qualify the saved burn chance"),Intents.HasIntent(BurnProc->Type));
    UMythicDamageCalculation::ResolveActionIntents(Intents, &Critical, Procs);
    TestTrue(TEXT("the fixed group roll qualifies against a critical recipient"),Intents.IsCriticalHit() && Intents.HasIntent(BurnProc->Type));
    UMythicDamageCalculation::ResolveActionIntents(Intents, &Healthy, Procs);
    TestFalse(TEXT("calculated proc decisions do not become overrides for the next recipient"),Intents.IsCriticalHit() || Intents.HasIntent(BurnProc->Type));
    Intents.SetCriticalHit(true); Intents.SetIntent(BurnProc->Type, false);
    UMythicDamageCalculation::ResolveActionIntents(Intents, &Critical, Procs);
    TestTrue(TEXT("a rune's explicit critical override is preserved"),Intents.IsCriticalHit());
    TestFalse(TEXT("an explicit proc veto is preserved"),Intents.HasIntent(BurnProc->Type));
    UMythicDamageCalculation::ResolveActionIntents(Intents, &Healthy, Procs);
    TestTrue(TEXT("guaranteed critical hit is independent of target-conditioned random chance"),Intents.IsCriticalHit());
    return true;
}
#endif
