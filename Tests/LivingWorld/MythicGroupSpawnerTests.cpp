#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Mass/Processors/GroupSpawnerProcessor.h"
#include "Misc/AutomationTest.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Groups/GroupTypes.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

namespace {
MythicNpcSpawner::FRoleCatalog LoadShippedGroups(FAutomationTestBase& Test) {
    const auto* Factions = UMythicWorldSimulationSettings::Get().FactionSettings.LoadSynchronous();
    auto Catalog = MythicNpcSpawner::LoadRoles(Factions, MythicNpcSpawner::GetKinds().RoleKind, MythicNpcSpawner::EAudit::LoadAssets);
    Test.AddInfo(Catalog.Report());
    for (const auto& Error : Catalog.Errors) Test.AddError(Error);
    return Catalog;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGroupCatalogTest, "Mythic.LivingWorld.Groups.Catalog.WellFormed",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGroupCatalogTest::RunTest(const FString&) {
    const auto Catalog = LoadShippedGroups(*this);
    if (!Catalog.Errors.IsEmpty() || Catalog.Groups.IsEmpty()) return false;
    TestEqual(TEXT("Every authored group reaches the draw"), Catalog.Groups.Num(), Catalog.GroupDefinitions);
    const auto* Enemy = Catalog.Rows.FindByPredicate([](const auto& Role) {
        return Role.Anchor == EMythicSpawnPointPurpose::Enemy;
    });
    if (!TestNotNull(TEXT("A hostile role is available to check"), Enemy)) return false;

    for (const auto& Group : Catalog.Groups) {
        if (!TestTrue(TEXT("A group starts with its leader"), !Group.Members.IsEmpty() && Group.Members[0].bIsLeader)) return false;
        for (const auto& Member : Group.Members) {
            TestNotNull(TEXT("Every member has a role in the same catalog"), Catalog.Find(Member.RoleTag));
        }
    }
    const auto& Source = Catalog.Groups[0];
    auto Rejected = [&](const FMythicGroupTemplate& Group) {
        TArray<FString> Errors;
        Group.Validate(Catalog, Errors);
        return !Errors.IsEmpty();
    };
    auto Broken = Source;
    Broken.Members[0].RoleTag = {};
    TestTrue(TEXT("An unresolved role fails validation"), Rejected(Broken));
    Broken.Members[0].RoleTag = Enemy->Archetype.RoleTag;
    TestTrue(TEXT("A hostile role cannot join a settlement group"), Rejected(Broken));
    Broken = Source;
    Broken.Members[0].bIsLeader = false;
    TestTrue(TEXT("A leader is required"), Rejected(Broken));
    Broken = Source;
    const int32 Budget = UMythicPopulationSettings::Get().GroupSpawner.MaxGroupMemberSpawnsPerTick;
    Broken.Members[0].MaxCount = FMath::Max(Broken.Members[0].MaxCount, Budget + 1);
    TestFalse(TEXT("Authored groups may exceed one pass of work"), Rejected(Broken));
    Broken = Source;
    Broken.Members[0].MaxCount = Broken.Members[0].MinCount - 1;
    TestTrue(TEXT("Inverted counts fail validation"), Rejected(Broken));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGroupTemplateEligibilityTest, "Mythic.LivingWorld.Groups.TemplateEligible.Gates",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGroupTemplateEligibilityTest::RunTest(const FString&) {
    const auto Catalog = LoadShippedGroups(*this);
    if (!Catalog.Errors.IsEmpty()) return false;
    const auto* Retinue = Catalog.Groups.FindByPredicate([](const auto& Group) {
        return Group.GroupTag == MythicTestIdentity::RetinueGroup();
    });
    if (!TestNotNull(TEXT("The retinue is authored"), Retinue)) return false;
    FMythicFactionData Faction;
    Faction.MilitaryStrength = Retinue->MinFactionMilitaryStrength;
    Faction.Population = Retinue->MinFactionPopulation;
    Faction.Reserves.Wealth = Retinue->MinReserveWealth;
    auto Eligible = [&](const FMythicGroupTemplate& Group, EMythicSettlementEconomy Economy = EMythicSettlementEconomy::Generic) {
        return UMythicGroupSpawnerProcessor::TemplateEligible(Group, Faction, Economy);
    };
    TestTrue(TEXT("A faction meeting all thresholds can field the retinue"), Eligible(*Retinue));
    Faction.MilitaryStrength = 0.f;
    TestFalse(TEXT("A faction without military strength fails the retinue gate"), Eligible(*Retinue));
    Faction.MilitaryStrength = Retinue->MinFactionMilitaryStrength;
    Faction.Population = 0;
    TestFalse(TEXT("A faction without residents fails the retinue gate"), Eligible(*Retinue));
    Faction.Population = Retinue->MinFactionPopulation;
    Faction.Reserves.Wealth = 0.f;
    TestFalse(TEXT("A faction without reserves fails the retinue gate"), Eligible(*Retinue));
    Faction.Reserves.Wealth = Retinue->MinReserveWealth;

    auto TradeOnly = *Retinue;
    TradeOnly.AllowedEconomies = {EMythicSettlementEconomy::Trade};
    TestFalse(TEXT("A farming settlement cannot field a trade group"), Eligible(TradeOnly, EMythicSettlementEconomy::Farming));
    TestTrue(TEXT("A trading settlement can field a trade group"), Eligible(TradeOnly, EMythicSettlementEconomy::Trade));

    auto Disabled = *Retinue;
    Disabled.RelativeWeight = 0.f;
    TestFalse(TEXT("A zero-weight group is ineligible"), Eligible(Disabled));
    auto Empty = *Retinue;
    Empty.Members.Reset();
    TestFalse(TEXT("A group without members is ineligible"), Eligible(Empty));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGroupPickTemplateTest, "Mythic.LivingWorld.Groups.PickTemplate.EligibleDeterministic",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGroupPickTemplateTest::RunTest(const FString&) {
    const auto Catalog = LoadShippedGroups(*this);
    if (!Catalog.Errors.IsEmpty() || Catalog.Groups.IsEmpty()) return false;
    const auto* Factions = UMythicWorldSimulationSettings::Get().FactionSettings.Get();
    const auto Runtime = MythicNpcSpawner::LoadRoles(Factions, MythicNpcSpawner::GetKinds().RoleKind, MythicNpcSpawner::EAudit::References);
    if (!TestTrue(TEXT("The runtime and audit load the same number of groups"),
        Runtime.Errors.IsEmpty() && Runtime.Groups.Num() == Catalog.Groups.Num())) return false;

    FMythicFactionData Strong;
    for (const auto& Group : Catalog.Groups) {
        Strong.MilitaryStrength = FMath::Max(Strong.MilitaryStrength, Group.MinFactionMilitaryStrength);
        Strong.Population = FMath::Max(Strong.Population, Group.MinFactionPopulation);
        Strong.Reserves.Wealth = FMath::Max(Strong.Reserves.Wealth, Group.MinReserveWealth);
    }
    TSet<FGameplayTag> Selected;
    for (uint32 i = 0; i < 256; ++i) {
        const uint32 Seed = (i + 1) * 2654435761u;
        int32 A = INDEX_NONE;
        int32 B = INDEX_NONE;
        const auto Economy = EMythicSettlementEconomy::Generic;
        if (!TestTrue(TEXT("An eligible faction gets a group in both catalogs"),
            UMythicGroupSpawnerProcessor::PickTemplateIndex(Catalog.Groups, Economy, Strong, Seed, A)
            && UMythicGroupSpawnerProcessor::PickTemplateIndex(Runtime.Groups, Economy, Strong, Seed, B)
            && Catalog.Groups.IsValidIndex(A) && Runtime.Groups.IsValidIndex(B))) return false;
        TestTrue(TEXT("A seed picks the same group and member seed index"), A == B && Catalog.Groups[A].GroupTag == Runtime.Groups[B].GroupTag);
        Selected.Add(Catalog.Groups[A].GroupTag);
    }
    TestTrue(TEXT("The weighted draw reaches the retinue"), Selected.Contains(MythicTestIdentity::RetinueGroup()));
    TestTrue(TEXT("The weighted draw reaches the barter party"), Selected.Contains(MythicTestIdentity::BarterGroup()));
    TestTrue(TEXT("The weighted draw reaches friends"), Selected.Contains(MythicTestIdentity::SocialGroup()));

    FMythicFactionData Destitute;
    Destitute.MilitaryStrength = 0.f;
    Destitute.Population = 0;
    Destitute.Reserves.Wealth = 0.f;
    for (uint32 Seed = 0; Seed < 64; ++Seed) {
        int32 Index = INDEX_NONE;
        TestTrue(TEXT("A destitute faction can only field friends"),
            UMythicGroupSpawnerProcessor::PickTemplateIndex(Catalog.Groups, EMythicSettlementEconomy::Generic, Destitute, Seed, Index)
            && Catalog.Groups.IsValidIndex(Index) && Catalog.Groups[Index].GroupTag == MythicTestIdentity::SocialGroup());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGroupRollMemberCountTest, "Mythic.LivingWorld.Groups.RollMemberCount.RangeDeterministic",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGroupRollMemberCountTest::RunTest(const FString&) {
    const auto Catalog = LoadShippedGroups(*this);
    if (!Catalog.Errors.IsEmpty() || Catalog.Groups.IsEmpty()) return false;
    bool bHasVariableCount = false;
    for (const auto& Group : Catalog.Groups) {
        for (const auto& Spec : Group.Members) {
            bHasVariableCount |= Spec.MinCount != Spec.MaxCount;
            bool bSawMin = false;
            bool bSawMax = false;
            for (uint32 Seed = 0; Seed < 512; ++Seed) {
                const int32 Count = UMythicGroupSpawnerProcessor::RollMemberCount(Spec, Seed);
                TestTrue(TEXT("Each member count stays within its authored range"), Count >= Spec.MinCount && Count <= Spec.MaxCount);
                TestEqual(TEXT("Member counts are deterministic"), Count, UMythicGroupSpawnerProcessor::RollMemberCount(Spec, Seed));
                bSawMin |= Count == Spec.MinCount;
                bSawMax |= Count == Spec.MaxCount;
            }
            TestTrue(TEXT("The draw reaches both authored limits"), bSawMin && bSawMax);
        }
    }
    TestTrue(TEXT("The shipped groups include a variable count"), bHasVariableCount);
    return true;
}

#endif
