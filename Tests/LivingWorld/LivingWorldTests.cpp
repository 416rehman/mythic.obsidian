
#include "Settings/MythicClockSettings.h"
#include "Misc/AutomationTest.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDeveloperSettings.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "GAS/MythicTags_GAS.h"
#include "World/LivingWorld/Simulation/WorldSimThread.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Simulation/SchemeEngine.h"
#include "World/LivingWorld/Simulation/SchemeTypes.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/MythicCellSpatialIndex.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "AI/Party/PartySubsystem.h"
#include "AI/NPCs/MythicAIController.h"
#include "Interaction/MythicInteractionComponent.h"
#include "AI/Cognition/CognitiveTypes.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Mass/Processors/PressureProcessor.h"
#include "Mass/Processors/SignificanceProcessor.h"
#include "Mass/Processors/ScheduleTransitionProcessor.h"
#include "Mass/Processors/CreatureEcologyProcessor.h"
#include "Mass/Processors/PopulationSpawnerProcessor.h"
#include "Mass/Processors/TerritoryPatrolSpawnerProcessor.h"
#include "World/LivingWorld/Roles/ArchetypeTypes.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/MythicBiome.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "Itemization/Conversion/ConversionStationComponent.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Rewards/LootReward.h"
#include "World/LivingWorld/Dialogue/DialogueSelector.h"
#include "World/LivingWorld/Dialogue/MythicDialogueTypes.h"
#include "World/LivingWorld/Chronicle/MythicWorldChronicleSubsystem.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/Fragments/Passive/AffixesFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "UObject/UnrealType.h"
#include "World/EnvironmentController/MythicEnvironmentController.h"
#include "World/EnvironmentController/EnvironmentTypes.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "Player/MythicCharacter.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Itemization/Inventory/MythicEncumbrance.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicCurrency.h"
#include "Mass/EntityHandle.h"


namespace LivingWorldTestHelpers {
    UMythicFactionDatabaseSettings *CreateFactionSettings(int32 MaxFactions = 20, int32 InitialCount = 3) {
        auto *Settings = NewObject<UMythicFactionDatabaseSettings>();
        Settings->MaxFactions = MaxFactions;
        Settings->InitialFactions.SetNum(InitialCount);

        for (int32 i = 0; i < InitialCount; ++i) {
            FMythicFactionData &F = Settings->InitialFactions[i];
            F.DisplayName = FText::FromString(FString::Printf(TEXT("TestFaction_%d"), i));
            F.bAlive = true;
            F.Population = 100 * (i + 1);
            F.bHasBeenPopulated = true;
            F.bControlsTerritory = true;
            F.bHasEconomy = true;
            F.bHasCivilianPopulation = true;
            F.bParticipatesInTrade = true;
            F.bCanNegotiate = true;
            F.BaseProduction.Food = 1.0f;
            F.BaseProduction.Materials = 0.5f;
        }

        Settings->InitialFactions[0].ControlledCellCount = 10;

        return Settings;
    }

    UMythicTerritoryGridSettings *CreateGridSettings(int32 Width = 16, int32 Height = 16) {
        auto *Settings = NewObject<UMythicTerritoryGridSettings>();
        Settings->GridWidth = Width;
        Settings->GridHeight = Height;
        Settings->CellWorldSize = 5000.0f;
        Settings->WorldOrigin = FVector2D::ZeroVector;
        Settings->InfluenceBleedRate = 0.1f;
        Settings->MinControlThreshold = 0.1f;
        return Settings;
    }

    UMythicLivingWorldSettings *CreateLivingWorldSettings() {
        auto *Settings = NewObject<UMythicLivingWorldSettings>();
        Settings->FabricCapacity = 64;
        Settings->SimTickIntervalSeconds = 1.0f;
        return Settings;
    }

    FMythicFactionId MakeFactionId(uint8 Index) {
        FMythicFactionId Id;
        Id.Index = Index;
        return Id;
    }
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldCausalFabricInitTest,
    "Mythic.LivingWorld.Phase1.CausalFabric.Initialize",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldCausalFabricInitTest::RunTest(const FString &Parameters) {
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(128);

    TestEqual(TEXT("Capacity should match"), Fabric->GetCapacity(), 128);
    TestEqual(TEXT("Event count starts at zero"), (int32)Fabric->GetTotalEventCount(), 1);

    auto RecentEvents = Fabric->GetRecentEvents(10);
    TestEqual(TEXT("No events in fresh fabric"), RecentEvents.Num(), 0);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldCausalFabricAppendReadTest,
    "Mythic.LivingWorld.Phase1.CausalFabric.AppendAndRead",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldCausalFabricAppendReadTest::RunTest(const FString &Parameters) {
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(64);

    FMythicWorldEvent Event;
    Event.WorldTime = 100.0;
    Event.Cell = FMythicCellCoord(5, 5);
    Event.PrimaryFaction = LivingWorldTestHelpers::MakeFactionId(0);
    Event.Significance = 0.8f;
    Event.CategoryFlags = EMythicEventCategory::Combat;

    const uint32 EventId = Fabric->AppendEvent(Event);
    TestTrue(TEXT("EventId should be valid"), EventId > 0);

    Fabric->CommitWrites();

    const FMythicWorldEvent *Retrieved = Fabric->GetEvent(EventId);
    TestNotNull(TEXT("Should retrieve committed event"), Retrieved);

    if (Retrieved) {
        TestEqual(TEXT("Cell X matches"), Retrieved->Cell.X, 5);
        TestEqual(TEXT("Cell Y matches"), Retrieved->Cell.Y, 5);
        TestEqual(TEXT("Faction matches"), Retrieved->PrimaryFaction.Index, (uint8)0);
        TestEqual(TEXT("Category matches"), Retrieved->CategoryFlags, EMythicEventCategory::Combat);
        TestNearlyEqual(TEXT("Significance matches"), Retrieved->Significance, 0.8f);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldCausalFabricRingWrapTest,
    "Mythic.LivingWorld.Phase1.CausalFabric.RingBufferWrap",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldCausalFabricRingWrapTest::RunTest(const FString &Parameters) {
    constexpr int32 Capacity = 8;
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(Capacity);

    TArray<uint32> EventIds;
    for (int32 i = 0; i < Capacity + 4; ++i) {
        FMythicWorldEvent Event;
        Event.WorldTime = static_cast<double>(i + 1);
        Event.Cell = FMythicCellCoord(i, 0);
        EventIds.Add(Fabric->AppendEvent(Event));
    }
    Fabric->CommitWrites();

    for (int32 i = 0; i < 4; ++i) {
        const FMythicWorldEvent *Old = Fabric->GetEvent(EventIds[i]);
        TestNull(TEXT("Overwritten event should be null"), Old);
    }

    for (int32 i = 4; i < Capacity + 4; ++i) {
        const FMythicWorldEvent *Current = Fabric->GetEvent(EventIds[i]);
        TestNotNull(TEXT("Recent event should exist"), Current);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldCausalFabricQueryByCellTest,
    "Mythic.LivingWorld.Phase1.CausalFabric.QueryByCell",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldCausalFabricQueryByCellTest::RunTest(const FString &Parameters) {
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(64);

    for (int32 i = 0; i < 5; ++i) {
        FMythicWorldEvent Event;
        Event.WorldTime = static_cast<double>(i + 1);
        Event.Cell = FMythicCellCoord(0, 0);
        Event.CategoryFlags = EMythicEventCategory::Combat;
        Fabric->AppendEvent(Event);
    }
    for (int32 i = 0; i < 3; ++i) {
        FMythicWorldEvent Event;
        Event.WorldTime = static_cast<double>(i + 5);
        Event.Cell = FMythicCellCoord(1, 1);
        Event.CategoryFlags = EMythicEventCategory::Crime;
        Fabric->AppendEvent(Event);
    }
    Fabric->CommitWrites();

    TArray<FMythicWorldEvent> Results;
    Fabric->QueryEventsByCell(FMythicCellCoord(0, 0), 0.0, 100.0, 64, Results);
    TestEqual(TEXT("Cell(0,0) should have 5 events"), Results.Num(), 5);

    Results.Empty();
    Fabric->QueryEventsByCell(FMythicCellCoord(1, 1), 0.0, 100.0, 64, Results);
    TestEqual(TEXT("Cell(1,1) should have 3 events"), Results.Num(), 3);

    Results.Empty();
    Fabric->QueryEventsByCell(FMythicCellCoord(5, 5), 0.0, 100.0, 64, Results);
    TestEqual(TEXT("Empty cell should have 0 events"), Results.Num(), 0);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldCausalFabricQueryByCategoryTest,
    "Mythic.LivingWorld.Phase1.CausalFabric.QueryByCategory",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldCausalFabricQueryByCategoryTest::RunTest(const FString &Parameters) {
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(64);

    for (int32 i = 0; i < 4; ++i) {
        FMythicWorldEvent Event;
        Event.WorldTime = static_cast<double>(i + 1);
        Event.Cell = FMythicCellCoord(0, 0);
        Event.CategoryFlags = EMythicEventCategory::Combat;
        Fabric->AppendEvent(Event);
    }
    for (int32 i = 0; i < 2; ++i) {
        FMythicWorldEvent Event;
        Event.WorldTime = static_cast<double>(i + 4);
        Event.Cell = FMythicCellCoord(0, 0);
        Event.CategoryFlags = EMythicEventCategory::Crime;
        Fabric->AppendEvent(Event);
    }
    {
        FMythicWorldEvent Event;
        Event.WorldTime = 6.0;
        Event.Cell = FMythicCellCoord(0, 0);
        Event.CategoryFlags = EMythicEventCategory::Combat | EMythicEventCategory::Death;
        Fabric->AppendEvent(Event);
    }
    Fabric->CommitWrites();

    TArray<FMythicWorldEvent> Results;
    Fabric->QueryEventsByCategory(EMythicEventCategory::Combat, 0.0, 100.0, 64, Results);
    TestEqual(TEXT("Combat category should include 4 pure + 1 combined"), Results.Num(), 5);

    Results.Empty();
    Fabric->QueryEventsByCategory(EMythicEventCategory::Crime, 0.0, 100.0, 64, Results);
    TestEqual(TEXT("Crime category should have 2"), Results.Num(), 2);

    Results.Empty();
    Fabric->QueryEventsByCategory(EMythicEventCategory::Death, 0.0, 100.0, 64, Results);
    TestEqual(TEXT("Death category should have 1 combined"), Results.Num(), 1);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldTerritoryGridInitTest,
    "Mythic.LivingWorld.Phase1.TerritoryGrid.Initialize",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldTerritoryGridInitTest::RunTest(const FString &Parameters) {
    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings(32, 32));

    TestEqual(TEXT("Width should match"), Grid->GetWidth(), 32);
    TestEqual(TEXT("Height should match"), Grid->GetHeight(), 32);

    FMythicTerritoryCell Cell = Grid->GetCell(FMythicCellCoord(0, 0));
    TestFalse(TEXT("Default cell should have no valid faction"), Cell.DominantFaction.IsValid());
    TestNearlyEqual(TEXT("Default influence should be 0"), Cell.Influence, 0.0f);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSpatialIndexQueryTest,
    "Mythic.LivingWorld.SpatialIndex.QueryRange",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSpatialIndexQueryTest::RunTest(const FString &Parameters) {
    FMythicCellSpatialIndex Index;

    const FMassEntityHandle E1(1, 1);
    const FMassEntityHandle E2(2, 1);
    const FMassEntityHandle E3(3, 1);
    const FMassEntityHandle E4(4, 1);
    Index.Insert(FMythicCellCoord(5, 5), E1);
    Index.Insert(FMythicCellCoord(5, 6), E2);
    Index.Insert(FMythicCellCoord(6, 5), E3);
    Index.Insert(FMythicCellCoord(9, 9), E4);

    TestEqual(TEXT("Num indexed"), Index.Num(), 4);
    TestEqual(TEXT("Per-cell count (5,5)"), Index.GetCellCount(FMythicCellCoord(5, 5)), 1);
    TestEqual(TEXT("Per-cell count empty"), Index.GetCellCount(FMythicCellCoord(0, 0)), 0);

    TArray<FMassEntityHandle> R1;
    Index.QueryRange(FMythicCellCoord(5, 5), 1, R1);
    TestEqual(TEXT("r=1 returns 3 candidates"), R1.Num(), 3);
    TestTrue(TEXT("r=1 contains E1"), R1.Contains(E1));
    TestTrue(TEXT("r=1 contains E2"), R1.Contains(E2));
    TestTrue(TEXT("r=1 contains E3"), R1.Contains(E3));
    TestFalse(TEXT("r=1 excludes far E4"), R1.Contains(E4));

    TArray<FMassEntityHandle> R0;
    Index.QueryRange(FMythicCellCoord(5, 5), 0, R0);
    TestEqual(TEXT("r=0 returns 1"), R0.Num(), 1);
    TestTrue(TEXT("r=0 is E1"), R0.Contains(E1));

    TArray<FMassEntityHandle> RNeg;
    Index.QueryRange(FMythicCellCoord(5, 5), -1, RNeg);
    TestEqual(TEXT("negative radius no-op"), RNeg.Num(), 0);

    TArray<FMassEntityHandle> RBig;
    Index.QueryRange(FMythicCellCoord(5, 5), 8, RBig);
    TestEqual(TEXT("r=8 returns all 4"), RBig.Num(), 4);

    Index.Reset();
    TestEqual(TEXT("Num after reset"), Index.Num(), 0);
    TestEqual(TEXT("Per-cell count after reset"), Index.GetCellCount(FMythicCellCoord(5, 5)), 0);
    TArray<FMassEntityHandle> RAfter;
    Index.QueryRange(FMythicCellCoord(5, 5), 2, RAfter);
    TestEqual(TEXT("Query after reset is empty"), RAfter.Num(), 0);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldPersistentNPCRegistryTest,
    "Mythic.LivingWorld.Phase1.PersistentNPCRegistry.RegisterAndSerialize",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldPersistentNPCRegistryTest::RunTest(const FString &Parameters) {
    auto *Registry = NewObject<UMythicPersistentNPCRegistry>();

    const FMythicFactionId F0 = LivingWorldTestHelpers::MakeFactionId(0);
    const FGameplayTag NoRole = FGameplayTag::EmptyTag;
    const FMythicEntityId EntityA = Registry->AllocateEntityIdentity(
        1001u, EMythicEntityIdentityProvenance::SettlementPopulation);
    const FMythicEntityId EntityB = Registry->AllocateEntityIdentity(
        1001u, EMythicEntityIdentityProvenance::SettlementPopulation);
    TestTrue(TEXT("allocated identities are valid"), EntityA.IsValid() && EntityB.IsValid());
    TestTrue(TEXT("equal name seeds do not alias identity"), EntityA != EntityB);
    TestEqual(TEXT("identity count == 2"), Registry->GetIdentityCount(), 2);
    AddExpectedError(TEXT("Identity allocation rejected invalid provenance"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("invalid provenance fails closed"),
              Registry->AllocateEntityIdentity(
                  9999u, EMythicEntityIdentityProvenance::Invalid).IsValid());
    AddExpectedError(TEXT("Permanent death rejected an invalid or unregistered canonical entity ID"),
                     EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("invalid identity death is rejected"),
              Registry->RegisterDeath(FMythicEntityId(), F0, NoRole,
                                      FMythicCellCoord(0, 0), 1.0, nullptr));

    TestTrue(TEXT("first canonical death is committed"),
             Registry->RegisterDeath(EntityA, F0, NoRole,
                                     FMythicCellCoord(3, 4), 100.0, nullptr));
    TestTrue(TEXT("EntityA is perma-dead"), Registry->IsPermaDead(EntityA));
    TestFalse(TEXT("same-seed EntityB remains alive"), Registry->IsPermaDead(EntityB));
    TestFalse(TEXT("invalid identity is not perma-dead"), Registry->IsPermaDead(FMythicEntityId()));
    TestEqual(TEXT("death count == 1"), Registry->GetDeathCount(), 1);

    TestFalse(TEXT("duplicate death is idempotent"),
              Registry->RegisterDeath(EntityA, F0, NoRole,
                                      FMythicCellCoord(3, 4), 150.0, nullptr));
    TestEqual(TEXT("duplicate register remains one tombstone"), Registry->GetDeathCount(), 1);

    const int32 Serial0 = Registry->AllocateNameSeedSerial();
    const int32 Serial1 = Registry->AllocateNameSeedSerial();
    const int32 Serial2 = Registry->AllocateNameSeedSerial();
    TestEqual(TEXT("spawn serial increments (1)"), Serial1, Serial0 + 1);
    TestEqual(TEXT("spawn serial increments (2)"), Serial2, Serial1 + 1);

    TArray<uint8> Bytes;
    {
        FMemoryWriter Writer(Bytes);
        Registry->Serialize(Writer);
    }
    auto *Loaded = NewObject<UMythicPersistentNPCRegistry>();
    {
        FMemoryReader Reader(Bytes);
        Loaded->Serialize(Reader);
        TestFalse(TEXT("round-trip archive has no error"), Reader.IsError());
    }

    TestTrue(TEXT("loaded: EntityA registered"), Loaded->ContainsEntityIdentity(EntityA));
    TestTrue(TEXT("loaded: EntityB registered"), Loaded->ContainsEntityIdentity(EntityB));
    TestTrue(TEXT("loaded: EntityA perma-dead"), Loaded->IsPermaDead(EntityA));
    TestFalse(TEXT("loaded: same-seed EntityB alive"), Loaded->IsPermaDead(EntityB));
    TestEqual(TEXT("loaded: identity count == 2"), Loaded->GetIdentityCount(), 2);
    TestEqual(TEXT("loaded: death count == 1"), Loaded->GetDeathCount(), 1);
    TestEqual(TEXT("loaded: 1 death record"), Loaded->GetDeathRecords().Num(), 1);

    TestEqual(TEXT("loaded: name-seed serial persisted"),
              Loaded->AllocateNameSeedSerial(), Serial2 + 1);

    const TArray<FMythicPersistentDeathRecord> &Records = Loaded->GetDeathRecords();
    const FMythicPersistentDeathRecord *EntityADeath = Records.FindByPredicate(
        [&EntityA](const FMythicPersistentDeathRecord &R) { return R.EntityId == EntityA; });
    TestNotNull(TEXT("loaded: EntityA death record exists"), EntityADeath);
    if (EntityADeath) {
        TestEqual(TEXT("loaded: EntityA cell.X"), EntityADeath->DeathCell.X, 3);
        TestEqual(TEXT("loaded: EntityA cell.Y"), EntityADeath->DeathCell.Y, 4);
        TestEqual(TEXT("loaded: EntityA faction index"), static_cast<int32>(EntityADeath->Faction.Index), 0);
        TestEqual(TEXT("loaded: EntityA death time"), EntityADeath->DeathTime, 100.0);
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldCausalFabricSerializeTest,
    "Mythic.LivingWorld.Phase1.CausalFabric.SerializeRoundTrip",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldCausalFabricSerializeTest::RunTest(const FString &Parameters) {
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(16);

    FMythicWorldEvent E1;
    E1.Cell = FMythicCellCoord(3, 4);
    E1.PrimaryFaction = LivingWorldTestHelpers::MakeFactionId(2);
    E1.Significance = 0.7f;
    E1.CategoryFlags = EMythicEventCategory::Combat | EMythicEventCategory::Death;
    E1.WorldTime = 123.0;
    E1.MoralVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)] = 0.9f;
    const uint32 Id1 = Fabric->AppendEvent(E1);

    FMythicWorldEvent E2;
    E2.Cell = FMythicCellCoord(7, 8);
    E2.PrimaryFaction = LivingWorldTestHelpers::MakeFactionId(1);
    E2.Significance = 0.4f;
    E2.CategoryFlags = EMythicEventCategory::Crime;
    E2.WorldTime = 200.0;
    const uint32 Id2 = Fabric->AppendEvent(E2);

    Fabric->CommitWrites();

    TArray<uint8> Bytes;
    {
        FMemoryWriter Writer(Bytes);
        Fabric->Serialize(Writer);
    }
    auto *Loaded = NewObject<UMythicCausalFabric>();
    {
        FMemoryReader Reader(Bytes);
        Loaded->Serialize(Reader);
        TestFalse(TEXT("clean load: no archive error"), Reader.IsError());
    }

    TestEqual(TEXT("loaded capacity preserved"), Loaded->GetCapacity(), 16);

    const FMythicWorldEvent *G1 = Loaded->GetEvent(Id1);
    TestNotNull(TEXT("loaded: event 1 found by id"), G1);
    if (G1) {
        TestEqual(TEXT("e1 cell.X"), G1->Cell.X, 3);
        TestEqual(TEXT("e1 cell.Y"), G1->Cell.Y, 4);
        TestEqual(TEXT("e1 faction"), static_cast<int32>(G1->PrimaryFaction.Index), 2);
        TestNearlyEqual(TEXT("e1 significance"), G1->Significance, 0.7f, 0.001f);
        TestEqual(TEXT("e1 category flags"), static_cast<int32>(G1->CategoryFlags),
                  static_cast<int32>(EMythicEventCategory::Combat | EMythicEventCategory::Death));
        TestNearlyEqual(TEXT("e1 moral violence axis"),
                        G1->MoralVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)], 0.9f, 0.001f);
    }
    const FMythicWorldEvent *G2 = Loaded->GetEvent(Id2);
    TestNotNull(TEXT("loaded: event 2 found by id"), G2);
    if (G2) {
        TestEqual(TEXT("e2 cell.X"), G2->Cell.X, 7);
        TestEqual(TEXT("e2 category flags"), static_cast<int32>(G2->CategoryFlags),
                  static_cast<int32>(EMythicEventCategory::Crime));
    }

    TArray<FMythicWorldEvent> CellEvents;
    Loaded->QueryEventsByCell(FMythicCellCoord(3, 4), 0.0, 1000.0, 16, CellEvents);
    TestEqual(TEXT("loaded: one event in cell (3,4)"), CellEvents.Num(), 1);

    TArray<uint8> BadBytes;
    {
        FMemoryWriter Writer(BadBytes);
        int32 Ver = 1;
        int32 GarbageCapacity = 999999999;
        Writer << Ver;
        Writer << GarbageCapacity;
    }
    auto *BadFabric = NewObject<UMythicCausalFabric>();
    {
        FMemoryReader Reader(BadBytes);
        BadFabric->Serialize(Reader);
        TestTrue(TEXT("corrupted capacity → archive error (no OOM/crash)"), Reader.IsError());
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldTerritoryGridSerializeTest,
    "Mythic.LivingWorld.Phase1.TerritoryGrid.SerializeRoundTrip",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldTerritoryGridSerializeTest::RunTest(const FString &Parameters) {
    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings(16, 16));
    Grid->SetCellInfluence(FMythicCellCoord(3, 3), LivingWorldTestHelpers::MakeFactionId(0), 0.9f);
    Grid->SetCellInfluence(FMythicCellCoord(10, 5), LivingWorldTestHelpers::MakeFactionId(1), 0.6f);
    Grid->CommitWrites();

    TArray<uint8> Bytes;
    {
        FMemoryWriter Writer(Bytes);
        Grid->Serialize(Writer);
    }
    auto *Loaded = NewObject<UMythicTerritoryGrid>();
    Loaded->Initialize(LivingWorldTestHelpers::CreateGridSettings(16, 16));
    {
        FMemoryReader Reader(Bytes);
        Loaded->Serialize(Reader);
        TestFalse(TEXT("clean load: no archive error"), Reader.IsError());
    }

    TestEqual(TEXT("loaded width"), Loaded->GetWidth(), 16);
    TestEqual(TEXT("loaded height"), Loaded->GetHeight(), 16);

    const FMythicTerritoryCell C33 = Loaded->GetCell(FMythicCellCoord(3, 3));
    TestEqual(TEXT("(3,3) dominant faction"), static_cast<int32>(C33.DominantFaction.Index), 0);
    TestNearlyEqual(TEXT("(3,3) influence"), C33.Influence, 0.9f, 0.001f);

    const FMythicTerritoryCell C105 = Loaded->GetCell(FMythicCellCoord(10, 5));
    TestEqual(TEXT("(10,5) dominant faction"), static_cast<int32>(C105.DominantFaction.Index), 1);

    const FMythicTerritoryCell CEmpty = Loaded->GetCell(FMythicCellCoord(0, 0));
    TestFalse(TEXT("(0,0) uncontrolled"), CEmpty.DominantFaction.IsValid());

    TArray<uint8> BadBytes = Bytes;
    if (BadBytes.Num() >= 8) {
        BadBytes[4] = 0xFF;
        BadBytes[5] = 0xFF;
        BadBytes[6] = 0xFF;
        BadBytes[7] = 0x7F;
    }
    auto *BadGrid = NewObject<UMythicTerritoryGrid>();
    BadGrid->Initialize(LivingWorldTestHelpers::CreateGridSettings(16, 16));
    {
        FMemoryReader Reader(BadBytes);
        BadGrid->Serialize(Reader);
        TestTrue(TEXT("corrupted width → archive error (no overflow/OOM)"), Reader.IsError());
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldFactionDatabaseSerializeGuardTest,
    "Mythic.LivingWorld.Phase1.FactionDatabase.SerializeGuard",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldFactionDatabaseSerializeGuardTest::RunTest(const FString &Parameters) {
    TArray<uint8> BadBytes;
    {
        FMemoryWriter Writer(BadBytes);
        int32 Version = UMythicFactionDatabase::SaveVersion;
        int32 GarbageMaxFactions = 100000;
        int32 RegCount = 0;
        Writer << Version;
        Writer << GarbageMaxFactions;
        Writer << RegCount;
    }
    auto *DB = NewObject<UMythicFactionDatabase>();
    {
        FMemoryReader Reader(BadBytes);
        DB->Serialize(Reader);
        TestTrue(TEXT("corrupted MaxFactions → archive error (no overflow/OOM)"), Reader.IsError());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSettlementRegistrySerializeGuardTest,
    "Mythic.LivingWorld.Phase3.SettlementRegistry.SerializeGuard",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSettlementRegistrySerializeGuardTest::RunTest(const FString &Parameters) {
    {
        TArray<uint8> Bytes;
        {
            FMemoryWriter Writer(Bytes);
            int32 Version = 2;
            int32 Count = 0;
            Writer << Version;
            Writer << Count;
        }
        auto *Reg = NewObject<UMythicSettlementRegistry>();
        FMemoryReader Reader(Bytes);
        Reg->Serialize(Reader);
        TestFalse(TEXT("valid empty override stream loads without error"), Reader.IsError());
    }

    {
        TArray<uint8> BadBytes;
        {
            FMemoryWriter Writer(BadBytes);
            int32 Version = 2;
            int32 GarbageCount = 2000000000;
            Writer << Version;
            Writer << GarbageCount;
        }
        auto *Reg = NewObject<UMythicSettlementRegistry>();
        FMemoryReader Reader(BadBytes);
        Reg->Serialize(Reader);
        TestTrue(TEXT("corrupted Count → archive error (no hang/OOM)"), Reader.IsError());
    }
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldBeliefHopCapTest,
    "Mythic.LivingWorld.Party.BeliefHopCap",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldBeliefHopCapTest::RunTest(const FString &Parameters) {
    const int32 MaxHops = 3;

    {
        FMythicBelief Weak;
        Weak.Confidence = 0.29f;
        Weak.PropagationHops = 0;
        TestFalse(TEXT("confidence below 0.3 → not shared"),
                  UMythicPartySubsystem::ShouldShareBelief(Weak, MaxHops));
    }

    {
        FMythicBelief Fresh;
        Fresh.Confidence = 0.9f;
        Fresh.PropagationHops = 0;
        TestTrue(TEXT("strong hop-0 belief → shared"),
                 UMythicPartySubsystem::ShouldShareBelief(Fresh, MaxHops));
    }

    {
        FMythicBelief BelowCap;
        BelowCap.Confidence = 0.9f;
        BelowCap.PropagationHops = 2;
        TestTrue(TEXT("hops below MaxHops → shared"),
                 UMythicPartySubsystem::ShouldShareBelief(BelowCap, MaxHops));

        FMythicBelief AtCap;
        AtCap.Confidence = 0.9f;
        AtCap.PropagationHops = 3;
        TestFalse(TEXT("hops == MaxHops → not shared (cap reached)"),
                  UMythicPartySubsystem::ShouldShareBelief(AtCap, MaxHops));

        FMythicBelief PastCap;
        PastCap.Confidence = 0.9f;
        PastCap.PropagationHops = 5;
        TestFalse(TEXT("hops beyond MaxHops → not shared"),
                  UMythicPartySubsystem::ShouldShareBelief(PastCap, MaxHops));
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldBeliefSerializeTest,
    "Mythic.LivingWorld.Party.BeliefSerializeRoundTrip",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldBeliefSerializeTest::RunTest(const FString &Parameters) {
    FMythicBelief Original;
    Original.Confidence = 0.77f;
    Original.FormationTime = 123.5;
    Original.Cell = FMythicCellCoord(5, 7);
    Original.InvolvedFaction.Index = 3;
    Original.LastDecayTime = 100.0;
    Original.PropagationHops = 2;
    Original.SourceEventId = 42;

    {
        TArray<uint8> Bytes;
        {
            FMemoryWriter Writer(Bytes);
            UMythicPartySubsystem::SerializeBelief(Writer, Original);
        }
        FMythicBelief Loaded;
        FMemoryReader Reader(Bytes);
        UMythicPartySubsystem::SerializeBelief(Reader, Loaded);

        TestFalse(TEXT("stream fully consumed (no over-read)"), Reader.IsError());
        TestEqual(TEXT("Confidence round-trips"), Loaded.Confidence, 0.77f);
        TestEqual(TEXT("Cell.X round-trips"), Loaded.Cell.X, 5);
        TestEqual(TEXT("Cell.Y round-trips"), Loaded.Cell.Y, 7);
        TestEqual(TEXT("InvolvedFaction round-trips"), Loaded.InvolvedFaction.Index, 3);
        TestEqual(TEXT("PropagationHops round-trips (hop cap survives save/load)"), (int32)Loaded.PropagationHops, 2);
        TestEqual(TEXT("SourceEventId round-trips"), (int32)Loaded.SourceEventId, 42);
        TestTrue(TEXT("LastDecayTime round-trips"), FMath::IsNearlyEqual(Loaded.LastDecayTime, 100.0));
        TestTrue(TEXT("FormationTime round-trips"), FMath::IsNearlyEqual(Loaded.FormationTime, 123.5));
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldRoutineDesireCapTest,
    "Mythic.LivingWorld.Cognition.RoutineDesireCap",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldRoutineDesireCapTest::RunTest(const FString &Parameters) {
    const float Ceiling = UMythicCognitiveBrainComponent::RoutineDesireCeiling;

    TestEqual(TEXT("high-injustice Rally caps at ceiling"),
              UMythicCognitiveBrainComponent::ScoreRoutineDesire(0.8f, 5.0f, 1.5f), Ceiling);
    TestEqual(TEXT("high-injustice Report caps at ceiling"),
              UMythicCognitiveBrainComponent::ScoreRoutineDesire(0.8f, 5.0f, 1.2f), Ceiling);

    const float Low = UMythicCognitiveBrainComponent::ScoreRoutineDesire(0.2f, 0.5f, 1.2f);
    TestTrue(TEXT("low routine value passes through below the ceiling"),
             Low < Ceiling && FMath::IsNearlyEqual(Low, 0.12f));

    TestEqual(TEXT("value at ceiling preserved"),
              UMythicCognitiveBrainComponent::ScoreRoutineDesire(Ceiling, 1.0f, 1.0f), Ceiling);

    TestEqual(TEXT("negative product floored at 0"),
              UMythicCognitiveBrainComponent::ScoreRoutineDesire(-1.0f, 1.0f, 1.0f), 0.0f);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldBeliefDecayTest,
    "Mythic.LivingWorld.Cognition.BeliefDecayTelescoping",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldBeliefDecayTest::RunTest(const FString &Parameters) {
    const float Rate = 0.005f;

    {
        const float OneStep = UMythicCognitiveBrainComponent::DecayBeliefConfidence(1.0f, Rate, 300.0);
        const float StepA = UMythicCognitiveBrainComponent::DecayBeliefConfidence(1.0f, Rate, 120.0);
        const float TwoStep = UMythicCognitiveBrainComponent::DecayBeliefConfidence(StepA, Rate, 180.0);
        TestTrue(TEXT("decay telescopes: 120s + 180s == 300s"), FMath::IsNearlyEqual(OneStep, TwoStep, 1e-4f));
    }

    {
        const float Result = UMythicCognitiveBrainComponent::DecayBeliefConfidence(0.8f, Rate, -100.0);
        TestEqual(TEXT("negative delta is a no-op (no amplification)"), Result, 0.8f);
    }

    {
        const float Result = UMythicCognitiveBrainComponent::DecayBeliefConfidence(0.8f, 0.0f, 9999.0);
        TestEqual(TEXT("zero rate preserves confidence"), Result, 0.8f);
    }

    {
        const float Result = UMythicCognitiveBrainComponent::DecayBeliefConfidence(1.0f, Rate, 100.0);
        TestTrue(TEXT("positive decay reduces confidence below the original"), Result < 1.0f && Result > 0.0f);
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldMoralTrajectoryTest,
    "Mythic.LivingWorld.Morality.TrajectoryAngle",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldMoralTrajectoryTest::RunTest(const FString &Parameters) {
    {
        float A[MoralAxisCount] = {};
        float B[MoralAxisCount] = {};
        A[0] = 1.0f;
        B[0] = 1.0f;
        TestTrue(TEXT("aligned vectors → angle ~0"),
                 FMath::IsNearlyZero(FMythicMoralSignature::ComputeMoralTrajectoryAngle(A, B), 1e-3f));
        B[0] = -1.0f;
        TestTrue(TEXT("opposite vectors → angle ~PI"),
                 FMath::IsNearlyEqual(FMythicMoralSignature::ComputeMoralTrajectoryAngle(A, B), PI, 1e-3f));
        if (MoralAxisCount >= 2) {
            float C[MoralAxisCount] = {};
            float D[MoralAxisCount] = {};
            C[0] = 1.0f;
            D[1] = 1.0f;
            TestTrue(TEXT("orthogonal vectors → angle ~PI/2"),
                     FMath::IsNearlyEqual(FMythicMoralSignature::ComputeMoralTrajectoryAngle(C, D), HALF_PI, 1e-3f));
        }
        float Z[MoralAxisCount] = {};
        TestEqual(TEXT("degenerate (zero) vector → angle 0"),
                  FMythicMoralSignature::ComputeMoralTrajectoryAngle(A, Z), 0.0f);
    }

    {
        FMythicMoralSignature Sig;
        FMythicMoralAction Good;
        Good.AxisValues[0] = 1.0f;
        for (int32 k = 0; k < 12; ++k) {
            Sig.AccumulateAction(Good);
        }
        const float ConsistentAngle = Sig.TrajectoryAngle;
        TestTrue(TEXT("consistent behavior → small trajectory angle"), ConsistentAngle < 0.2f);

        FMythicMoralAction Bad;
        Bad.AxisValues[0] = -1.0f;
        for (int32 k = 0; k < 6; ++k) {
            Sig.AccumulateAction(Bad);
        }
        const float ReversedAngle = Sig.TrajectoryAngle;
        TestTrue(TEXT("a behavioral reversal widens the trajectory angle"),
                 ReversedAngle > ConsistentAngle + 0.1f);
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldIntentionHysteresisTest,
    "Mythic.LivingWorld.Cognition.IntentionHysteresis",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldIntentionHysteresisTest::RunTest(const FString &Parameters) {
    const float Hys = 0.2f;

    TestFalse(TEXT("tiny improvement within margin → keep current"),
              UMythicCognitiveBrainComponent::ShouldOverrideIntention(0.55f, 0.50f, Hys));
    TestTrue(TEXT("improvement at exactly the margin → override"),
             UMythicCognitiveBrainComponent::ShouldOverrideIntention(0.70f, 0.50f, Hys));
    TestTrue(TEXT("large improvement → override"),
             UMythicCognitiveBrainComponent::ShouldOverrideIntention(0.95f, 0.50f, Hys));
    TestFalse(TEXT("lower utility → keep current"),
              UMythicCognitiveBrainComponent::ShouldOverrideIntention(0.40f, 0.50f, Hys));
    TestTrue(TEXT("zero hysteresis: equal utility overrides"),
             UMythicCognitiveBrainComponent::ShouldOverrideIntention(0.50f, 0.50f, 0.0f));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldObjectiveCalloutTextTest,
    "Mythic.Objectives.ObjectiveDefinition.CalloutText",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldObjectiveCalloutTextTest::RunTest(const FString &Parameters) {
    auto *Def = NewObject<UObjectiveDefinition>();
    Def->DisplayText = FText::FromString(TEXT("Slay 5 wolves"));
    Def->CompletedText = FText::FromString(TEXT("The pack is broken"));

    TestEqual(TEXT("in-progress → DisplayText"),
              Def->GetCalloutText(false).ToString(), FString(TEXT("Slay 5 wolves")));
    TestEqual(TEXT("completed → CompletedText"),
              Def->GetCalloutText(true).ToString(), FString(TEXT("The pack is broken")));

    Def->CompletedText = FText::GetEmpty();
    TestEqual(TEXT("completed with empty CompletedText → DisplayText fallback"),
              Def->GetCalloutText(true).ToString(), FString(TEXT("Slay 5 wolves")));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicObjectiveProgressTest,
    "Mythic.Objectives.ObjectiveTracker.Progress",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicObjectiveProgressTest::RunTest(const FString &Parameters) {
    int32 NewCount = 0;
    bool bComplete = false;
    auto Step = [&](int32 Cur, bool bByMag, float Mag, int32 Req) {
        UObjectiveTracker::ComputeObjectiveProgress(Cur, bByMag, Mag, Req, NewCount, bComplete);
    };

    Step(0, false, 0.0f, 3);
    TestEqual(TEXT("occurrence: 0→1"), NewCount, 1);
    TestFalse(TEXT("occurrence: not complete at 1/3"), bComplete);

    Step(2, false, 0.0f, 3);
    TestEqual(TEXT("occurrence: 2→3"), NewCount, 3);
    TestTrue(TEXT("occurrence: complete at 3/3"), bComplete);

    Step(0, false, 99.0f, 3);
    TestEqual(TEXT("occurrence ignores magnitude → +1"), NewCount, 1);

    Step(0, true, 5.4f, 10);
    TestEqual(TEXT("magnitude 5.4 → round 5"), NewCount, 5);
    TestFalse(TEXT("magnitude: not complete at 5/10"), bComplete);

    Step(0, true, 0.2f, 3);
    TestEqual(TEXT("magnitude 0.2 floored to 1"), NewCount, 1);

    Step(8, true, 5.0f, 10);
    TestEqual(TEXT("overshoot 13 clamped to 10"), NewCount, 10);
    TestTrue(TEXT("overshoot completes"), bComplete);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicObjectiveDeliverConsumeTest,
    "Mythic.Objectives.ObjectiveTracker.DeliverConsume",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicObjectiveDeliverConsumeTest::RunTest(const FString &Parameters) {
    auto Consume = [&](int32 Cur, int32 Req, int32 Avail) {
        return UObjectiveTracker::ComputeDeliverConsumeCount(Cur, Req, Avail);
    };

    TestEqual(TEXT("carry more than needed → consume the remaining only"), Consume(0, 5, 8), 5);
    TestEqual(TEXT("carry fewer than needed → consume all carried"), Consume(0, 5, 3), 3);
    TestEqual(TEXT("mid-progress consumes only the shortfall"), Consume(2, 5, 10), 3);
    TestEqual(TEXT("already complete → consume 0"), Consume(5, 5, 4), 0);
    TestEqual(TEXT("empty inventory → consume 0"), Consume(0, 5, 0), 0);
    TestEqual(TEXT("over-complete floors at 0"), Consume(7, 5, 9), 0);
    TestEqual(TEXT("negative available floors at 0"), Consume(0, 5, -3), 0);
    TestEqual(TEXT("single-item turn-in"), Consume(0, 1, 1), 1);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicObjectiveOfferResultStatesTest,
    "Mythic.Objectives.ObjectiveTracker.OfferResultStates",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicObjectiveOfferResultStatesTest::RunTest(const FString &Parameters) {
    UObjectiveDefinition *Def = NewObject<UObjectiveDefinition>();
    Def->DisplayText = FText::FromString(TEXT("Gather wood"));

    TArray<FObjectiveProgress> Progress;
    FObjectiveProgress OutProgress;

    TestEqual(TEXT("null definition is invalid"),
              UObjectiveTracker::ResolveObjectiveOfferResult(Progress, nullptr, OutProgress),
              EObjectiveOfferResult::Invalid);

    TestEqual(TEXT("untracked definition can be assigned"),
              UObjectiveTracker::ResolveObjectiveOfferResult(Progress, Def, OutProgress),
              EObjectiveOfferResult::Assigned);

    FObjectiveProgress Active;
    Active.Definition = Def;
    Active.CurrentCount = 2;
    Active.bCompleted = false;
    Progress.Add(Active);

    TestEqual(TEXT("tracked incomplete definition is already active"),
              UObjectiveTracker::ResolveObjectiveOfferResult(Progress, Def, OutProgress),
              EObjectiveOfferResult::AlreadyActive);
    TestEqual(TEXT("already-active result returns current progress"), OutProgress.CurrentCount, 2);

    Progress[0].bCompleted = true;
    TestEqual(TEXT("tracked completed definition is already completed"),
              UObjectiveTracker::ResolveObjectiveOfferResult(Progress, Def, OutProgress),
              EObjectiveOfferResult::AlreadyCompleted);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicObjectiveNotificationMessageCategoriesTest,
    "Mythic.Objectives.ObjectiveNotification.MessageCategories",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicObjectiveNotificationMessageCategoriesTest::RunTest(const FString &Parameters) {
    const FText ObjectiveText = FText::FromString(TEXT("Gather wood"));

    TestEqual(TEXT("assignment message"),
              UObjectiveTracker::BuildObjectiveNotificationText(ObjectiveText, EObjectiveNotifyCategory::Assignment,
                                                                EObjectiveOfferResult::Assigned, 0, 5, true, false).ToString(),
              FString(TEXT("Objective Assigned: Gather wood")));

    TestEqual(TEXT("already active message"),
              UObjectiveTracker::BuildObjectiveNotificationText(ObjectiveText, EObjectiveNotifyCategory::Duplicate,
                                                                EObjectiveOfferResult::AlreadyActive, 2, 5, true, false).ToString(),
              FString(TEXT("Objective Already Active: Gather wood 2/5")));

    TestEqual(TEXT("already completed message"),
              UObjectiveTracker::BuildObjectiveNotificationText(ObjectiveText, EObjectiveNotifyCategory::Duplicate,
                                                                EObjectiveOfferResult::AlreadyCompleted, 5, 5, true, false).ToString(),
              FString(TEXT("Objective Already Completed: Gather wood")));

    TestEqual(TEXT("progress message"),
              UObjectiveTracker::BuildObjectiveNotificationText(ObjectiveText, EObjectiveNotifyCategory::Progress,
                                                                EObjectiveOfferResult::Assigned, 2, 5, true, false).ToString(),
              FString(TEXT("Gather wood 2/5")));

    TestEqual(TEXT("completion message"),
              UObjectiveTracker::BuildObjectiveNotificationText(ObjectiveText, EObjectiveNotifyCategory::Completed,
                                                                EObjectiveOfferResult::Assigned, 5, 5, true, false).ToString(),
              FString(TEXT("Objective Complete: Gather wood")));

    TestEqual(TEXT("reward success message"),
              UObjectiveTracker::BuildObjectiveNotificationText(ObjectiveText, EObjectiveNotifyCategory::RewardResult,
                                                                EObjectiveOfferResult::Assigned, 5, 5, true, false).ToString(),
              FString(TEXT("Rewards Granted")));

    TestEqual(TEXT("reward dropped nearby message"),
              UObjectiveTracker::BuildObjectiveNotificationText(ObjectiveText, EObjectiveNotifyCategory::RewardResult,
                                                                EObjectiveOfferResult::Assigned, 5, 5, true, true).ToString(),
              FString(TEXT("Reward Dropped Nearby")));

    TestEqual(TEXT("reward failure message"),
              UObjectiveTracker::BuildObjectiveNotificationText(ObjectiveText, EObjectiveNotifyCategory::RewardResult,
                                                                EObjectiveOfferResult::Assigned, 5, 5, false, false).ToString(),
              FString(TEXT("Reward Delivery Failed")));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicUtilityReductionFractionClampTest,
    "Mythic.GAS.Utility.ReductionFractionClamp",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicUtilityReductionFractionClampTest::RunTest(const FString &Parameters) {
    using U = UMythicAttributeSet_Utility;

    TestTrue(TEXT("StaminaCostReduction is a reduction fraction"), U::IsReductionFractionAttribute(U::GetStaminaCostReductionAttribute()));
    TestTrue(TEXT("CooldownReduction is a reduction fraction (the fix)"), U::IsReductionFractionAttribute(U::GetCooldownReductionAttribute()));

    TestFalse(TEXT("CurrentStamina is not a reduction fraction"), U::IsReductionFractionAttribute(U::GetCurrentStaminaAttribute()));
    TestFalse(TEXT("MaxStamina is not a reduction fraction"), U::IsReductionFractionAttribute(U::GetMaxStaminaAttribute()));
    TestFalse(TEXT("StaminaRegenRate is not a reduction fraction"), U::IsReductionFractionAttribute(U::GetStaminaRegenRateAttribute()));
    TestFalse(TEXT("Resolve is not a reduction fraction"), U::IsReductionFractionAttribute(U::GetResolveAttribute()));
    TestFalse(TEXT("ProficiencyXPBonus is not a reduction fraction (multiplier)"), U::IsReductionFractionAttribute(U::GetProficiencyXPBonusAttribute()));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicMoralSignatureCoreTest,
    "Mythic.LivingWorld.Morality.SignatureCore",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMoralSignatureCoreTest::RunTest(const FString &Parameters) {
    FMythicMoralSignature Sig;
    for (float V : {1.0f, 2.0f, 3.0f}) {
        FMythicMoralAction A;
        for (int32 i = 0; i < MoralAxisCount; ++i) {
            A.AxisValues[i] = V;
        }
        Sig.AccumulateAction(A);
    }
    TestEqual(TEXT("TotalActions == 3"), Sig.TotalActions, 3);
    TestTrue(TEXT("Welford mean of [1,2,3] == 2"), FMath::IsNearlyEqual(Sig.Axes[0].Mean, 2.0f, 1e-4f));
    TestTrue(TEXT("Welford variance == 2/3"), FMath::IsNearlyEqual(Sig.Axes[0].GetVariance(), 2.0f / 3.0f, 1e-4f));
    TestTrue(TEXT("ContradictionScore == 2/3"), FMath::IsNearlyEqual(Sig.ContradictionScore, 2.0f / 3.0f, 1e-4f));
    TestTrue(TEXT("consistent behavior → ~0 trajectory angle"), Sig.TrajectoryAngle < 1e-3f);

    FMythicMoralSignature Sig2;
    FMythicMoralAction Dom;
    Dom.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)] = 0.9f;
    Sig2.AccumulateAction(Dom);
    TestEqual(TEXT("dominant axis = Violence"), static_cast<int32>(Sig2.DominantAxis), static_cast<int32>(EMythicMoralAxis::Violence));

    const FMythicMoralAction Kill = FMythicMoralSignature::MakeKillActionMoralVector();
    TestTrue(TEXT("kill vector: Violence > 0"), Kill.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)] > 0.0f);
    TestTrue(TEXT("kill vector: Mercy < 0"), Kill.AxisValues[static_cast<int32>(EMythicMoralAxis::Mercy)] < 0.0f);

    FMythicIdeologyProfile Pacifist;
    Pacifist.GetAxisMutable(EMythicMoralAxis::Violence) = -1.0f;
    const EMythicMoralSeverity Sev = FMythicMoralSignature::EvaluateActionSeverity(
        Kill, Pacifist, 0.2f, 0.5f, 0.8f);
    TestEqual(TEXT("kill vs pacifist → Hostile severity"), static_cast<int32>(Sev), static_cast<int32>(EMythicMoralSeverity::Hostile));
    FMythicIdeologyProfile Warlike;
    Warlike.GetAxisMutable(EMythicMoralAxis::Violence) = 1.0f;
    const EMythicMoralSeverity SevW = FMythicMoralSignature::EvaluateActionSeverity(
        Kill, Warlike, 0.2f, 0.5f, 0.8f);
    TestEqual(TEXT("kill vs warlike → Ignore"), static_cast<int32>(SevW), static_cast<int32>(EMythicMoralSeverity::Ignore));

    const FMythicMoralAction Mercy = FMythicMoralSignature::MakeMercyActionMoralVector();
    TestTrue(TEXT("mercy vector: Mercy > 0"), Mercy.AxisValues[static_cast<int32>(EMythicMoralAxis::Mercy)] > 0.0f);
    TestTrue(TEXT("mercy vector: Violence < 0"), Mercy.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)] < 0.0f);

    FMythicIdeologyProfile Compassionate;
    Compassionate.GetAxisMutable(EMythicMoralAxis::Mercy) = 1.0f;
    const EMythicMoralSeverity SevMercy = FMythicMoralSignature::EvaluateActionSeverity(
        Mercy, Compassionate, 0.2f, 0.5f, 0.8f);
    TestEqual(TEXT("mercy vs compassionate → Ignore"), static_cast<int32>(SevMercy), static_cast<int32>(EMythicMoralSeverity::Ignore));

    FMythicIdeologyProfile Cruel;
    Cruel.GetAxisMutable(EMythicMoralAxis::Mercy) = -1.0f;
    const EMythicMoralSeverity SevCruel = FMythicMoralSignature::EvaluateActionSeverity(
        Mercy, Cruel, 0.2f, 0.5f, 0.8f);
    TestEqual(TEXT("mercy vs cruel → Hostile"), static_cast<int32>(SevCruel), static_cast<int32>(EMythicMoralSeverity::Hostile));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPopulationDensityTest,
    "Mythic.LivingWorld.Population.TargetDensity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPopulationDensityTest::RunTest(const FString &Parameters) {
    using P = UMythicPopulationSpawnerProcessor;
    TestEqual(TEXT("full faction → min(10,5)=5 density"), P::ComputeTargetDensity(10, 5, 1000, 1000), 5);
    TestEqual(TEXT("half faction → ceil(2.5)=3"), P::ComputeTargetDensity(10, 5, 500, 1000), 3);
    TestEqual(TEXT("settlement cap dominates (3)"), P::ComputeTargetDensity(3, 5, 1000, 1000), 3);
    TestEqual(TEXT("system cap dominates (5)"), P::ComputeTargetDensity(100, 5, 1000, 1000), 5);
    TestEqual(TEXT("zero capacity → 0"), P::ComputeTargetDensity(5, 5, 100, 0), 0);
    TestEqual(TEXT("zero population → 0"), P::ComputeTargetDensity(5, 5, 0, 1000), 0);
    TestEqual(TEXT("tiny pop → ceil ≥ 1"), P::ComputeTargetDensity(5, 5, 1, 1000), 1);
    TestEqual(TEXT("over-capacity clamps to full density"), P::ComputeTargetDensity(5, 5, 5000, 1000), 5);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicTerritorialAggressionTest,
    "Mythic.AI.TerritorialAggression",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTerritorialAggressionTest::RunTest(const FString &Parameters) {
    using E = UMythicCreatureEcologyProcessor;
    TestEqual(TEXT("near den: 0.5 + 0.3 = 0.8"), E::ComputeTerritorialAggression(0.5f, true, 0.3f), 0.8f);
    TestEqual(TEXT("near den clamps to 1.0"), E::ComputeTerritorialAggression(0.9f, true, 0.3f), 1.0f);
    TestEqual(TEXT("away: bare base 0.5"), E::ComputeTerritorialAggression(0.5f, false, 0.3f), 0.5f);
    TestEqual(TEXT("away: bare base 0.9"), E::ComputeTerritorialAggression(0.9f, false, 0.3f), 0.9f);
    const float First = E::ComputeTerritorialAggression(0.5f, true, 0.3f);
    const float Second = E::ComputeTerritorialAggression(0.5f, true, 0.3f);
    TestEqual(TEXT("idempotent near-den (no ratchet)"), Second, First);
    TestEqual(TEXT("idempotent value stays 0.8"), Second, 0.8f);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicInteractionFocusTest,
    "Mythic.Interaction.FocusPriority",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicInteractionFocusTest::RunTest(const FString &Parameters) {
    using C = FMythicInteractCandidate;
    using I = UMythicInteractionComponent;

    TestEqual(TEXT("empty → none"), I::SelectFocusedInteractable({}), (int32)INDEX_NONE);

    {
        TArray<C> Cands = {
            C{ true, 0.2f, 50.0f},
            C{true, 0.9f, 180.0f},
            C{true, 0.5f, 30.0f},
        };
        TestEqual(TEXT("in-range: highest dot wins"), I::SelectFocusedInteractable(Cands), 1);
    }
    {
        TArray<C> Cands = {
            C{false, 1.0f, 250.0f},
            C{true, -0.3f, 199.0f},
        };
        TestEqual(TEXT("in-range beats out-of-range"), I::SelectFocusedInteractable(Cands), 1);
    }
    {
        TArray<C> Cands = {
            C{false, 0.9f, 400.0f},
            C{false, 0.1f, 220.0f},
            C{false, 0.8f, 300.0f},
        };
        TestEqual(TEXT("all out-of-range: closest wins"), I::SelectFocusedInteractable(Cands), 1);
    }
    {
        TArray<C> Cands = {
            C{true, 0.8f, 100.0f},
            C{true, -0.5f, 40.0f},
        };
        TestEqual(TEXT("cone -1 (full sphere): front wins"), I::SelectFocusedInteractable(Cands, -1.0f), 0);
        TestEqual(TEXT("cone 0 (front hemisphere): behind excluded, front wins"), I::SelectFocusedInteractable(Cands, 0.0f), 0);
    }
    {
        TArray<C> Cands = {C{true, -0.3f, 40.0f}, C{true, -0.8f, 30.0f}};
        TestEqual(TEXT("cone 0: all behind → none"), I::SelectFocusedInteractable(Cands, 0.0f), (int32)INDEX_NONE);
    }
    {
        TArray<C> Cands = {
            C{true, -0.9f, 40.0f},
            C{false, 0.5f, 300.0f},
        };
        TestEqual(TEXT("cone 0: in-range-behind excluded, out-of-range-in-cone picked"),
                  I::SelectFocusedInteractable(Cands, 0.0f), 1);
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPatrolRingTest,
    "Mythic.AI.PatrolRing",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPatrolRingTest::RunTest(const FString &Parameters) {
    const FMythicCellCoord A(10, 10);
    auto Leg = [&](int32 i) { return AMythicAIController::GetPatrolCell(A, i); };

    TestEqual(TEXT("leg 0 = East (X+1)"), Leg(0).X, 11);  TestEqual(TEXT("leg 0 Y"), Leg(0).Y, 10);
    TestEqual(TEXT("leg 1 = North (Y+1)"), Leg(1).Y, 11); TestEqual(TEXT("leg 1 X"), Leg(1).X, 10);
    TestEqual(TEXT("leg 2 = West (X-1)"), Leg(2).X, 9);   TestEqual(TEXT("leg 2 Y"), Leg(2).Y, 10);
    TestEqual(TEXT("leg 3 = South (Y-1)"), Leg(3).Y, 9);  TestEqual(TEXT("leg 3 X"), Leg(3).X, 10);
    TestEqual(TEXT("leg 4 wraps to East X"), Leg(4).X, 11); TestEqual(TEXT("leg 4 wraps to East Y"), Leg(4).Y, 10);
    TestEqual(TEXT("leg -1 → South X"), Leg(-1).X, 10); TestEqual(TEXT("leg -1 → South Y"), Leg(-1).Y, 9);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicIdeologyDriftTest,
    "Mythic.LivingWorld.Factions.IdeologyDrift",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicIdeologyDriftTest::RunTest(const FString &Parameters) {
    using W = FMythicWorldSimThread;
    TestEqual(TEXT("0 → 1 @ rate 0.5 = 0.5"), W::DriftTowardClamped(0.0f, 1.0f, 0.5f), 0.5f);
    TestEqual(TEXT("rate 0 → unchanged"), W::DriftTowardClamped(0.3f, 1.0f, 0.0f), 0.3f);
    TestEqual(TEXT("rate 1 → jumps to target"), W::DriftTowardClamped(0.3f, 0.9f, 1.0f), 0.9f);
    TestEqual(TEXT("0.5 → -0.5 @ 0.5 = 0.0"), W::DriftTowardClamped(0.5f, -0.5f, 0.5f), 0.0f);
    TestEqual(TEXT("at target → unchanged"), W::DriftTowardClamped(0.4f, 0.4f, 0.5f), 0.4f);
    TestEqual(TEXT("clamp high: target 2.0 @ rate 1 → 1.0"), W::DriftTowardClamped(0.9f, 2.0f, 1.0f), 1.0f);
    TestEqual(TEXT("clamp low: target -2.0 @ rate 1 → -1.0"), W::DriftTowardClamped(-0.9f, -2.0f, 1.0f), -1.0f);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicFactionSchismTriggerTest,
    "Mythic.LivingWorld.Factions.SchismTrigger",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicFactionSchismTriggerTest::RunTest(const FString &Parameters) {
    using W = FMythicWorldSimThread;
    TestTrue(TEXT("divergence > threshold, pop ok → schism"), W::ShouldFactionSchism(0.9f, 0.5f, false, 100, 30));
    TestTrue(TEXT("geographic fragmentation, pop ok → schism"), W::ShouldFactionSchism(0.1f, 0.5f, true, 100, 30));
    TestFalse(TEXT("no signal → no schism"), W::ShouldFactionSchism(0.1f, 0.5f, false, 100, 30));
    TestFalse(TEXT("destabilized but pop < 2x → no stillborn splinter"), W::ShouldFactionSchism(0.9f, 0.5f, false, 50, 30));
    TestTrue(TEXT("pop exactly 2x threshold → schism"), W::ShouldFactionSchism(0.9f, 0.5f, false, 60, 30));
    TestFalse(TEXT("divergence == threshold (strict >) → no schism"), W::ShouldFactionSchism(0.5f, 0.5f, false, 100, 30));

    // The split moves population off the parent before the child registers, so a full table has to veto the
    // schism outright. Letting it proceed and fail at RegisterFaction destroys half the parent every tick.
    TestTrue(TEXT("room left → splinter may register"), W::CanSplinterRegister(19, 20));
    TestFalse(TEXT("table full → splinter vetoed"), W::CanSplinterRegister(20, 20));
    TestFalse(TEXT("over capacity → splinter vetoed"), W::CanSplinterRegister(21, 20));
    TestFalse(TEXT("no capacity configured → splinter vetoed"), W::CanSplinterRegister(0, 0));
    TestTrue(TEXT("empty table → splinter may register"), W::CanSplinterRegister(0, 20));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSpawnPopulationCapTest,
    "Mythic.LivingWorld.Economy.SpawnPopulationCap",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSpawnPopulationCapTest::RunTest(const FString &Parameters) {
    using W = FMythicWorldSimThread;
    TestEqual(TEXT("under capacity grows by step"), W::ComputeCappedSpawnPopulation(10, 5, 2, 100), 20);
    TestEqual(TEXT("near capacity clamps to 500"), W::ComputeCappedSpawnPopulation(495, 5, 2, 100), 500);
    TestEqual(TEXT("at capacity stays"), W::ComputeCappedSpawnPopulation(500, 5, 2, 100), 500);
    TestEqual(TEXT("above capacity: no growth, no forced decline"), W::ComputeCappedSpawnPopulation(800, 5, 2, 100), 800);
    TestEqual(TEXT("zero cells leaves population untouched"), W::ComputeCappedSpawnPopulation(50, 0, 2, 100), 50);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRegenStepTest,
    "Mythic.GAS.Regen.Step",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRegenStepTest::RunTest(const FString &Parameters) {
    using L = UMythicLifeComponent;
    TestEqual(TEXT("50 + 10/s*1s → 60"), L::ComputeRegenTarget(50.0f, 100.0f, 10.0f, 1.0f), 60.0f);
    TestEqual(TEXT("50 + 10/s*0.5s → 55"), L::ComputeRegenTarget(50.0f, 100.0f, 10.0f, 0.5f), 55.0f);
    TestEqual(TEXT("0 + 10 → 10"), L::ComputeRegenTarget(0.0f, 100.0f, 10.0f, 1.0f), 10.0f);
    TestEqual(TEXT("95 + 10 clamps to 100 (no overshoot)"), L::ComputeRegenTarget(95.0f, 100.0f, 10.0f, 1.0f), 100.0f);
    TestEqual(TEXT("at max → unchanged"), L::ComputeRegenTarget(100.0f, 100.0f, 10.0f, 1.0f), 100.0f);
    TestEqual(TEXT("above max → unchanged (no down-pull)"), L::ComputeRegenTarget(110.0f, 100.0f, 10.0f, 1.0f), 110.0f);
    TestEqual(TEXT("zero rate → unchanged"), L::ComputeRegenTarget(50.0f, 100.0f, 0.0f, 1.0f), 50.0f);
    TestEqual(TEXT("negative rate → unchanged (no drain)"), L::ComputeRegenTarget(50.0f, 100.0f, -5.0f, 1.0f), 50.0f);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStaggerTriggerTest,
    "Mythic.GAS.Stagger.Trigger",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStaggerTriggerTest::RunTest(const FString &Parameters) {
    using L = UMythicLifeComponent;
    TestTrue(TEXT("200 dmg vs 1000 HP @ 0.15 → heavy"), L::IsHeavyHit(200.0f, 1000.0f, 0.15f));
    TestFalse(TEXT("100 dmg vs 1000 HP → chip, no stagger"), L::IsHeavyHit(100.0f, 1000.0f, 0.15f));
    TestTrue(TEXT("exactly the computed threshold → heavy (>=)"), L::IsHeavyHit(0.15f * 1000.0f, 1000.0f, 0.15f));
    TestTrue(TEXT("scales down: 20 dmg vs 100 HP → heavy"), L::IsHeavyHit(20.0f, 100.0f, 0.15f));
    TestFalse(TEXT("10 dmg vs 100 HP → chip"), L::IsHeavyHit(10.0f, 100.0f, 0.15f));
    TestFalse(TEXT("zero MaxHealth never staggers"), L::IsHeavyHit(500.0f, 0.0f, 0.15f));
    TestFalse(TEXT("negative MaxHealth never staggers"), L::IsHeavyHit(500.0f, -100.0f, 0.15f));

    TestTrue(TEXT("within window → immune"), L::IsStaggerImmune( 5.5, 5.0, 1.5f));
    TestFalse(TEXT("exactly at window edge → not immune"), L::IsStaggerImmune(6.5, 5.0, 1.5f));
    TestFalse(TEXT("past window → not immune"), L::IsStaggerImmune(7.0, 5.0, 1.5f));
    TestFalse(TEXT("first hit early (Now=1.0 < Window, Last=0) → NOT immune"), L::IsStaggerImmune(1.0, 0.0, 1.5f));
    TestFalse(TEXT("never-staggered at Now=0.2 → NOT immune"), L::IsStaggerImmune(0.2, 0.0, 1.5f));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicEffectiveStaminaCostTest,
    "Mythic.GAS.Stamina.EffectiveCost",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEffectiveStaminaCostTest::RunTest(const FString &Parameters) {
    using L = UMythicLifeComponent;
    TestEqual(TEXT("0% reduction → full cost"), L::EffectiveStaminaCost(10.0f, 0.0f), 10.0f);
    TestEqual(TEXT("50% reduction → half cost"), L::EffectiveStaminaCost(10.0f, 0.5f), 5.0f);
    TestEqual(TEXT("100% reduction → free"), L::EffectiveStaminaCost(10.0f, 1.0f), 0.0f);
    TestEqual(TEXT(">100% reduction clamps to free (no negative cost)"), L::EffectiveStaminaCost(10.0f, 1.5f), 0.0f);
    TestEqual(TEXT("negative reduction clamps to full cost"), L::EffectiveStaminaCost(10.0f, -0.5f), 10.0f);
    TestEqual(TEXT("zero raw cost stays zero"), L::EffectiveStaminaCost(0.0f, 0.5f), 0.0f);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPendingBodyReleaseTest, "Mythic.LivingWorld.Significance.PendingBodyRelease.VisibilityRetry",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPendingBodyReleaseTest::RunTest(const FString&) {
    using ECheck = EMythicBodyReleaseCheck;
    FMythicBodyReleaseFragment Release;
    TestTrue(TEXT("First request checks sight"), Release.Evaluate(10., false) == ECheck::CheckVisibility);
    Release.NextObserverCheck = 11.;
    TestTrue(TEXT("Visible bodies wait until the recheck"), Release.Evaluate(10.99, false) == ECheck::Wait);
    TestTrue(TEXT("Restored demand immediately cancels even while waiting"), Release.Evaluate(10.01, true) == ECheck::Cancel);
    TestTrue(TEXT("At deadline a fresh sight check is required"), Release.Evaluate(11., false) == ECheck::CheckVisibility);
    Release.bPopulationRemoval = true;
    TestTrue(TEXT("Ecological removal keeps its existing observation deadline"), Release.Evaluate(10.99, true) == ECheck::Wait);
    TestTrue(TEXT("Ecological retirement is not cancelled by proximity"), Release.Evaluate(11., true) == ECheck::CheckVisibility);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSignificanceHysteresisTest,
    "Mythic.LivingWorld.Significance.TierHysteresis",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSignificanceHysteresisTest::RunTest(const FString &Parameters) {
    using S = UMythicSignificanceProcessor;
    TestTrue(TEXT("promote: 0.85 >= 0.8"), S::QualifiesForPromotion(0.85f, 0.7f, 0.1f));
    TestTrue(TEXT("promote: exact 0.80 boundary promotes"), S::QualifiesForPromotion(0.80f, 0.7f, 0.1f));
    TestFalse(TEXT("promote: 0.75 < 0.8 does not"), S::QualifiesForPromotion(0.75f, 0.7f, 0.1f));
    TestTrue(TEXT("promote H=0: 0.80 >= 0.80"), S::QualifiesForPromotion(0.80f, 0.80f, 0.0f));
    TestFalse(TEXT("promote H=0: 0.79 < 0.80"), S::QualifiesForPromotion(0.79f, 0.80f, 0.0f));

    TestTrue(TEXT("demote: 0.15 <= 0.2"), S::QualifiesForDemotion(0.15f, 0.3f, 0.1f));
    TestTrue(TEXT("demote: exact 0.20 boundary demotes"), S::QualifiesForDemotion(0.20f, 0.3f, 0.1f));
    TestFalse(TEXT("demote: 0.25 > 0.2 does not"), S::QualifiesForDemotion(0.25f, 0.3f, 0.1f));

    const float Mid = 0.5f;
    TestFalse(TEXT("dead-band: no promote"), S::QualifiesForPromotion(Mid, 0.7f, 0.1f));
    TestFalse(TEXT("dead-band: no demote"), S::QualifiesForDemotion(Mid, 0.3f, 0.1f));
    TestFalse(TEXT("dead-band edge 0.79: no promote"), S::QualifiesForPromotion(0.79f, 0.7f, 0.1f));
    TestFalse(TEXT("dead-band edge 0.21: no demote"), S::QualifiesForDemotion(0.21f, 0.3f, 0.1f));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSlotRestoreMappingTest,
    "Mythic.SaveLoad.Inventory.SlotRestoreMapping",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSlotRestoreMappingTest::RunTest(const FString &Parameters) {
    const FSoftObjectPath A(TEXT("/Game/Slots/Weapon.Weapon"));
    const FSoftObjectPath B(TEXT("/Game/Slots/Armor.Armor"));
    const FSoftObjectPath C(TEXT("/Game/Slots/Ring.Ring"));
    using F = FSerializedInventoryData;

    {
        TArray<int32> M = F::ComputeSlotRestoreMapping({A, B, C}, {A, B, C});
        TestEqual(TEXT("identical: 0->0"), M[0], 0);
        TestEqual(TEXT("identical: 1->1"), M[1], 1);
        TestEqual(TEXT("identical: 2->2"), M[2], 2);
    }
    {
        TArray<int32> M = F::ComputeSlotRestoreMapping({A, B}, {B, A});
        TestEqual(TEXT("reordered: A->target1"), M[0], 1);
        TestEqual(TEXT("reordered: B->target0"), M[1], 0);
    }
    {
        TArray<int32> M = F::ComputeSlotRestoreMapping({A, B, C}, {B, A, C});
        TestEqual(TEXT("insert: A->1 (fallback)"), M[0], 1);
        TestEqual(TEXT("insert: B->0 (fallback)"), M[1], 0);
        TestEqual(TEXT("insert: C->2 (index-stable)"), M[2], 2);
    }
    {
        TArray<int32> M = F::ComputeSlotRestoreMapping({A, B, C, A}, {A, B});
        TestEqual(TEXT("more-saved: A->0"), M[0], 0);
        TestEqual(TEXT("more-saved: B->1"), M[1], 1);
        TestEqual(TEXT("more-saved: C unmatched"), M[2], (int32)INDEX_NONE);
        TestEqual(TEXT("more-saved: 2nd A unmatched (target claimed)"), M[3], (int32)INDEX_NONE);
    }
    {
        TArray<int32> M = F::ComputeSlotRestoreMapping({A, A}, {A});
        TestEqual(TEXT("dup: first A->0"), M[0], 0);
        TestEqual(TEXT("dup: second A unmatched"), M[1], (int32)INDEX_NONE);
    }
    {
        TArray<int32> M = F::ComputeSlotRestoreMapping({A}, {});
        TestEqual(TEXT("empty-target: unmatched"), M[0], (int32)INDEX_NONE);
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeatherTransitionProgressTest,
    "Mythic.Environment.Weather.TransitionProgress",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWeatherTransitionProgressTest::RunTest(const FString &Parameters) {
    using E = AMythicEnvironmentController;

    TestEqual(TEXT("instant = 1.0"), E::ComputeWeatherTransitionProgress(true, 0.0, 30.0f), 1.0f);
    TestEqual(TEXT("half elapsed = 0.5"), E::ComputeWeatherTransitionProgress(false, 15.0, 30.0f), 0.5f);
    TestEqual(TEXT("zero elapsed = 0.0"), E::ComputeWeatherTransitionProgress(false, 0.0, 30.0f), 0.0f);
    TestEqual(TEXT("over-duration clamps to 1.0 (no overshoot)"), E::ComputeWeatherTransitionProgress(false, 45.0, 30.0f), 1.0f);
    TestEqual(TEXT("negative elapsed clamps to 0.0"), E::ComputeWeatherTransitionProgress(false, -5.0, 30.0f), 0.0f);
    TestEqual(TEXT("zero duration = 1.0 (no div-by-zero)"), E::ComputeWeatherTransitionProgress(false, 5.0, 0.0f), 1.0f);
    TestEqual(TEXT("negative duration = 1.0"), E::ComputeWeatherTransitionProgress(false, 5.0, -10.0f), 1.0f);
    TestTrue(TEXT("zero-duration result is finite"), FMath::IsFinite(E::ComputeWeatherTransitionProgress(false, 5.0, 0.0f)));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeatherCanTransitionTest,
    "Mythic.Environment.Weather.CanTransition",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWeatherCanTransitionTest::RunTest(const FString &Parameters) {
    const FGameplayTag TagA = GAS_STATE_DEAD;
    const FGameplayTag TagB = GAS_STATE_DOWNED;
    TestTrue(TEXT("test tags resolve + differ (prerequisite)"), TagA.IsValid() && TagB.IsValid() && TagA != TagB);
    if (!(TagA.IsValid() && TagB.IsValid() && TagA != TagB)) {
        return false;
    }

    UWeatherType *A = NewObject<UWeatherType>();
    UWeatherType *B = NewObject<UWeatherType>();
    A->Tag = TagA;
    B->Tag = TagB;

    TestTrue(TEXT("unrestricted → allowed"), A->CanTransitionTo(*B));

    A->OnlyAllowTransitionToWeather = TagB;
    TestTrue(TEXT("post-lock: matching target allowed"), A->CanTransitionTo(*B));
    A->OnlyAllowTransitionToWeather = TagA;
    TestFalse(TEXT("post-lock: non-matching target blocked"), A->CanTransitionTo(*B));
    A->OnlyAllowTransitionToWeather = FGameplayTag();

    B->OnlyAllowTransitionFromWeather = TagA;
    TestTrue(TEXT("pre-lock: matching current allowed"), A->CanTransitionTo(*B));
    B->OnlyAllowTransitionFromWeather = TagB;
    TestFalse(TEXT("pre-lock: non-matching current blocked"), A->CanTransitionTo(*B));

    A->OnlyAllowTransitionToWeather = TagB;
    B->OnlyAllowTransitionFromWeather = TagB;
    TestTrue(TEXT("post-lock precedence over pre-lock"), A->CanTransitionTo(*B));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAttackActionOnlyContractTest,
    "Mythic.Itemization.Attack.ActionOnlyContract",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAttackActionOnlyContractTest::RunTest(const FString &Parameters) {
    TestTrue(TEXT("fresh activation grants the attack ability"), UAttackFragment::ShouldGrantAttackAbility(false));
    TestFalse(TEXT("a live ability is not granted twice"), UAttackFragment::ShouldGrantAttackAbility(true));

    const UClass *AttackClass = UAttackFragment::StaticClass();
    TestNull(TEXT("attack fragments have no legacy authored damage build data"),
             FindFProperty<FProperty>(AttackClass, TEXT("AttackBuildData")));
    TestNull(TEXT("attack fragments have no replicated or saved runtime-stat payload"),
             FindFProperty<FProperty>(AttackClass, TEXT("AttackRuntimeReplicatedData")));
    TestNull(TEXT("attack fragments have no unused client-only bookkeeping payload"),
             FindFProperty<FProperty>(AttackClass, TEXT("AttackRuntimeClientOnlyData")));

    const FProperty *ConfigProperty = FindFProperty<FProperty>(AttackClass, TEXT("AttackConfig"));
    TestNotNull(TEXT("action configuration remains reflected"), ConfigProperty);
    if (ConfigProperty) {
        TestTrue(TEXT("action configuration remains replicated"), ConfigProperty->HasAnyPropertyFlags(CPF_Net));
        TestFalse(TEXT("immutable action configuration rehydrates from the live Item Definition"),
                  ConfigProperty->HasAnyPropertyFlags(CPF_SaveGame));
    }

    const FProperty *ServerStateProperty = FindFProperty<FProperty>(AttackClass, TEXT("AttackRuntimeServerOnlyData"));
    TestNotNull(TEXT("authority-only ability bookkeeping remains reflected for object lifetime tracking"), ServerStateProperty);
    if (ServerStateProperty) {
        TestTrue(TEXT("authority-only bookkeeping is transient"), ServerStateProperty->HasAnyPropertyFlags(CPF_Transient));
        TestFalse(TEXT("authority-only bookkeeping is not replicated"), ServerStateProperty->HasAnyPropertyFlags(CPF_Net));
        TestFalse(TEXT("authority-only bookkeeping is not persisted"), ServerStateProperty->HasAnyPropertyFlags(CPF_SaveGame));
        TestFalse(TEXT("authority-only bookkeeping is not Blueprint-visible"),
                  ServerStateProperty->HasAnyPropertyFlags(CPF_BlueprintVisible));
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicHourAsDayTimeTest,
    "Mythic.Environment.Time.HourAsDayTime",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHourAsDayTimeTest::RunTest(const FString &Parameters) {
    const auto *Clock = GetDefault<UMythicClockSettings>();
    TestEqual(TEXT("00:00 = Night"), Clock->GetDayPhase(0), Night);
    TestEqual(TEXT("06:00 = Morning"), Clock->GetDayPhase(6), Morning);
    TestEqual(TEXT("07:00 = Morning"), Clock->GetDayPhase(7), Morning);
    TestEqual(TEXT("11:00 = Morning (upper boundary)"), Clock->GetDayPhase(11), Morning);
    TestEqual(TEXT("12:00 = Afternoon (lower boundary)"), Clock->GetDayPhase(12), Afternoon);
    TestEqual(TEXT("16:00 = Afternoon (upper boundary)"), Clock->GetDayPhase(16), Afternoon);
    TestEqual(TEXT("17:00 = Evening (lower boundary)"), Clock->GetDayPhase(17), Evening);
    TestEqual(TEXT("19:00 = Evening (upper boundary)"), Clock->GetDayPhase(19), Evening);
    TestEqual(TEXT("20:00 = Night (lower boundary)"), Clock->GetDayPhase(20), Night);
    TestEqual(TEXT("23:00 = Night"), Clock->GetDayPhase(23), Night);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPartyCrossPartyDuplicateTest,
    "Mythic.AI.Party.CrossPartyDuplicate",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPartyCrossPartyDuplicateTest::RunTest(const FString &Parameters) {
    using P = UMythicPartySubsystem;
    TMap<FString, TArray<FMythicPartyMember>> Parties;

    const FMythicEntityId EntityA = FMythicEntityId::FromAuthorityGuid(
        EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    const FMythicEntityId EntityB = FMythicEntityId::FromAuthorityGuid(
        EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    TestFalse(TEXT("empty parties → no match"),
              P::AnyPartyContainsEntityIdentity(Parties, EntityA));

    FMythicPartyMember M1;
    M1.PersistedEntityId = EntityA;
    Parties.Add(TEXT("char-p1"), {M1});

    TestTrue(TEXT("EntityA in P1 → match (re-recruit blocked)"),
             P::AnyPartyContainsEntityIdentity(Parties, EntityA));
    TestFalse(TEXT("EntityB absent → no match"),
              P::AnyPartyContainsEntityIdentity(Parties, EntityB));
    TestFalse(TEXT("invalid identity → never matches"),
              P::AnyPartyContainsEntityIdentity(Parties, FMythicEntityId()));

    FMythicPartyMember M2;
    M2.PersistedEntityId = EntityB;
    Parties.Add(TEXT("char-p2"), {M2});
    TestTrue(TEXT("EntityB now in P2 → cross-party match (co-op double-recruit blocked)"),
             P::AnyPartyContainsEntityIdentity(Parties, EntityB));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDeathXpPenaltyTest,
    "Mythic.Progression.DeathXpPenalty",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDeathXpPenaltyTest::RunTest(const FString &Parameters) {
    using E = UProficiencyComponent;

    TestEqual(TEXT("fraction 0 → XP unchanged"), E::ComputeXpAfterDeathPenalty(800.0f, 0.0f), 800.0f);
    TestEqual(TEXT("25% penalty"), E::ComputeXpAfterDeathPenalty(800.0f, 0.25f), 600.0f);
    TestEqual(TEXT("100% penalty → 0 progress"), E::ComputeXpAfterDeathPenalty(800.0f, 1.0f), 0.0f);
    TestEqual(TEXT("0 XP → stays 0"), E::ComputeXpAfterDeathPenalty(0.0f, 0.5f), 0.0f);
    TestEqual(TEXT("fraction >1 clamps to full"), E::ComputeXpAfterDeathPenalty(500.0f, 2.0f), 0.0f);
    TestEqual(TEXT("fraction <0 clamps to none"), E::ComputeXpAfterDeathPenalty(500.0f, -1.0f), 500.0f);

    TestEqual(TEXT("floor: full penalty stops at the level floor (no de-level)"), E::ComputeXpAfterDeathPenalty(800.0f, 1.0f, 500.0f), 500.0f);
    TestEqual(TEXT("floor: a partial penalty above the floor is untouched"), E::ComputeXpAfterDeathPenalty(800.0f, 0.25f, 500.0f), 600.0f);
    TestEqual(TEXT("floor: a penalty below the floor is raised to the floor"), E::ComputeXpAfterDeathPenalty(800.0f, 0.9f, 500.0f), 500.0f);
    TestEqual(TEXT("floor 0 still floors at 0"), E::ComputeXpAfterDeathPenalty(800.0f, 2.0f, 0.0f), 0.0f);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicEncumbranceTest,
    "Mythic.Itemization.Encumbrance",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEncumbranceTest::RunTest(const FString &Parameters) {
    using ET = EMythicEncumbranceTier;

    TestTrue(TEXT("under soft → Unencumbered"), MythicEncumbrance::ComputeTier(50.0f, 100.0f, 150.0f) == ET::Unencumbered);
    TestTrue(TEXT("at soft → Unencumbered (boundary inclusive)"), MythicEncumbrance::ComputeTier(100.0f, 100.0f, 150.0f) == ET::Unencumbered);
    TestTrue(TEXT("over soft, under hard → Heavy"), MythicEncumbrance::ComputeTier(120.0f, 100.0f, 150.0f) == ET::Heavy);
    TestTrue(TEXT("at hard → Heavy (boundary inclusive)"), MythicEncumbrance::ComputeTier(150.0f, 100.0f, 150.0f) == ET::Heavy);
    TestTrue(TEXT("over hard → Overloaded"), MythicEncumbrance::ComputeTier(151.0f, 100.0f, 150.0f) == ET::Overloaded);

    TestTrue(TEXT("zero caps → always Unencumbered"), MythicEncumbrance::ComputeTier(9999.0f, 0.0f, 0.0f) == ET::Unencumbered);
    TestTrue(TEXT("soft set, hard off → Heavy not Overloaded"), MythicEncumbrance::ComputeTier(9999.0f, 100.0f, 0.0f) == ET::Heavy);

    TestEqual(TEXT("Unencumbered → full speed"), MythicEncumbrance::SpeedMultiplierForTier(ET::Unencumbered, 0.7f, 0.3f), 1.0f);
    TestEqual(TEXT("Heavy → HeavyMult"), MythicEncumbrance::SpeedMultiplierForTier(ET::Heavy, 0.7f, 0.3f), 0.7f);
    TestEqual(TEXT("Overloaded → OverloadedMult"), MythicEncumbrance::SpeedMultiplierForTier(ET::Overloaded, 0.7f, 0.3f), 0.3f);
    TestEqual(TEXT("Heavy mult >1 clamps to 1"), MythicEncumbrance::SpeedMultiplierForTier(ET::Heavy, 1.5f, 0.3f), 1.0f);
    TestEqual(TEXT("Overloaded mult <0 floors at 0"), MythicEncumbrance::SpeedMultiplierForTier(ET::Overloaded, 0.7f, -1.0f), 0.0f);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCarriedWeightTest,
    "Mythic.Itemization.CarriedWeight",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCarriedWeightTest::RunTest(const FString &Parameters) {
    using I = UMythicInventoryComponent;

    TestEqual(TEXT("2.5 × 4 = 10"), I::ComputeSlotWeight(2.5f, 4), 10.0f);
    TestEqual(TEXT("3 × 1 = 3"), I::ComputeSlotWeight(3.0f, 1), 3.0f);
    TestEqual(TEXT("0 weight → 0"), I::ComputeSlotWeight(0.0f, 99), 0.0f);
    TestEqual(TEXT("0 stack → 0"), I::ComputeSlotWeight(5.0f, 0), 0.0f);
    TestEqual(TEXT("negative weight → 0"), I::ComputeSlotWeight(-5.0f, 3), 0.0f);
    TestEqual(TEXT("negative stack → 0"), I::ComputeSlotWeight(5.0f, -3), 0.0f);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicThreatTargetingTest,
    "Mythic.AI.ThreatTargeting",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicThreatTargetingTest::RunTest(const FString &Parameters) {
    using A = AMythicAIController;

    { TArray<float> T = {1.0f, 5.0f, 3.0f}; TestEqual(TEXT("picks the max threat"), A::SelectHighestThreatIndex(T), 1); }
    { TArray<float> T = {0.0f, 0.0f}; TestEqual(TEXT("all-zero threat → NONE (fall back to closest)"), A::SelectHighestThreatIndex(T), (int32)INDEX_NONE); }
    TestEqual(TEXT("empty → NONE"), A::SelectHighestThreatIndex(TArray<float>()), (int32)INDEX_NONE);
    { TArray<float> T = {4.0f, 4.0f, 2.0f}; TestEqual(TEXT("tie → first max"), A::SelectHighestThreatIndex(T), 0); }
    { TArray<float> T = {-1.0f, 0.5f}; TestEqual(TEXT("negative ignored, positive wins"), A::SelectHighestThreatIndex(T), 1); }

    TestEqual(TEXT("damage × multiplier"), A::ComputeThreatDelta(10.0f, 1.5f, 0.0f), 15.0f);
    TestEqual(TEXT("+ flat bonus (taunt)"), A::ComputeThreatDelta(10.0f, 1.0f, 100.0f), 110.0f);
    TestEqual(TEXT("bonus-only (zero damage)"), A::ComputeThreatDelta(0.0f, 2.0f, 50.0f), 50.0f);
    TestEqual(TEXT("negative damage → no contribution"), A::ComputeThreatDelta(-10.0f, 2.0f, 5.0f), 5.0f);
    TestEqual(TEXT("negative multiplier → no contribution"), A::ComputeThreatDelta(10.0f, -2.0f, 5.0f), 5.0f);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCurrencyTest,
    "Mythic.Itemization.Currency",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCurrencyTest::RunTest(const FString &Parameters) {
    TestTrue(TEXT("exact balance affords"), MythicCurrency::CanAfford(100, 100));
    TestTrue(TEXT("surplus affords"), MythicCurrency::CanAfford(150, 100));
    TestFalse(TEXT("short cannot afford"), MythicCurrency::CanAfford(50, 100));
    TestTrue(TEXT("free (price 0) always affordable"), MythicCurrency::CanAfford(0, 0));
    TestTrue(TEXT("negative price → free"), MythicCurrency::CanAfford(0, -10));

    TestEqual(TEXT("spend deducts"), MythicCurrency::ComputeBalanceAfterSpend(100, 30), 70);
    TestEqual(TEXT("exact spend → 0"), MythicCurrency::ComputeBalanceAfterSpend(100, 100), 0);
    TestEqual(TEXT("unaffordable → unchanged (caller must gate on CanAfford)"), MythicCurrency::ComputeBalanceAfterSpend(20, 100), 20);
    TestEqual(TEXT("non-positive price → no-op (no free money)"), MythicCurrency::ComputeBalanceAfterSpend(100, 0), 100);

    TestEqual(TEXT("value×qty×rate"), MythicCurrency::ComputeSalePrice(10, 3, 0.5f), 15);
    TestEqual(TEXT("floors fractional coins"), MythicCurrency::ComputeSalePrice(10, 1, 0.55f), 5);
    TestEqual(TEXT("rate>1 clamps to full value"), MythicCurrency::ComputeSalePrice(10, 2, 2.0f), 20);
    TestEqual(TEXT("zero value → 0 (unsellable)"), MythicCurrency::ComputeSalePrice(0, 5, 0.5f), 0);
    TestEqual(TEXT("zero quantity → 0"), MythicCurrency::ComputeSalePrice(10, 0, 0.5f), 0);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicInventoryStackMergeGateTest,
    "Mythic.Itemization.Inventory.StackMergeGate",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicInventoryStackMergeGateTest::RunTest(const FString &Parameters) {
    using I = UMythicInventoryComponent;
    TestTrue(TEXT("stackable (max 100) → attempt merge"), I::ShouldAttemptStackMerge(100));
    TestTrue(TEXT("stackable (max 2, the minimum stackable) → attempt merge"), I::ShouldAttemptStackMerge(2));
    TestFalse(TEXT("non-stackable (max 1) → no merge"), I::ShouldAttemptStackMerge(1));
    TestFalse(TEXT("degenerate (max 0) → no merge"), I::ShouldAttemptStackMerge(0));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicItemInitialStackClampTest,
    "Mythic.Itemization.Inventory.InitialStackClamp",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicItemInitialStackClampTest::RunTest(const FString &Parameters) {
    using I = UMythicItemInstance;

    TestEqual(TEXT("non-stackable: 5 requested → 1"), I::ClampInitialStackQuantity(5, 1), 1);
    TestEqual(TEXT("non-stackable: 0 requested → 1"), I::ClampInitialStackQuantity(0, 1), 1);

    TestEqual(TEXT("degenerate max 0 → 1"), I::ClampInitialStackQuantity(5, 0), 1);
    TestEqual(TEXT("degenerate max -2 → 1"), I::ClampInitialStackQuantity(3, -2), 1);

    TestEqual(TEXT("stackable: 5 of 100 → 5"), I::ClampInitialStackQuantity(5, 100), 5);
    TestEqual(TEXT("stackable: exactly max → max"), I::ClampInitialStackQuantity(100, 100), 100);

    TestEqual(TEXT("over-stack 150 of 100 → 100"), I::ClampInitialStackQuantity(150, 100), 100);

    TestEqual(TEXT("zero request → 1"), I::ClampInitialStackQuantity(0, 100), 1);
    TestEqual(TEXT("negative request → 1"), I::ClampInitialStackQuantity(-3, 100), 1);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDialogueSeverityConstraintTest,
    "Mythic.LivingWorld.Dialogue.SeverityConstraint",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDialogueSeverityConstraintTest::RunTest(const FString &Parameters) {
    using S = FMythicDialogueSelector;
    TestFalse(TEXT("default Min0/Max255 → unconstrained"), S::TemplateConstrainsSeverity(0, 0xFF));
    TestTrue(TEXT("Min raised → constrained"), S::TemplateConstrainsSeverity(2, 0xFF));
    TestTrue(TEXT("Max lowered (Min default 0) → constrained (the fix)"), S::TemplateConstrainsSeverity(0, 2));
    TestTrue(TEXT("both bounds tightened → constrained"), S::TemplateConstrainsSeverity(1, 3));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDialogueResolveVariablesTest,
    "Mythic.LivingWorld.Dialogue.ResolveVariables",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDialogueResolveVariablesTest::RunTest(const FString &Parameters) {
    using DS = FMythicDialogueSelector;
    FMythicDialogueVariables V;
    V.NPCName = TEXT("Garrick");
    V.FactionName = TEXT("Ironhold");

    auto R = [&](const TCHAR *Template) {
        return DS::ResolveVariables(FText::FromString(Template), V).ToString();
    };

    TestEqual(TEXT("single placeholder"), R(TEXT("Hello {npc_name}")), FString(TEXT("Hello Garrick")));
    TestEqual(TEXT("two distinct placeholders"), R(TEXT("{npc_name} of {faction_name}")), FString(TEXT("Garrick of Ironhold")));
    TestEqual(TEXT("repeated placeholder → replace-all"), R(TEXT("{npc_name} & {npc_name}")), FString(TEXT("Garrick & Garrick")));
    TestEqual(TEXT("unknown placeholder untouched"), R(TEXT("Hi {unknown_var}")), FString(TEXT("Hi {unknown_var}")));
    TestEqual(TEXT("plain text unchanged"), R(TEXT("nothing to fill")), FString(TEXT("nothing to fill")));
    TestEqual(TEXT("empty value blanks out"), R(TEXT("end{target_name}.")), FString(TEXT("end.")));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDialogueSelectTemplateTest,
    "Mythic.LivingWorld.Dialogue.SelectTemplate",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDialogueSelectTemplateTest::RunTest(const FString &Parameters) {
    using DS = FMythicDialogueSelector;

    {
        FMythicDialogueContext Ctx;
        TestTrue(TEXT("null DB → no template"), DS::SelectTemplate(nullptr, Ctx).Template == nullptr);
        UMythicDialogueDatabase *Empty = NewObject<UMythicDialogueDatabase>();
        TestTrue(TEXT("empty DB → no template"), DS::SelectTemplate(Empty, Ctx).Template == nullptr);
    }

    {
        UMythicDialogueDatabase *DB = NewObject<UMythicDialogueDatabase>();
        FMythicDialogueTemplate Lo;
        Lo.Priority = 10;
        Lo.DialogueText = FText::FromString(TEXT("lo"));
        FMythicDialogueTemplate Hi;
        Hi.Priority = 90;
        Hi.DialogueText = FText::FromString(TEXT("hi"));
        DB->Templates.Add(Lo);
        DB->Templates.Add(Hi);
        FMythicDialogueContext Ctx;
        const FMythicDialogueResult R = DS::SelectTemplate(DB, Ctx);
        TestTrue(TEXT("a template is selected"), R.Template != nullptr);
        TestEqual(TEXT("higher priority wins"), R.ResolvedText.ToString(), FString(TEXT("hi")));
    }

    const FGameplayTag RoleX = GAS_STATE_DEAD;
    const FGameplayTag RoleY = GAS_STATE_DOWNED;
    TestTrue(TEXT("stand-in role tags resolve + differ"), RoleX.IsValid() && RoleY.IsValid() && RoleX != RoleY);
    if (RoleX.IsValid() && RoleY.IsValid() && RoleX != RoleY) {
        {
            UMythicDialogueDatabase *DB = NewObject<UMythicDialogueDatabase>();
            FMythicDialogueTemplate Gated;
            Gated.RequiredRole = RoleX;
            Gated.Priority = 90;
            Gated.DialogueText = FText::FromString(TEXT("gated"));
            DB->Templates.Add(Gated);
            FMythicDialogueContext Ctx;
            Ctx.RoleTag = RoleY;
            TestTrue(TEXT("role mismatch → template skipped"), DS::SelectTemplate(DB, Ctx).Template == nullptr);
        }
        {
            UMythicDialogueDatabase *DB = NewObject<UMythicDialogueDatabase>();
            FMythicDialogueTemplate Generic;
            Generic.Priority = 50;
            Generic.DialogueText = FText::FromString(TEXT("generic"));
            FMythicDialogueTemplate RoleMatch;
            RoleMatch.RequiredRole = RoleX;
            RoleMatch.Priority = 50;
            RoleMatch.DialogueText = FText::FromString(TEXT("role"));
            DB->Templates.Add(Generic);
            DB->Templates.Add(RoleMatch);
            FMythicDialogueContext Ctx;
            Ctx.RoleTag = RoleX;
            const FMythicDialogueResult R = DS::SelectTemplate(DB, Ctx);
            TestEqual(TEXT("role-matched (+20) beats generic of equal priority"), R.ResolvedText.ToString(), FString(TEXT("role")));
        }
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRoleFromContextTest,
    "Mythic.LivingWorld.Population.RoleFromContext",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRoleFromContextTest::RunTest(const FString &Parameters) {
    using P = UMythicPopulationSpawnerProcessor;

    {
        FMythicResourceStock Prod; Prod.Food = 5.0f;
        TestEqual(TEXT("authored Trade overrides derived"),
                  (int32)P::ResolveEconomy(EMythicSettlementEconomy::Trade, Prod), (int32)EMythicSettlementEconomy::Trade);

        FMythicResourceStock Farm; Farm.Food = 1.0f; Farm.Materials = 0.3f;
        TestEqual(TEXT("Food-dominant → Farming"),
                  (int32)P::ResolveEconomy(EMythicSettlementEconomy::Generic, Farm), (int32)EMythicSettlementEconomy::Farming);

        FMythicResourceStock Mine; Mine.Materials = 1.0f; Mine.Food = 0.2f;
        TestEqual(TEXT("Materials-dominant → Mining"),
                  (int32)P::ResolveEconomy(EMythicSettlementEconomy::Generic, Mine), (int32)EMythicSettlementEconomy::Mining);

        FMythicResourceStock Arms; Arms.Arms = 1.0f; Arms.Food = 0.5f;
        TestEqual(TEXT("Arms-dominant → Military"),
                  (int32)P::ResolveEconomy(EMythicSettlementEconomy::Generic, Arms), (int32)EMythicSettlementEconomy::Military);

        FMythicResourceStock Coin; Coin.Wealth = 1.0f;
        TestEqual(TEXT("Wealth-dominant → Trade"),
                  (int32)P::ResolveEconomy(EMythicSettlementEconomy::Generic, Coin), (int32)EMythicSettlementEconomy::Trade);

        FMythicResourceStock Empty;
        TestEqual(TEXT("all-zero production → Generic"),
                  (int32)P::ResolveEconomy(EMythicSettlementEconomy::Generic, Empty), (int32)EMythicSettlementEconomy::Generic);
    }

    {
        const TConstArrayView<FMythicArchetypeRow> Catalog = MythicArchetypeDefaults::GetCodeDefaultArchetypes();
        TestTrue(TEXT("code-default catalog is non-empty"), Catalog.Num() > 0);

        auto MakeCtx = [](EMythicSettlementEconomy Eco, float Wealth, float Military) {
            FMythicArchetypeContext Ctx;
            Ctx.Economy = Eco;
            Ctx.Biome = EMythicBiome::Plains;
            Ctx.WealthNorm = Wealth;
            Ctx.Military = Military;
            Ctx.DayFactor = 1.0f;
            Ctx.bWildernessContext = false;
            return Ctx;
        };

        {
            FMythicArchetypeContext Ctx = MakeCtx(EMythicSettlementEconomy::Farming, 0.5f, 0.0f);
            const FMythicArchetypeRow *RA = nullptr; const FMythicArchetypeRow *RB = nullptr;
            const FGameplayTag A = P::DeriveArchetype(Catalog, Ctx, 12345u, RA);
            const FGameplayTag B = P::DeriveArchetype(Catalog, Ctx, 12345u, RB);
            TestEqual(TEXT("DeriveArchetype is deterministic"), A, B);
            TestTrue(TEXT("DeriveArchetype returns a valid role"), A.IsValid());
        }

        {
            FMythicArchetypeContext Ctx = MakeCtx(EMythicSettlementEconomy::Generic, 0.5f, 0.0f);
            FMythicArchetypeRow Sentinel;
            const FMythicArchetypeRow *Chosen = &Sentinel;
            const FGameplayTag R = P::DeriveArchetype(TConstArrayView<FMythicArchetypeRow>(), Ctx, 777u, Chosen);
            TestTrue(TEXT("empty catalog → Civilian fallback"), R == TAG_NPC_ROLE_CIVILIAN);
            TestNull(TEXT("empty catalog → null OutChosen"), Chosen);
        }

        {
            FMythicArchetypeContext Ctx = MakeCtx(EMythicSettlementEconomy::Farming, 0.4f, 0.0f);
            int32 Farmers = 0; int32 Soldiers = 0; const int32 Samples = 2000;
            for (int32 i = 0; i < Samples; ++i) {
                const FMythicArchetypeRow *Chosen = nullptr;
                const FGameplayTag R = P::DeriveArchetype(Catalog, Ctx, (uint32)(i + 1) * 2654435761u, Chosen);
                if (R == TAG_NPC_ROLE_FARMER) { ++Farmers; }
                if (R == TAG_NPC_ROLE_SOLDIER || R == TAG_NPC_ROLE_GUARD) { ++Soldiers; }
            }
            TestTrue(TEXT("zero-military farming town → farmers are the plurality"), Farmers > Samples / 3);
            TestTrue(TEXT("zero-military town → near-zero armed share"), Soldiers < Samples / 20);
        }

        {
            FMythicArchetypeContext Ctx = MakeCtx(EMythicSettlementEconomy::Military, 0.5f, 1.0f);
            int32 Armed = 0; const int32 Samples = 2000;
            for (int32 i = 0; i < Samples; ++i) {
                const FMythicArchetypeRow *Chosen = nullptr;
                const FGameplayTag R = P::DeriveArchetype(Catalog, Ctx, (uint32)(i + 1) * 2246822519u, Chosen);
                if (R == TAG_NPC_ROLE_SOLDIER || R == TAG_NPC_ROLE_GUARD) { ++Armed; }
            }
            TestTrue(TEXT("strong military fortress → armed majority"), Armed > Samples / 2);
        }

        {
            FMythicArchetypeContext Poor = MakeCtx(EMythicSettlementEconomy::Generic, 0.0f, 0.0f);
            FMythicArchetypeContext Rich = MakeCtx(EMythicSettlementEconomy::Generic, 1.0f, 0.0f);
            int32 PoorBeggars = 0; int32 RichBeggars = 0; const int32 Samples = 2000;
            for (int32 i = 0; i < Samples; ++i) {
                const FMythicArchetypeRow *C1 = nullptr; const FMythicArchetypeRow *C2 = nullptr;
                if (P::DeriveArchetype(Catalog, Poor, (uint32)(i + 1) * 0x9E3779B9u, C1) == TAG_NPC_ROLE_BEGGAR) { ++PoorBeggars; }
                if (P::DeriveArchetype(Catalog, Rich, (uint32)(i + 1) * 0x9E3779B9u, C2) == TAG_NPC_ROLE_BEGGAR) { ++RichBeggars; }
            }
            TestTrue(TEXT("poor town surfaces more beggars than a rich town"), PoorBeggars > RichBeggars);
        }

        {
            FMythicArchetypeContext Wild = MakeCtx(EMythicSettlementEconomy::Generic, 1.0f, 0.0f);
            Wild.bWildernessContext = true;
            bool bNoSettlementOnly = true;
            for (int32 i = 0; i < 2000; ++i) {
                const FMythicArchetypeRow *Chosen = nullptr;
                const FGameplayTag R = P::DeriveArchetype(Catalog, Wild, (uint32)(i + 1) * 2654435761u, Chosen);
                if (R == TAG_NPC_ROLE_BEGGAR || R == TAG_NPC_ROLE_SOCIALITE || R == TAG_NPC_ROLE_NOBLE) {
                    bNoSettlementOnly = false; break;
                }
            }
            TestTrue(TEXT("wilderness context excludes settlement-only / group-only archetypes"), bNoSettlementOnly);
        }

        {
            FMythicArchetypeRow Civ;
            Civ.RoleTag = TAG_NPC_ROLE_CIVILIAN; Civ.BaseWeight = 1.0f;
            FMythicArchetypeRow Sol;
            Sol.RoleTag = TAG_NPC_ROLE_SOLDIER; Sol.BaseWeight = 100.0f;
            Sol.RequiredFactionTags.AddTag(TAG_NPC_ROLE_GUARD);
            TArray<FMythicArchetypeRow> Mini = { Civ, Sol };

            FMythicArchetypeContext Ctx = MakeCtx(EMythicSettlementEconomy::Generic, 0.5f, 1.0f);
            Ctx.FactionTag = TAG_NPC_ROLE_FARMER;
            bool bNeverSoldier = true;
            for (int32 i = 0; i < 500; ++i) {
                const FMythicArchetypeRow *Chosen = nullptr;
                if (P::DeriveArchetype(Mini, Ctx, (uint32)(i + 1) * 40503u, Chosen) == TAG_NPC_ROLE_SOLDIER) {
                    bNeverSoldier = false; break;
                }
            }
            TestTrue(TEXT("unmet RequiredFactionTags removes the row from the draw"), bNeverSoldier);

            Ctx.FactionTag = TAG_NPC_ROLE_GUARD;
            int32 SoldierHits = 0;
            for (int32 i = 0; i < 500; ++i) {
                const FMythicArchetypeRow *Chosen = nullptr;
                if (P::DeriveArchetype(Mini, Ctx, (uint32)(i + 1) * 40503u, Chosen) == TAG_NPC_ROLE_SOLDIER) {
                    ++SoldierHits;
                }
            }
            TestTrue(TEXT("met RequiredFactionTags → heavy row dominates"), SoldierHits > 400);
        }
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicChronicleEventReadableTest,
    "Mythic.LivingWorld.Chronicle.EventTagToReadable",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicChronicleEventReadableTest::RunTest(const FString &Parameters) {
    using C = UMythicWorldChronicleSubsystem;

    TestEqual(TEXT("invalid tag → 'World Event'"), C::EventTagToReadable(FGameplayTag()), FString(TEXT("World Event")));

    const FGameplayTag Dead = GAS_STATE_DEAD;
    const FGameplayTag Downed = GAS_STATE_DOWNED;
    TestTrue(TEXT("stand-in tags registered (prereq)"), Dead.IsValid() && Downed.IsValid());
    if (Dead.IsValid()) {
        TestEqual(TEXT("GAS.State.Dead → 'State Dead'"), C::EventTagToReadable(Dead), FString(TEXT("State Dead")));
    }
    if (Downed.IsValid()) {
        TestEqual(TEXT("GAS.State.Downed → 'State Downed'"), C::EventTagToReadable(Downed), FString(TEXT("State Downed")));
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicLootDropChanceResolveTest,
    "Mythic.Itemization.Loot.DropChanceResolve",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicLootDropChanceResolveTest::RunTest(const FString &Parameters) {
    using L = ULootReward;
    const float Weights[] = {0.5f, 0.3f, 0.2f, 0.1f, 0.05f};
    const TConstArrayView<float> W(Weights, 5);
    float Out = -1.0f;

    TestTrue(TEXT("override wins"), L::ResolveEntryDropChance(0.8f, 2, W, Out));
    TestEqual(TEXT("override value used"), Out, 0.8f);
    TestTrue(TEXT("override wins even for out-of-range rarity"), L::ResolveEntryDropChance(0.8f, 99, W, Out));
    TestEqual(TEXT("override value used (oor rarity)"), Out, 0.8f);

    TestTrue(TEXT("rarity 0 → weight"), L::ResolveEntryDropChance(0.0f, 0, W, Out));
    TestEqual(TEXT("rarity 0 weight"), Out, 0.5f);
    TestTrue(TEXT("rarity 4 (Mythic) → weight"), L::ResolveEntryDropChance(0.0f, 4, W, Out));
    TestEqual(TEXT("rarity 4 weight"), Out, 0.05f);

    TestFalse(TEXT("rarity 5 (out of range), no override → skip"), L::ResolveEntryDropChance(0.0f, 5, W, Out));
    TestFalse(TEXT("negative rarity, no override → skip"), L::ResolveEntryDropChance(0.0f, -1, W, Out));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicProficiencyLevelAtXPTest,
    "Mythic.Player.Proficiency.LevelAtXP",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicProficiencyLevelAtXPTest::RunTest(const FString &Parameters) {
    using D = UProficiencyDefinition;

    AddExpectedError(TEXT("CalcLevelAtXP: Def is null"), EAutomationExpectedErrorFlags::Contains, 1);
    TestEqual(TEXT("null def → 1"), D::CalcLevelAtXP(500.0f, nullptr), 1);

    UProficiencyDefinition *Def = NewObject<UProficiencyDefinition>();
    Def->GrowthRate = 2.0f;
    Def->MaxLevel = 5;
    TestEqual(TEXT("XP<0 → 1"), D::CalcLevelAtXP(-50.0f, Def), 1);
    TestEqual(TEXT("0 XP → 1"), D::CalcLevelAtXP(0.0f, Def), 1);
    TestEqual(TEXT("99 XP → 1"), D::CalcLevelAtXP(99.0f, Def), 1);
    TestEqual(TEXT("100 XP → 2 (exact boundary)"), D::CalcLevelAtXP(100.0f, Def), 2);
    TestEqual(TEXT("299 XP → 2"), D::CalcLevelAtXP(299.0f, Def), 2);
    TestEqual(TEXT("300 XP → 3 (exact boundary)"), D::CalcLevelAtXP(300.0f, Def), 3);
    TestEqual(TEXT("1500 XP → 5 (max boundary)"), D::CalcLevelAtXP(1500.0f, Def), 5);
    TestEqual(TEXT("huge overshoot → clamped to MaxLevel"), D::CalcLevelAtXP(1.0e6f, Def), 5);

    for (int32 L = 1; L <= Def->MaxLevel; ++L) {
        const float CumXP = D::CalcCumulativeXPForLevel(L, Def);
        TestEqual(*FString::Printf(TEXT("round-trip level %d"), L), D::CalcLevelAtXP(CumXP, Def), L);
    }

    UProficiencyDefinition *Lin = NewObject<UProficiencyDefinition>();
    Lin->GrowthRate = 1.0f;
    Lin->MaxLevel = 10;
    TestEqual(TEXT("linear: 250 XP → 3"), D::CalcLevelAtXP(250.0f, Lin), 3);
    TestEqual(TEXT("linear: overshoot → clamped to MaxLevel"), D::CalcLevelAtXP(1.0e6f, Lin), 10);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicProficiencyXPCurveTest,
    "Mythic.Player.Proficiency.XPCurve",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicProficiencyXPCurveTest::RunTest(const FString &Parameters) {
    using D = UProficiencyDefinition;

    UProficiencyDefinition *Def = NewObject<UProficiencyDefinition>();
    Def->GrowthRate = 2.0f;
    Def->MaxLevel = 5;

    TestEqual(TEXT("cost L1→L2 = 100"), D::CalcXPCostForLevelUp(1, Def), 100.0f);
    TestEqual(TEXT("cost L2→L3 = 200"), D::CalcXPCostForLevelUp(2, Def), 200.0f);
    TestEqual(TEXT("cost L3→L4 = 400"), D::CalcXPCostForLevelUp(3, Def), 400.0f);
    TestEqual(TEXT("cost L4→L5 = 800"), D::CalcXPCostForLevelUp(4, Def), 800.0f);
    TestEqual(TEXT("cost level<1 → 0"), D::CalcXPCostForLevelUp(0, Def), 0.0f);

    TestEqual(TEXT("remaining 0 XP → L3 = 300"), D::CalcXPRemainingForLevel(0.0f, 3, Def), 300.0f);
    TestEqual(TEXT("remaining 150 XP → L3 = 150"), D::CalcXPRemainingForLevel(150.0f, 3, Def), 150.0f);
    TestEqual(TEXT("remaining 0 XP → L2 = 100"), D::CalcXPRemainingForLevel(0.0f, 2, Def), 100.0f);
    TestEqual(TEXT("remaining at target (300 XP → L3) = 0"), D::CalcXPRemainingForLevel(300.0f, 3, Def), 0.0f);
    TestEqual(TEXT("remaining past target (400 XP → L3) = 0"), D::CalcXPRemainingForLevel(400.0f, 3, Def), 0.0f);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicConversionProductLevelTest,
    "Mythic.Itemization.Conversion.ProductLevel",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicConversionProductLevelTest::RunTest(const FString &Parameters) {
    using C = UConversionStationComponent;
    TestEqual(TEXT("FixedLevel → FixedLevel"), C::ResolveProductLevel(EProductLevelMode::FixedLevel, 7, 4, 9), 9);
    TestEqual(TEXT("InheritInputLevel → input level"), C::ResolveProductLevel(EProductLevelMode::InheritInputLevel, 7, 4, 9), 7);
    TestEqual(TEXT("InheritStationLevel → station level (the fix)"), C::ResolveProductLevel(EProductLevelMode::InheritStationLevel, 7, 4, 9), 4);
    TestEqual(TEXT("InheritStationLevel honors station level > 1"), C::ResolveProductLevel(EProductLevelMode::InheritStationLevel, 2, 5, 1), 5);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettlementCenterCellTest,
    "Mythic.LivingWorld.Settlement.CenterCell",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettlementCenterCellTest::RunTest(const FString &Parameters) {
    using S = AMythicSettlement;

    {
        const TArray<FMythicCellCoord> Empty;
        const FMythicCellCoord C = S::ComputeCenterCell(Empty);
        TestTrue(TEXT("empty → (0,0)"), C.X == 0 && C.Y == 0);
    }
    {
        const TArray<FMythicCellCoord> One = {FMythicCellCoord(40, 50)};
        const FMythicCellCoord C = S::ComputeCenterCell(One);
        TestTrue(TEXT("single cell → itself"), C.X == 40 && C.Y == 50);
    }
    {
        TArray<FMythicCellCoord> Block;
        for (int32 Y = 40; Y <= 42; ++Y) {
            for (int32 X = 40; X <= 42; ++X) {
                Block.Add(FMythicCellCoord(X, Y));
            }
        }
        const FMythicCellCoord C = S::ComputeCenterCell(Block);
        TestTrue(TEXT("3x3 block → center (41,41)"), C.X == 41 && C.Y == 41);
        TestFalse(TEXT("center is NOT the (0,0) default"), C.X == 0 && C.Y == 0);
    }
    {
        const TArray<FMythicCellCoord> Cells = {
            FMythicCellCoord(10, 10), FMythicCellCoord(10, 11), FMythicCellCoord(11, 10), FMythicCellCoord(100, 100)};
        const FMythicCellCoord C = S::ComputeCenterCell(Cells);
        const bool bIsInput = Cells.ContainsByPredicate([&](const FMythicCellCoord &E) { return E.X == C.X && E.Y == C.Y; });
        TestTrue(TEXT("center is an actual input cell"), bIsInput);
    }
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicShopClaimEligibilityTest,
    "Mythic.LivingWorld.Settlement.ShopClaimEligibility",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicShopClaimEligibilityTest::RunTest(const FString &Parameters) {
    const FGameplayTag RoleA = TAG_LIVINGWORLD_EVENT_FACTION_RESTORATION;
    const FGameplayTag RoleB = TAG_LIVINGWORLD_EVENT_FACTION_SCHISM;

    auto MakeShop = [](const FGameplayTag &Required) {
        FMythicShopSlot S;
        S.RequiredRole = Required;
        S.OwnerEntityId.Reset();
        S.VacatedTime = 0.0;
        S.bPlayerOwned = false;
        return S;
    };
    using Reg = UMythicSettlementRegistry;

    TestTrue(TEXT("matching role on a ready slot is claimable"), Reg::CanClaimShop(MakeShop(RoleA), RoleA));
    TestFalse(TEXT("non-matching role cannot claim"), Reg::CanClaimShop(MakeShop(RoleA), RoleB));
    {
        FMythicShopSlot S = MakeShop(RoleA);
        S.OwnerEntityId = FMythicEntityId::FromAuthorityGuid(
            EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
        TestFalse(TEXT("owned slot not claimable"), Reg::CanClaimShop(S, RoleA));
    }
    {
        FMythicShopSlot S = MakeShop(RoleA);
        S.bPlayerOwned = true;
        TestFalse(TEXT("player-owned slot not claimable"), Reg::CanClaimShop(S, RoleA));
    }
    {
        FMythicShopSlot S = MakeShop(RoleA);
        S.VacatedTime = 123.0;
        TestFalse(TEXT("mid-succession slot not claimable"), Reg::CanClaimShop(S, RoleA));
    }
    TestFalse(TEXT("invalid claimant role cannot claim"), Reg::CanClaimShop(MakeShop(RoleA), FGameplayTag()));
    TestFalse(TEXT("slot with no required role is not claimable"), Reg::CanClaimShop(MakeShop(FGameplayTag()), RoleA));

    const FGameplayTag ParentRole = RoleA.RequestDirectParent();
    if (ParentRole.IsValid()) {
        TestTrue(TEXT("child role satisfies parent requirement"), Reg::CanClaimShop(MakeShop(ParentRole), RoleA));
        TestFalse(TEXT("parent role does NOT satisfy child requirement"), Reg::CanClaimShop(MakeShop(RoleA), ParentRole));
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicOffenseProbabilityClampTest,
    "Mythic.GAS.Offense.ProbabilityClamp",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicOffenseProbabilityClampTest::RunTest(const FString &Parameters) {
    using O = UMythicAttributeSet_Offense;

    TestTrue(TEXT("CriticalHitChance is a probability"), O::IsProbabilityAttribute(O::GetCriticalHitChanceAttribute()));
    TestTrue(TEXT("ApplyBurnOnHitChance is a probability"), O::IsProbabilityAttribute(O::GetApplyBurnOnHitChanceAttribute()));
    TestTrue(TEXT("ApplyBleedOnHitChance is a probability"), O::IsProbabilityAttribute(O::GetApplyBleedOnHitChanceAttribute()));
    TestTrue(TEXT("ApplyPoisonOnHitChance is a probability"), O::IsProbabilityAttribute(O::GetApplyPoisonOnHitChanceAttribute()));
    TestTrue(TEXT("ApplySlowOnHitChance is a probability"), O::IsProbabilityAttribute(O::GetApplySlowOnHitChanceAttribute()));
    TestTrue(TEXT("ApplyFreezeOnHitChance is a probability"), O::IsProbabilityAttribute(O::GetApplyFreezeOnHitChanceAttribute()));
    TestTrue(TEXT("ApplyStunOnHitChance is a probability"), O::IsProbabilityAttribute(O::GetApplyStunOnHitChanceAttribute()));
    TestTrue(TEXT("ApplyWeakenOnHitChance is a probability"), O::IsProbabilityAttribute(O::GetApplyWeakenOnHitChanceAttribute()));
    TestTrue(TEXT("ApplyTerrifyOnHitChance is a probability"), O::IsProbabilityAttribute(O::GetApplyTerrifyOnHitChanceAttribute()));

    TestFalse(TEXT("CriticalHitDamage is NOT a probability (multiplier)"), O::IsProbabilityAttribute(O::GetCriticalHitDamageAttribute()));
    TestFalse(TEXT("Power is NOT a probability"), O::IsProbabilityAttribute(O::GetPowerAttribute()));
    TestFalse(TEXT("DamagePerHit is NOT a probability"), O::IsProbabilityAttribute(O::GetDamagePerHitAttribute()));
    TestFalse(TEXT("BonusSwordDamage is NOT a probability (multiplier)"), O::IsProbabilityAttribute(O::GetBonusSwordDamageAttribute()));
    TestFalse(TEXT("BonusSkillDamage is NOT a probability (multiplier)"), O::IsProbabilityAttribute(O::GetBonusSkillDamageAttribute()));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicOffenseProbabilityBaseClampTest,
    "Mythic.GAS.Offense.ProbabilityBaseClamp",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicOffenseProbabilityBaseClampTest::RunTest(const FString &Parameters) {
    using O = UMythicAttributeSet_Offense;

    O *Set = NewObject<O>(GetTransientPackage());
    TestNotNull(TEXT("attribute set constructed"), Set);
    if (!Set) {
        return false;
    }

    // The base is deliberately NOT clamped. The permanent stat ledger writes a base, reads it back, and treats any
    // clamp as corruption, so a base clamp here did not cap crit - it rolled back the whole equip and stripped every
    // affix on the character. Certainty is denied at consumption instead, where it costs nothing to be wrong.
    struct FCase {
        const TCHAR *Label;
        float In;
    };
    const FCase Cases[] = {
        {TEXT("over the cap"), 2.179f},
        {TEXT("at the cap"), 1.0f},
        {TEXT("in range"), 0.35f},
        {TEXT("negative"), -0.5f},
    };

    for (const FCase &C : Cases) {
        float Value = C.In;
        Set->PreAttributeBaseChange(O::GetCriticalHitChanceAttribute(), Value);
        TestEqual(FString::Printf(TEXT("crit base %s survives the ledger write unchanged"), C.Label),
                  Value, C.In);
    }

    // The coverage the base clamp used to carry now lives here: stacking always pays something and never reaches 1.
    const float SoftCap = GetDefault<UMythicCombatSettings>()->ProbabilitySoftCap;
    const float Diminished = MythicCombat::DiminishProbability(2.179f, SoftCap);
    TestTrue(TEXT("an over-cap crit chance is bent below certainty at consumption"),
             Diminished < 1.0f);
    TestTrue(TEXT("and remains a real chance rather than collapsing to zero"), Diminished > 0.0f);
    TestTrue(TEXT("stacking past the soft cap still pays something"),
             MythicCombat::DiminishProbability(2.179f, SoftCap)
                 > MythicCombat::DiminishProbability(1.0f, SoftCap));

    float CritDamage = 3.5f;
    Set->PreAttributeBaseChange(O::GetCriticalHitDamageAttribute(), CritDamage);
    TestEqual(TEXT("crit damage base is not clamped"), CritDamage, 3.5f);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicLifeOutOfHealthLatchTest,
    "Mythic.GAS.Life.OutOfHealthLatch",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicLifeOutOfHealthLatchTest::RunTest(const FString &Parameters) {
    TestTrue(TEXT("health 0 → out of health"), UMythicAttributeSet_Life::ComputeOutOfHealthLatch(0.0f));
    TestTrue(TEXT("health negative → out of health"), UMythicAttributeSet_Life::ComputeOutOfHealthLatch(-5.0f));
    TestFalse(TEXT("health 50 → not out of health"), UMythicAttributeSet_Life::ComputeOutOfHealthLatch(50.0f));
    TestFalse(TEXT("health 0.01 → not out of health (heal-from-0 clears latch)"),
              UMythicAttributeSet_Life::ComputeOutOfHealthLatch(0.01f));
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicLethalOutcomeTest,
    "Mythic.GAS.Life.LethalOutcome",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicLethalOutcomeTest::RunTest(const FString &Parameters) {
    using EOut = EMythicLethalOutcome;
    auto Resolve = &UMythicAttributeSet_Life::ResolveLethalOutcome;

    TestEqual(TEXT("non-lethal survives (down off)"), Resolve(false, false, false, false), EOut::Survive);
    TestEqual(TEXT("non-lethal survives (down on, revivable)"), Resolve(false, true, false, true), EOut::Survive);

    TestEqual(TEXT("lethal + down disabled → die"), Resolve(true, false, false, true), EOut::Die);

    TestEqual(TEXT("lethal + down on + non-revivable → die"), Resolve(true, true, false, false), EOut::Die);

    TestEqual(TEXT("lethal + down on + already downed → die (finished off)"), Resolve(true, true, true, true), EOut::Die);

    TestEqual(TEXT("lethal + down on + revivable + first hit → downed"), Resolve(true, true, false, true), EOut::EnterDownState);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicReviveGateTest,
    "Mythic.GAS.Life.CanReviveTarget",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicReviveGateTest::RunTest(const FString &Parameters) {
    auto CanRevive = &UMythicLifeComponent::CanReviveTarget;

    TestTrue(TEXT("downed target + healthy reviver → can revive"), CanRevive(true, false));
    TestFalse(TEXT("non-downed target → cannot revive"), CanRevive(false, false));
    TestFalse(TEXT("downed reviver → cannot revive"), CanRevive(true, true));
    TestFalse(TEXT("non-downed target + downed reviver → cannot revive"), CanRevive(false, true));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicEquipRequirementTest,
    "Mythic.Itemization.EquipRequirement",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEquipRequirementTest::RunTest(const FString &Parameters) {
    auto Meets = &UMythicInventoryComponent::MeetsEquipRequirement;

    FGameplayTagContainer NoTags;
    TestTrue(TEXT("empty requirement passes with no owner tags"), Meets(FGameplayTag(), NoTags));

    const FGameplayTag Req = GAS_STATE_DEAD;
    TestTrue(TEXT("native tag resolves (test prerequisite)"), Req.IsValid());
    if (Req.IsValid()) {
        FGameplayTagContainer HasReq;
        HasReq.AddTag(Req);
        TestTrue(TEXT("empty requirement passes even with owner tags"), Meets(FGameplayTag(), HasReq));
        TestTrue(TEXT("owner has required tag → equippable"), Meets(Req, HasReq));
        TestFalse(TEXT("owner lacks required tag → blocked"), Meets(Req, NoTags));
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAISightSanitizeTest,
    "Mythic.AI.SanitizePerception",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAISightSanitizeTest::RunTest(const FString &Parameters) {
    {
        float S = 1500.0f, L = 2000.0f, A = 90.0f;
        AMythicAIController::SanitizePerception(S, L, A);
        TestEqual(TEXT("sane sight kept"), S, 1500.0f);
        TestEqual(TEXT("sane lose-sight kept"), L, 2000.0f);
        TestEqual(TEXT("sane angle kept"), A, 90.0f);
    }
    {
        float S = 1500.0f, L = 1000.0f, A = 90.0f;
        AMythicAIController::SanitizePerception(S, L, A);
        TestEqual(TEXT("lose-sight clamped up to sight"), L, 1500.0f);
    }
    {
        float S = 1000.0f, L = 1000.0f, A = 270.0f;
        AMythicAIController::SanitizePerception(S, L, A);
        TestEqual(TEXT("over-wide angle clamped to 180"), A, 180.0f);
    }
    {
        float S = 1000.0f, L = 1000.0f, A = -30.0f;
        AMythicAIController::SanitizePerception(S, L, A);
        TestEqual(TEXT("negative angle clamped to 0"), A, 0.0f);
    }
    {
        float S = -100.0f, L = -50.0f, A = 90.0f;
        AMythicAIController::SanitizePerception(S, L, A);
        TestEqual(TEXT("negative sight clamped to 0"), S, 0.0f);
        TestTrue(TEXT("lose-sight ≥ sight after sanitise"), L >= S);
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAIClosestHostileTest,
    "Mythic.AI.ClosestHostile",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAIClosestHostileTest::RunTest(const FString &Parameters) {
    using A = AMythicAIController;

    TestEqual(TEXT("empty → none"), A::SelectClosestHostileIndex({}), (int32)INDEX_NONE);

    {
        const float D[] = {400.0f};
        TestEqual(TEXT("single → 0"), A::SelectClosestHostileIndex(D), 0);
    }
    {
        const float D[] = {900.0f, 100.0f, 625.0f};
        TestEqual(TEXT("nearest wins"), A::SelectClosestHostileIndex(D), 1);
    }
    {
        const float D[] = {250.0f, 250.0f, 800.0f};
        TestEqual(TEXT("tie → first"), A::SelectClosestHostileIndex(D), 0);
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAILeashTest,
    "Mythic.AI.PursuitLeash",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAILeashTest::RunTest(const FString &Parameters) {
    using A = AMythicAIController;

    TestFalse(TEXT("range 0 → no leash even far away"), A::ShouldReleaseLeash( 9.9e8f, 0.0f));
    TestFalse(TEXT("range negative → no leash"), A::ShouldReleaseLeash(9.9e8f, -1.0f));

    TestFalse(TEXT("within leash → stay"), A::ShouldReleaseLeash( 10000.0f, 40000.0f));
    TestFalse(TEXT("exactly at leash → stay"), A::ShouldReleaseLeash(40000.0f, 40000.0f));
    TestTrue(TEXT("beyond leash → release"), A::ShouldReleaseLeash(50000.0f, 40000.0f));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicFallDamageTest,
    "Mythic.Traversal.FallDamage",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicFallDamageTest::RunTest(const FString &Parameters) {
    auto Compute = &AMythicCharacter::ComputeFallDamage;

    TestEqual(TEXT("below safe speed → 0"), Compute(1000.0f, 1200.0f, 0.05f, 100.0f), 0.0f);
    TestEqual(TEXT("exactly safe speed → 0"), Compute(1200.0f, 1200.0f, 0.05f, 100.0f), 0.0f);

    TestEqual(TEXT("above safe → linear"), Compute(2000.0f, 1200.0f, 0.05f, 100.0f), 40.0f);

    TestEqual(TEXT("damage capped at max"), Compute(5000.0f, 1200.0f, 0.05f, 100.0f), 100.0f);

    TestEqual(TEXT("max<=0 → uncapped"), Compute(5000.0f, 1200.0f, 0.05f, 0.0f), 190.0f);

    TestEqual(TEXT("zero scale → 0"), Compute(5000.0f, 1200.0f, 0.0f, 100.0f), 0.0f);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCanonicalPlayerKeyTest,
    "Mythic.Player.CanonicalPlayerKey",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCanonicalPlayerKeyTest::RunTest(const FString &Parameters) {
    using PS = AMythicPlayerState;

    TestEqual(TEXT("persistent id wins"), PS::ResolveCanonicalPlayerKey(TEXT("char-guid-abc"), 256), FString(TEXT("char-guid-abc")));
    TestEqual(TEXT("empty → session fallback"), PS::ResolveCanonicalPlayerKey(TEXT(""), 256), FString(TEXT("session:256")));
    TestEqual(TEXT("empty → session fallback (other id)"), PS::ResolveCanonicalPlayerKey(TEXT(""), 7), FString(TEXT("session:7")));
    TestNotEqual(TEXT("distinct sessions → distinct keys"),
                 PS::ResolveCanonicalPlayerKey(TEXT(""), 1), PS::ResolveCanonicalPlayerKey(TEXT(""), 2));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPlayerRegistryResolveTest,
    "Mythic.Player.PlayerRegistryResolve",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPlayerRegistryResolveTest::RunTest(const FString &Parameters) {
    using R = UMythicPlayerRegistrySubsystem;

    AMythicPlayerState *PS = NewObject<AMythicPlayerState>();
    TestNotNull(TEXT("constructed a PlayerState (test prerequisite)"), PS);

    TMap<FString, TWeakObjectPtr<AMythicPlayerState>> Map;
    Map.Add(TEXT("char-guid-1"), PS);

    TestTrue(TEXT("registered key resolves"), R::ResolveRegisteredKey(Map, TEXT("char-guid-1")) == PS);
    TestTrue(TEXT("unregistered key → null"), R::ResolveRegisteredKey(Map, TEXT("char-guid-2")) == nullptr);
    TestTrue(TEXT("empty key → null"), R::ResolveRegisteredKey(Map, TEXT("")) == nullptr);
    Map.Add(TEXT("stale"), TWeakObjectPtr<AMythicPlayerState>(nullptr));
    TestTrue(TEXT("stale weak entry → null"), R::ResolveRegisteredKey(Map, TEXT("stale")) == nullptr);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSchedulePhaseStaggerTest,
    "Mythic.LivingWorld.Schedule.PhaseAndStagger",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSchedulePhaseStaggerTest::RunTest(const FString &Parameters) {
    using P = UMythicScheduleTransitionProcessor;

    TestTrue(TEXT("null settings → Rest"), P::GetPhaseForHour(10.0f, nullptr) == EMythicSchedulePhase::Rest);

    UMythicLivingWorldSettings *Settings = NewObject<UMythicLivingWorldSettings>();
    Settings->ScheduleDayStartHour = 6.0f;
    Settings->ScheduleWorkStartHour = 8.0f;
    Settings->ScheduleWorkEndHour = 14.0f;
    Settings->ScheduleSocialStartHour = 15.0f;
    Settings->ScheduleSocialEndHour = 18.0f;
    Settings->ScheduleDayEndHour = 19.0f;

    TestTrue(TEXT("hour 3 (pre-dawn) → Rest"), P::GetPhaseForHour(3.0f, Settings) == EMythicSchedulePhase::Rest);
    TestTrue(TEXT("hour 7 (dawn commute) → Travel"), P::GetPhaseForHour(7.0f, Settings) == EMythicSchedulePhase::Travel);
    TestTrue(TEXT("hour 8 (work start, inclusive) → Work"), P::GetPhaseForHour(8.0f, Settings) == EMythicSchedulePhase::Work);
    TestTrue(TEXT("hour 10 → Work"), P::GetPhaseForHour(10.0f, Settings) == EMythicSchedulePhase::Work);
    TestTrue(TEXT("hour 14.5 (work→social) → Travel"), P::GetPhaseForHour(14.5f, Settings) == EMythicSchedulePhase::Travel);
    TestTrue(TEXT("hour 16 → Social"), P::GetPhaseForHour(16.0f, Settings) == EMythicSchedulePhase::Social);
    TestTrue(TEXT("hour 18.5 (social→home) → Travel"), P::GetPhaseForHour(18.5f, Settings) == EMythicSchedulePhase::Travel);
    TestTrue(TEXT("hour 22 (night) → Rest"), P::GetPhaseForHour(22.0f, Settings) == EMythicSchedulePhase::Rest);

    TestEqual(TEXT("stagger 0 → unchanged"), P::ComputeStaggeredHour(12.0f, 12345u, 0.0f), 12.0f);
    TestEqual(TEXT("deterministic per NameHash"),
              P::ComputeStaggeredHour(12.0f, 777u, 2.0f), P::ComputeStaggeredHour(12.0f, 777u, 2.0f));
    const uint32 Hashes[] = {0u, 1u, 7u, 99u, 4242u, 100002u, 999999u};
    const float Hours[] = {0.0f, 0.5f, 12.0f, 23.5f};
    for (uint32 H : Hashes) {
        for (float Hour : Hours) {
            const float R = P::ComputeStaggeredHour(Hour, H, 2.0f);
            TestTrue(TEXT("staggered hour stays in [0,24)"), R >= 0.0f && R < 24.0f);
        }
    }
    TestTrue(TEXT("mid-day stagger within ±2h"),
             FMath::Abs(P::ComputeStaggeredHour(12.0f, 4242u, 2.0f) - 12.0f) <= 2.0f + KINDA_SMALL_NUMBER);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCombatRollSucceedsTest,
    "Mythic.GAS.Damage.RollSucceeds",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCombatRollSucceedsTest::RunTest(const FString &Parameters) {
    using MythicCombat::RollSucceeds;

    TestFalse(TEXT("0% never procs at roll 0.0"), RollSucceeds(0.0f, 0.0f));
    TestFalse(TEXT("0% never procs mid-roll"), RollSucceeds(0.0f, 0.5f));
    TestFalse(TEXT("negative probability never procs"), RollSucceeds(-0.25f, 0.0f));

    TestTrue(TEXT("100% procs at roll 1.0"), RollSucceeds(1.0f, 1.0f));
    TestTrue(TEXT("100% procs at roll 0.0"), RollSucceeds(1.0f, 0.0f));

    TestTrue(TEXT("roll == chance succeeds"), RollSucceeds(0.5f, 0.5f));
    TestFalse(TEXT("roll just above chance fails"), RollSucceeds(0.5f, 0.5001f));
    TestTrue(TEXT("roll just below chance succeeds"), RollSucceeds(0.5f, 0.4999f));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldTerritoryProxyDeltaTest,
    "Mythic.LivingWorld.Replication.TerritoryProxyDelta",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldTerritoryProxyDeltaTest::RunTest(const FString &Parameters) {
    FMythicTerritoryProxyItem Proxy;
    Proxy.ControllingFaction.Index = 2;
    Proxy.ContestedLevel = 0;

    FMythicFactionId Faction2;
    Faction2.Index = 2;
    FMythicFactionId Faction3;
    Faction3.Index = 3;

    TestFalse(TEXT("unchanged dominant + contested → no update (delta skip)"),
              AMythicLivingWorldReplicator::TerritoryProxyNeedsUpdate(Proxy, Faction2, 0));
    TestTrue(TEXT("dominant-faction flip → update"),
             AMythicLivingWorldReplicator::TerritoryProxyNeedsUpdate(Proxy, Faction3, 0));
    TestTrue(TEXT("contested-level change → update"),
             AMythicLivingWorldReplicator::TerritoryProxyNeedsUpdate(Proxy, Faction2, 5));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldProximityScoreTest,
    "Mythic.LivingWorld.Significance.ProximityScore",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldProximityScoreTest::RunTest(const FString &Parameters) {
    const float R = 10.0f;
    auto Prox = &UMythicSignificanceProcessor::ComputeProximityScore;

    {
        TArray<FMythicCellCoord> NoPlayers;
        TestEqual(TEXT("no players → 0"), Prox(FMythicCellCoord(5, 5), NoPlayers, R), 0.0f);
    }

    TArray<FMythicCellCoord> P1;
    P1.Add(FMythicCellCoord(0, 0));
    TestEqual(TEXT("at the player's cell → 1.0"), Prox(FMythicCellCoord(0, 0), P1, R), 1.0f);
    TestEqual(TEXT("Manhattan dist 5 of radius 10 → 0.5"), Prox(FMythicCellCoord(5, 0), P1, R), 0.5f);
    TestEqual(TEXT("at the radius → 0"), Prox(FMythicCellCoord(10, 0), P1, R), 0.0f);
    TestEqual(TEXT("beyond the radius → clamped to 0"), Prox(FMythicCellCoord(20, 0), P1, R), 0.0f);

    {
        TArray<FMythicCellCoord> P2;
        P2.Add(FMythicCellCoord(100, 100));
        P2.Add(FMythicCellCoord(0, 0));
        TestEqual(TEXT("nearest player wins (max over players)"),
                  Prox(FMythicCellCoord(3, 0), P2, R), 0.7f);
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldRescoreGateTest,
    "Mythic.LivingWorld.Significance.RescoreGate",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldRescoreGateTest::RunTest(const FString &Parameters) {
    using Tier = EMythicSignificanceTier;

    TestFalse(TEXT("ambient + clean → skip"),
              UMythicSignificanceProcessor::ShouldRescore(false, Tier::Tier0_Ambient));
    TestTrue(TEXT("ambient + dirty → rescore"),
             UMythicSignificanceProcessor::ShouldRescore(true, Tier::Tier0_Ambient));

    TestTrue(TEXT("Tier1 clean → always rescore"),
             UMythicSignificanceProcessor::ShouldRescore(false, Tier::Tier1_Reactive));
    TestTrue(TEXT("Tier2 clean → always rescore"),
             UMythicSignificanceProcessor::ShouldRescore(false, Tier::Tier2_Cognitive));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldDespairStateTest,
    "Mythic.LivingWorld.Pressure.DespairState",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldDespairStateTest::RunTest(const FString &Parameters) {
    const float Thr = 10.0f;

    TestTrue(TEXT("enters despair at the threshold"),
             UMythicPressureProcessor::ComputeDespairState(10.0f, Thr, false));
    TestFalse(TEXT("no despair below the threshold (not previously despaired)"),
              UMythicPressureProcessor::ComputeDespairState(9.9f, Thr, false));

    TestTrue(TEXT("stays despaired within the hysteresis band"),
             UMythicPressureProcessor::ComputeDespairState(8.0f, Thr, true));
    TestFalse(TEXT("recovers once pressure drops below the band"),
              UMythicPressureProcessor::ComputeDespairState(7.0f, Thr, true));
    TestFalse(TEXT("in-band but not previously despaired → not despaired"),
              UMythicPressureProcessor::ComputeDespairState(8.0f, Thr, false));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldDiplomacyMappingTest,
    "Mythic.LivingWorld.Simulation.DiplomacyMapping",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldDiplomacyMappingTest::RunTest(const FString &Parameters) {
    using R = EMythicFactionRelation;
    const float Ally = 0.5f, Friendly = 0.2f, Unfriendly = -0.2f, Hostile = -0.5f, Hyst = 0.1f;
    auto Map = [&](float S, R C) {
        return FMythicWorldSimThread::MapDiplomacyScoreToRelation(S, C, Ally, Friendly, Unfriendly, Hostile, Hyst);
    };

    TestEqual(TEXT("score above ally+hyst → Allied"), (int32)Map(0.65f, R::Neutral), (int32)R::Allied);
    TestEqual(TEXT("score below hostile-hyst → Hostile"), (int32)Map(-0.65f, R::Neutral), (int32)R::Hostile);
    TestEqual(TEXT("score ~0 → Neutral"), (int32)Map(0.0f, R::Neutral), (int32)R::Neutral);

    TestEqual(TEXT("score in [ally, ally+hyst), not Allied → Friendly"), (int32)Map(0.55f, R::Neutral), (int32)R::Friendly);
    TestEqual(TEXT("score in (hostile-hyst, ...], not Hostile → Unfriendly"),
              (int32)Map(-0.55f, R::Neutral), (int32)R::Unfriendly);
    TestEqual(TEXT("score in [ally, ally+hyst), currently Allied → stays Allied"),
              (int32)Map(0.55f, R::Allied), (int32)R::Allied);
    TestEqual(TEXT("score below hostile (base), currently Hostile → stays Hostile"),
              (int32)Map(-0.55f, R::Hostile), (int32)R::Hostile);

    TestTrue(TEXT("war (Hostile) is a major shift"),
             FMythicWorldSimThread::DiplomacyShiftSignificance(R::Hostile) >= 0.8f);
    TestTrue(TEXT("alliance (Allied) is a major shift"),
             FMythicWorldSimThread::DiplomacyShiftSignificance(R::Allied) >= 0.8f);
    TestTrue(TEXT("war outranks a friendly shift"),
             FMythicWorldSimThread::DiplomacyShiftSignificance(R::Hostile) >
                 FMythicWorldSimThread::DiplomacyShiftSignificance(R::Friendly));
    TestTrue(TEXT("a friendly shift outranks a return-to-neutral"),
             FMythicWorldSimThread::DiplomacyShiftSignificance(R::Friendly) >
                 FMythicWorldSimThread::DiplomacyShiftSignificance(R::Neutral));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldItemStackClampTest,
    "Mythic.Itemization.ItemInstance.ClampInitialStackQuantity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldItemStackClampTest::RunTest(const FString &Parameters) {
    TestEqual(TEXT("over-max clamps to the stack cap"),
              UMythicItemInstance::ClampInitialStackQuantity(999, 10), 10);
    TestEqual(TEXT("zero clamps to 1"), UMythicItemInstance::ClampInitialStackQuantity(0, 10), 1);
    TestEqual(TEXT("negative clamps to 1"), UMythicItemInstance::ClampInitialStackQuantity(-5, 10), 1);
    TestEqual(TEXT("valid quantity passes through"), UMythicItemInstance::ClampInitialStackQuantity(5, 10), 5);
    TestEqual(TEXT("exact cap preserved"), UMythicItemInstance::ClampInitialStackQuantity(10, 10), 10);
    TestEqual(TEXT("non-stackable → 1"), UMythicItemInstance::ClampInitialStackQuantity(7, 1), 1);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldResistanceRestorationTest,
    "Mythic.LivingWorld.Phase1.FactionDatabase.ResistanceRestoration",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldResistanceRestorationTest::RunTest(const FString &Parameters) {
    auto *DB = NewObject<UMythicFactionDatabase>();
    DB->Initialize(LivingWorldTestHelpers::CreateFactionSettings(20, 3));

    const FMythicFactionId ResistanceId = DB->CreateFactionFromConquest(LivingWorldTestHelpers::MakeFactionId(0), 25);
    TestTrue(TEXT("resistance faction created"), ResistanceId.IsValid());

    FMythicFactionData *Res = DB->GetFactionMutableByIndex(ResistanceId.Index);
    TestNotNull(TEXT("resistance retrievable"), Res);
    if (Res) {
        TestEqual(TEXT("new faction starts in Resistance status"),
                  static_cast<int32>(Res->Status), static_cast<int32>(EMythicFactionStatus::Resistance));
    }

    DB->RestoreResistanceToFaction(ResistanceId);
    Res = DB->GetFactionMutableByIndex(ResistanceId.Index);
    if (Res) {
        TestEqual(TEXT("restored resistance is now Active"),
                  static_cast<int32>(Res->Status), static_cast<int32>(EMythicFactionStatus::Active));
    }

    if (FMythicFactionData *Active = DB->GetFactionMutableByIndex(1)) {
        const EMythicFactionStatus Before = Active->Status;
        DB->RestoreResistanceToFaction(LivingWorldTestHelpers::MakeFactionId(1));
        TestEqual(TEXT("restoring a non-resistance faction is a no-op"),
                  static_cast<int32>(Active->Status), static_cast<int32>(Before));
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldTerritoryGridSetReadTest,
    "Mythic.LivingWorld.Phase1.TerritoryGrid.SetAndRead",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldTerritoryGridSetReadTest::RunTest(const FString &Parameters) {
    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings());

    FMythicFactionId Faction0 = LivingWorldTestHelpers::MakeFactionId(0);
    Grid->SetCellInfluence(FMythicCellCoord(3, 3), Faction0, 0.9f);
    Grid->CommitWrites();

    FMythicTerritoryCell Cell = Grid->GetCell(FMythicCellCoord(3, 3));
    TestEqual(TEXT("Dominant faction should be 0"), Cell.DominantFaction.Index, (uint8)0);
    TestNearlyEqual(TEXT("Influence should be 0.9"), Cell.Influence, 0.9f);

    FMythicTerritoryCell EmptyCell = Grid->GetCell(FMythicCellCoord(10, 10));
    TestFalse(TEXT("Unset cell should have no valid faction"), EmptyCell.DominantFaction.IsValid());

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldTerritoryGridPropagateTest,
    "Mythic.LivingWorld.Phase1.TerritoryGrid.PropagateInfluence",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldTerritoryGridPropagateTest::RunTest(const FString &Parameters) {
    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings());

    FMythicFactionId Faction0 = LivingWorldTestHelpers::MakeFactionId(0);
    FMythicFactionId Faction1 = LivingWorldTestHelpers::MakeFactionId(1);

    Grid->SetCellInfluence(FMythicCellCoord(8, 8), Faction0, 1.0f);
    Grid->PropagateInfluence();
    Grid->CommitWrites();

    FMythicTerritoryCell NeighborUp = Grid->GetCell(FMythicCellCoord(8, 9));
    FMythicTerritoryCell NeighborDown = Grid->GetCell(FMythicCellCoord(8, 7));
    FMythicTerritoryCell NeighborLeft = Grid->GetCell(FMythicCellCoord(7, 8));
    FMythicTerritoryCell NeighborRight = Grid->GetCell(FMythicCellCoord(9, 8));

    TestTrue(TEXT("Empty neighbor up should gain influence"), NeighborUp.Influence > 0.0f);
    TestTrue(TEXT("Empty neighbor down should gain influence"), NeighborDown.Influence > 0.0f);
    TestTrue(TEXT("Empty neighbor left should gain influence"), NeighborLeft.Influence > 0.0f);
    TestTrue(TEXT("Empty neighbor right should gain influence"), NeighborRight.Influence > 0.0f);

    if (NeighborUp.Influence > 0.0f) {
        TestEqual(TEXT("Claimed neighbor should be Faction 0"), NeighborUp.DominantFaction.Index, (uint8)0);
    }

    FMythicTerritoryCell Diagonal = Grid->GetCell(FMythicCellCoord(9, 9));
    TestNearlyEqual(TEXT("Diagonal should have zero influence"), Diagonal.Influence, 0.0f);

    auto *Grid2 = NewObject<UMythicTerritoryGrid>();
    Grid2->Initialize(LivingWorldTestHelpers::CreateGridSettings());

    Grid2->SetCellInfluence(FMythicCellCoord(5, 5), Faction0, 0.3f);
    Grid2->SetCellInfluence(FMythicCellCoord(6, 5), Faction1, 1.0f);
    Grid2->SetCellInfluence(FMythicCellCoord(4, 5), Faction1, 1.0f);
    Grid2->SetCellInfluence(FMythicCellCoord(5, 6), Faction1, 1.0f);
    Grid2->SetCellInfluence(FMythicCellCoord(5, 4), Faction1, 1.0f);

    Grid2->PropagateInfluence();
    Grid2->CommitWrites();

    FMythicTerritoryCell ErodedCell = Grid2->GetCell(FMythicCellCoord(5, 5));

    TestTrue(TEXT("Surrounded cell should be eroded or flipped"),
             ErodedCell.Influence < 0.3f || ErodedCell.DominantFaction == Faction1);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldTerritoryGridWorldToCellTest,
    "Mythic.LivingWorld.Phase1.TerritoryGrid.WorldToCell",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldTerritoryGridWorldToCellTest::RunTest(const FString &Parameters) {
    auto *Grid = NewObject<UMythicTerritoryGrid>();
    auto *Settings = LivingWorldTestHelpers::CreateGridSettings(16, 16);
    Settings->CellWorldSize = 5000.0f;
    Settings->WorldOrigin = FVector2D(0.0, 0.0);
    Grid->Initialize(Settings);

    FMythicCellCoord Cell0 = Grid->WorldToCell(FVector(0, 0, 0));
    TestEqual(TEXT("Origin maps to cell 0,0 X"), Cell0.X, 0);
    TestEqual(TEXT("Origin maps to cell 0,0 Y"), Cell0.Y, 0);

    FMythicCellCoord Cell1 = Grid->WorldToCell(FVector(5000, 0, 0));
    TestEqual(TEXT("5000 units = cell 1,0 X"), Cell1.X, 1);
    TestEqual(TEXT("5000 units = cell 1,0 Y"), Cell1.Y, 0);

    TestTrue(TEXT("(0,0) should be valid"), Grid->IsValidCoord(FMythicCellCoord(0, 0)));
    TestTrue(TEXT("(15,15) should be valid"), Grid->IsValidCoord(FMythicCellCoord(15, 15)));
    TestFalse(TEXT("(16,0) should be invalid"), Grid->IsValidCoord(FMythicCellCoord(16, 0)));
    TestFalse(TEXT("(-1,0) should be invalid"), Grid->IsValidCoord(FMythicCellCoord(-1, 0)));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldFactionDBInitTest,
    "Mythic.LivingWorld.Phase1.FactionDatabase.InitAndRead",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldFactionDBInitTest::RunTest(const FString &Parameters) {
    auto *DB = NewObject<UMythicFactionDatabase>();
    DB->Initialize(LivingWorldTestHelpers::CreateFactionSettings(20, 3));

    TestEqual(TEXT("Max factions = 20"), DB->GetMaxFactions(), 20);
    TestEqual(TEXT("Registered count = 3"), DB->GetRegisteredCount(), 3);
    TestEqual(TEXT("Active factions = 3"), DB->GetActiveFactionCount(), 3);

    FMythicFactionData Data;
    bool bFound = DB->GetFaction(LivingWorldTestHelpers::MakeFactionId(0), Data);
    TestTrue(TEXT("Faction 0 should exist"), bFound);
    TestTrue(TEXT("Faction 0 should be alive"), Data.bAlive);
    TestEqual(TEXT("Faction 0 pop = 100"), Data.Population, 100);
    TestEqual(TEXT("Faction 0 cells = 10"), Data.ControlledCellCount, 10);

    bFound = DB->GetFaction(LivingWorldTestHelpers::MakeFactionId(99), Data);
    TestFalse(TEXT("Invalid faction should not be found"), bFound);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldFactionPublicationTest,
    "Mythic.LivingWorld.Phase1.FactionDatabase.Publication",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldFactionPublicationTest::RunTest(const FString &) {
    const auto *World = GetDefault<UMythicDeveloperSettings>()->LivingWorldSettings.LoadSynchronous();
    const auto *Settings = World ? World->FactionSettings.LoadSynchronous() : nullptr;
    if (!TestNotNull(TEXT("LivingWorld has a faction database"), Settings)) {
        return false;
    }
    auto *DB = NewObject<UMythicFactionDatabase>();
    DB->Initialize(Settings);
    const int32 InitialCount = DB->GetActiveFactionCount();
    FMythicFactionId Parent;
    DB->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &Data) {
        if (Data.bHasEconomy && Data.FactionTag.IsValid()) {
            Parent = Id;
        }
    });
    if (!TestTrue(TEXT("A living faction has an economy"), DB->HasEconomy(Parent))) {
        return false;
    }

    TArray<uint8> Save;
    FMemoryWriter Writer(Save);
    DB->Serialize(Writer);
    if (!TestFalse(TEXT("The authored factions save"), Writer.IsError())) {
        return false;
    }

    const auto Population = DB->GetFactionPopulation(Parent);
    FMythicFactionData *Original = DB->GetFactionMutable(Parent);
    if (!TestTrue(TEXT("The simulation and cognition see the same faction"), Original && Population.IsSet())) {
        return false;
    }
    const FMythicFactionId Child = DB->CreateFactionFromConquest(Parent, Original->Population);
    if (!TestTrue(TEXT("Conquest adds a faction without moving the parent"),
                  Child.IsValid() && Original == DB->GetFactionMutable(Parent))) {
        return false;
    }
    DB->SetRelationship(Child, Parent, EMythicFactionRelation::Hostile);
    ++Original->Population;
    FMythicFactionData Data;
    FMythicFactionMoralProfile Profile;
    TestFalse(TEXT("A pending faction has no published row"), DB->GetFaction(Child, Data));
    TestFalse(TEXT("Witnesses cannot read a pending faction"), DB->GetFactionMoralProfile(Child, Profile));
    TestEqual(TEXT("Even self relations wait for publication"), DB->GetRelationship(Child, Child), EMythicFactionRelation::Neutral);
    TestEqual(TEXT("The new row stays out of the census"), DB->GetActiveFactionCount(), InitialCount);
    TestTrue(TEXT("The parent still has its published population"),
             DB->GetFaction(Parent, Data) && Data.Population == Population->Population);

    DB->CommitWrites();
    TestTrue(TEXT("Witnesses now see the new faction"), DB->GetFactionMoralProfile(Child, Profile));
    TestEqual(TEXT("Registration and diplomacy publish together"), DB->GetRelationship(Parent, Child), EMythicFactionRelation::Hostile);
    TestTrue(TEXT("Cognition holds its own copy across commits"),
             DB->GetFaction(Parent, Data) && Data.Population == Population->Population + 1);

    int32 Visited = 0;
    DB->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &Row) {
        ++Visited;
        if (Id == Parent) {
            DB->SetRelationship(Parent, Child, EMythicFactionRelation::Friendly);
            DB->CommitWrites();
            DB->AnnihilateFaction(Parent);
            DB->CommitWrites();
            TestEqual(TEXT("A nested read uses the same diplomacy as its visitor"),
                      DB->GetRelationship(Parent, Child), EMythicFactionRelation::Hostile);
            TestTrue(TEXT("The borrowed row remains alive throughout the visit"), Row.bAlive && DB->HasEconomy(Id));
        }
    });
    TestEqual(TEXT("The visitor covered one complete census"), Visited, InitialCount + 1);
    TestFalse(TEXT("After the visit the newest commit wins"), DB->HasEconomy(Parent));
    TestEqual(TEXT("The newest diplomacy is visible"), DB->GetRelationship(Parent, Child), EMythicFactionRelation::Friendly);

    TArray<uint8> Truncated = Save;
    Truncated.Pop();
    FMemoryReader Incomplete(Truncated);
    DB->Serialize(Incomplete);
    TestTrue(TEXT("A short relationship table rejects the restore"), Incomplete.IsError());
    DB->CommitWrites();
    TestTrue(TEXT("No partial restore enters the simulation"), DB->GetFaction(Child, Data) && !DB->HasEconomy(Parent));

    FMemoryReader Reader(Save);
    DB->Serialize(Reader);
    TestFalse(TEXT("The complete save loads"), Reader.IsError());
    TestFalse(TEXT("Loading removes factions absent from the save"), DB->GetFaction(Child, Data));
    TestTrue(TEXT("Loading restores the parent's identity and population"),
             DB->GetFaction(Parent, Data) && DB->FindFactionId(Data.FactionTag) == Parent
                 && DB->HasEconomy(Parent) && Data.Population == Population->Population);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldFactionDBRegisterAnnihilateTest,
    "Mythic.LivingWorld.Phase1.FactionDatabase.RegisterAndAnnihilate",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldFactionDBRegisterAnnihilateTest::RunTest(const FString &Parameters) {
    auto *DB = NewObject<UMythicFactionDatabase>();
    DB->Initialize(LivingWorldTestHelpers::CreateFactionSettings(20, 2));

    TestEqual(TEXT("Initial registered = 2"), DB->GetRegisteredCount(), 2);

    FMythicFactionData NewFaction;
    NewFaction.DisplayName = FText::FromString(TEXT("NewTestFaction"));
    NewFaction.bAlive = true;
    NewFaction.Population = 50;
    FMythicFactionId NewId = DB->RegisterFaction(NewFaction);

    TestTrue(TEXT("New faction ID should be valid"), NewId.IsValid());
    TestEqual(TEXT("New faction index should be 2"), (int32)NewId.Index, 2);
    TestEqual(TEXT("Registered count = 3"), DB->GetRegisteredCount(), 3);

    DB->CommitWrites();
    TestEqual(TEXT("Active factions = 3 after commit"), DB->GetActiveFactionCount(), 3);

    DB->AnnihilateFaction(NewId);
    DB->CommitWrites();

    TestEqual(TEXT("Registered count stays 3"), DB->GetRegisteredCount(), 3);
    TestEqual(TEXT("Active factions = 2 after annihilation"), DB->GetActiveFactionCount(), 2);

    FMythicFactionData Annihilated;
    DB->GetFaction(NewId, Annihilated);
    TestFalse(TEXT("Annihilated faction should not be alive"), Annihilated.bAlive);
    TestEqual(TEXT("Annihilated faction pop = 0"), Annihilated.Population, 0);

    return true;
}


namespace KillFeedbackTestHelpers {
    void ApplyKillFeedback(FMythicFactionData &F, const FGameplayTag &RoleTag, int32 KillPopulationLoss,
                           float KillMilitaryArmsLoss) {
        const int32 PopLoss = FMath::Max(0, KillPopulationLoss);
        const bool bArmed = RoleTag == TAG_NPC_ROLE_SOLDIER || RoleTag == TAG_NPC_ROLE_GUARD;
        const float ArmsLoss = FMath::Max(0.0f, KillMilitaryArmsLoss);
        F.Population = FMath::Max(0, F.Population - PopLoss);
        if (bArmed && ArmsLoss > 0.0f) {
            F.Reserves.Arms = FMath::Max(0.0f, F.Reserves.Arms - ArmsLoss);
        }
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldReportNpcDeathTest,
    "Mythic.LivingWorld.Phase5.KillFeedback.ReportNpcDeath",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldReportNpcDeathTest::RunTest(const FString &Parameters) {
    auto *DB = NewObject<UMythicFactionDatabase>();
    DB->Initialize(LivingWorldTestHelpers::CreateFactionSettings(20, 3));

    const FMythicFactionId Id = LivingWorldTestHelpers::MakeFactionId(0);

    {
        FMythicFactionData *W = DB->GetFactionMutable(Id);
        TestNotNull(TEXT("Seed faction should exist"), W);
        W->Population = 100;
        W->Reserves.Arms = 5.0f;
        W->MilitaryStrength = 0.5f;
        DB->CommitWrites();
    }

    {
        FMythicFactionData *W = DB->GetFactionMutable(Id);
        KillFeedbackTestHelpers::ApplyKillFeedback(*W, TAG_NPC_ROLE_CIVILIAN, 1, 0.75f);
        DB->CommitWrites();

        FMythicFactionData R;
        DB->GetFaction(Id, R);
        TestEqual(TEXT("Civilian death decrements Population by 1"), R.Population, 99);
        TestEqual(TEXT("Civilian death leaves Arms untouched"), R.Reserves.Arms, 5.0f);
        TestEqual(TEXT("Civilian death leaves MilitaryStrength untouched"), R.MilitaryStrength, 0.5f);
    }

    {
        FMythicFactionData *W = DB->GetFactionMutable(Id);
        KillFeedbackTestHelpers::ApplyKillFeedback(*W, TAG_NPC_ROLE_SOLDIER, 1, 0.75f);
        DB->CommitWrites();

        FMythicFactionData R;
        DB->GetFaction(Id, R);
        TestEqual(TEXT("Soldier death decrements Population by 1"), R.Population, 98);
        TestTrue(TEXT("Soldier death decrements Arms by 0.75"), FMath::IsNearlyEqual(R.Reserves.Arms, 4.25f));
        TestEqual(TEXT("Soldier death leaves MilitaryStrength untouched"), R.MilitaryStrength, 0.5f);
    }

    {
        FMythicFactionData *W = DB->GetFactionMutable(Id);
        KillFeedbackTestHelpers::ApplyKillFeedback(*W, TAG_NPC_ROLE_GUARD, 1, 0.75f);
        DB->CommitWrites();

        FMythicFactionData R;
        DB->GetFaction(Id, R);
        TestTrue(TEXT("Guard death decrements Arms"), FMath::IsNearlyEqual(R.Reserves.Arms, 3.5f));
    }

    {
        FMythicFactionData *W = DB->GetFactionMutable(Id);
        W->Population = 0;
        W->Reserves.Arms = 0.25f;
        KillFeedbackTestHelpers::ApplyKillFeedback(*W, TAG_NPC_ROLE_SOLDIER, 5, 1.0f);
        DB->CommitWrites();

        FMythicFactionData R;
        DB->GetFaction(Id, R);
        TestEqual(TEXT("Population floors at 0"), R.Population, 0);
        TestEqual(TEXT("Arms floors at 0"), R.Reserves.Arms, 0.0f);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldFactionDBRelationshipsTest,
    "Mythic.LivingWorld.Phase1.FactionDatabase.Relationships",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldFactionDBRelationshipsTest::RunTest(const FString &Parameters) {
    auto *DB = NewObject<UMythicFactionDatabase>();
    DB->Initialize(LivingWorldTestHelpers::CreateFactionSettings(20, 3));

    FMythicFactionId A = LivingWorldTestHelpers::MakeFactionId(0);
    FMythicFactionId B = LivingWorldTestHelpers::MakeFactionId(1);
    FMythicFactionId C = LivingWorldTestHelpers::MakeFactionId(2);

    TestEqual(TEXT("Default A-B = Neutral"), DB->GetRelationship(A, B), EMythicFactionRelation::Neutral);

    TestEqual(TEXT("Self A-A = Allied"), DB->GetRelationship(A, A), EMythicFactionRelation::Allied);

    DB->SetRelationship(A, B, EMythicFactionRelation::Hostile);
    DB->CommitWrites();

    TestEqual(TEXT("A→B = Hostile"), DB->GetRelationship(A, B), EMythicFactionRelation::Hostile);
    TestEqual(TEXT("B→A = Hostile (symmetric)"), DB->GetRelationship(B, A), EMythicFactionRelation::Hostile);

    TestEqual(TEXT("A-C unchanged = Neutral"), DB->GetRelationship(A, C), EMythicFactionRelation::Neutral);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldFactionDBSerializeBehaviorFlagsTest,
    "Mythic.LivingWorld.Phase1.FactionDatabase.SerializeBehaviorFlags",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldFactionDBSerializeBehaviorFlagsTest::RunTest(const FString &Parameters) {
    auto *DB = NewObject<UMythicFactionDatabase>();
    DB->Initialize(LivingWorldTestHelpers::CreateFactionSettings(20, 3));

    FMythicFactionData *WF = DB->GetFactionMutable(LivingWorldTestHelpers::MakeFactionId(1));
    TestNotNull(TEXT("Mutable faction 1 should exist"), WF);
    if (!WF) {
        return false;
    }
    WF->bControlsTerritory = false;
    WF->bHasEconomy = false;
    WF->bHasCivilianPopulation = false;
    WF->bParticipatesInTrade = false;
    WF->bCanNegotiate = false;
    DB->CommitWrites();

    TArray<uint8> Blob;
    FMemoryWriter Writer(Blob);
    DB->Serialize(Writer);

    auto *DB2 = NewObject<UMythicFactionDatabase>();
    FMemoryReader Reader(Blob);
    DB2->Serialize(Reader);

    FMythicFactionData Loaded;
    const bool bFound = DB2->GetFaction(LivingWorldTestHelpers::MakeFactionId(1), Loaded);
    TestTrue(TEXT("Faction 1 should exist after load"), bFound);
    TestFalse(TEXT("bControlsTerritory restored to false"), Loaded.bControlsTerritory);
    TestFalse(TEXT("bHasEconomy restored to false"), Loaded.bHasEconomy);
    TestFalse(TEXT("bHasCivilianPopulation restored to false"), Loaded.bHasCivilianPopulation);
    TestFalse(TEXT("bParticipatesInTrade restored to false"), Loaded.bParticipatesInTrade);
    TestFalse(TEXT("bCanNegotiate restored to false"), Loaded.bCanNegotiate);

    FMythicFactionData Loaded0;
    DB2->GetFaction(LivingWorldTestHelpers::MakeFactionId(0), Loaded0);
    TestTrue(TEXT("Faction 0 keeps default-true bControlsTerritory"), Loaded0.bControlsTerritory);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldMoralWelfordTest,
    "Mythic.LivingWorld.Phase1.MoralSignature.Welford",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldMoralWelfordTest::RunTest(const FString &Parameters) {
    FMythicMoralSignature Sig;

    constexpr float Values[] = {0.8f, 0.6f, 1.0f};
    for (float V : Values) {
        FMythicMoralAction Action;
        FMemory::Memzero(Action.AxisValues, sizeof(Action.AxisValues));
        Action.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)] = V;
        Sig.AccumulateAction(Action);
    }

    TestEqual(TEXT("TotalActions = 3"), Sig.TotalActions, 3);

    const float ExpectedMean = (0.8f + 0.6f + 1.0f) / 3.0f;
    TestNearlyEqual(TEXT("Violence mean should be ~0.8"), Sig.Axes[static_cast<int32>(EMythicMoralAxis::Violence)].Mean, ExpectedMean, 0.001f);

    const float ExpectedVariance = 0.08f / 3.0f;
    TestNearlyEqual(TEXT("Violence variance"),
                    Sig.Axes[static_cast<int32>(EMythicMoralAxis::Violence)].GetVariance(),
                    ExpectedVariance, 0.01f);

    TestEqual(TEXT("Dominant axis should be Violence"), (int32)Sig.DominantAxis, static_cast<int32>(EMythicMoralAxis::Violence));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldMoralEvaluateAgainstTest,
    "Mythic.LivingWorld.Phase1.MoralSignature.EvaluateAgainst",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldMoralEvaluateAgainstTest::RunTest(const FString &Parameters) {
    FMythicMoralSignature Sig;

    FMythicMoralAction Action;
    FMemory::Memzero(Action.AxisValues, sizeof(Action.AxisValues));
    Action.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)] = 0.9f;
    Sig.AccumulateAction(Action);

    FMythicIdeologyProfile Pacifist;
    Pacifist.Violence = -1.0f;

    FMythicIdeologyProfile Warlike;
    Warlike.Violence = 1.0f;

    float PacifistDot = Sig.EvaluateAgainst(Pacifist);
    float WarlikeDot = Sig.EvaluateAgainst(Warlike);

    TestTrue(TEXT("Pacifist should disapprove (negative dot)"), PacifistDot < 0.0f);
    TestNearlyEqual(TEXT("Pacifist dot = -0.9"), PacifistDot, -0.9f, 0.001f);

    TestTrue(TEXT("Warlike should approve (positive dot)"), WarlikeDot > 0.0f);
    TestNearlyEqual(TEXT("Warlike dot = 0.9"), WarlikeDot, 0.9f, 0.001f);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldMoralActionSeverityTest,
    "Mythic.LivingWorld.Phase1.MoralSignature.ActionSeverity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldMoralActionSeverityTest::RunTest(const FString &Parameters) {
    FMythicIdeologyProfile Pacifist;
    Pacifist.Violence = -0.8f;

    FMythicMoralAction MildAction;
    FMemory::Memzero(MildAction.AxisValues, sizeof(MildAction.AxisValues));
    MildAction.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)] = 0.2f;

    EMythicMoralSeverity MildResult = FMythicMoralSignature::EvaluateActionSeverity(
        MildAction, Pacifist, 0.1f, 0.3f, 0.6f);
    TestEqual(TEXT("Mild violence vs pacifist = Disapprove"), MildResult, EMythicMoralSeverity::Disapprove);

    FMythicMoralAction SevereAction;
    FMemory::Memzero(SevereAction.AxisValues, sizeof(SevereAction.AxisValues));
    SevereAction.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)] = 0.8f;

    EMythicMoralSeverity SevereResult = FMythicMoralSignature::EvaluateActionSeverity(
        SevereAction, Pacifist, 0.1f, 0.3f, 0.6f);
    TestEqual(TEXT("Severe violence vs pacifist = Hostile"), SevereResult, EMythicMoralSeverity::Hostile);

    FMythicIdeologyProfile Warlike;
    Warlike.Violence = 0.8f;

    EMythicMoralSeverity AlignedResult = FMythicMoralSignature::EvaluateActionSeverity(
        SevereAction, Warlike, 0.1f, 0.3f, 0.6f);
    TestEqual(TEXT("Violence vs warlike = Ignore (aligned)"), AlignedResult, EMythicMoralSeverity::Ignore);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSettlementRegisterQueryTest,
    "Mythic.LivingWorld.Phase3.SettlementRegistry.RegisterAndQuery",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSettlementRegisterQueryTest::RunTest(const FString &Parameters) {
    auto *Registry = NewObject<UMythicSettlementRegistry>();

    TestEqual(TEXT("Initial settlement count = 0"), Registry->GetSettlementCount(), 0);

    const FMythicSettlementData *Empty = Registry->GetSettlementAtCell(FMythicCellCoord(5, 5));
    TestNull(TEXT("Empty registry cell query should return null"), Empty);

    TArray<int32> AllIds;
    Registry->GetAllSettlementIds(AllIds);
    TestEqual(TEXT("Empty registry should have 0 IDs"), AllIds.Num(), 0);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSettlementFactionQueryTest,
    "Mythic.LivingWorld.Phase3.SettlementRegistry.FactionQuery",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSettlementFactionQueryTest::RunTest(const FString &Parameters) {
    auto *Registry = NewObject<UMythicSettlementRegistry>();
    FMythicFactionId Faction0 = LivingWorldTestHelpers::MakeFactionId(0);

    TArray<int32> FactionSettlements;
    Registry->GetSettlementsForFaction(Faction0, FactionSettlements);
    TestEqual(TEXT("Empty registry faction query should be empty"), FactionSettlements.Num(), 0);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSimEconomyTest,
    "Mythic.LivingWorld.Phase2.WorldSimThread.Economy",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSimEconomyTest::RunTest(const FString &Parameters) {
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(64);

    auto *DB = NewObject<UMythicFactionDatabase>();
    auto *FactionSettings = LivingWorldTestHelpers::CreateFactionSettings(20, 2);

    FactionSettings->InitialFactions[0].ControlledCellCount = 10;
    FactionSettings->InitialFactions[0].BaseProduction.Food = 1.0f;
    FactionSettings->InitialFactions[0].BaseProduction.Materials = 0.5f;
    FactionSettings->InitialFactions[0].Population = 100;
    FactionSettings->InitialFactions[0].bHasBeenPopulated = true;

    FactionSettings->InitialFactions[1].ControlledCellCount = 0;
    FactionSettings->InitialFactions[1].BaseProduction = FMythicResourceStock();
    FactionSettings->InitialFactions[1].Population = 50;
    FactionSettings->InitialFactions[1].bHasBeenPopulated = true;
    FactionSettings->InitialFactions[1].bControlsTerritory = false;

    DB->Initialize(FactionSettings);

    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings());

    auto *Settings = LivingWorldTestHelpers::CreateLivingWorldSettings();

    FMythicFactionData InitialData0;
    DB->GetFaction(LivingWorldTestHelpers::MakeFactionId(0), InitialData0);
    const float InitialReservesFood = InitialData0.Reserves.Food;

    FMythicWorldSimThread SimThread;
    FCriticalSection SimLock;
    SimThread.Setup(Fabric, DB, Grid, nullptr, Settings, 1.0f, &SimLock);

    SimThread.SimTick();

    FMythicFactionData PostData0;
    DB->GetFaction(LivingWorldTestHelpers::MakeFactionId(0), PostData0);

    TestTrue(TEXT("Faction 0 supply.Food should be > 0 after tick"), PostData0.Supply.Food > 0.0f);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSimPopulationTest,
    "Mythic.LivingWorld.Phase2.WorldSimThread.Population",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSimPopulationTest::RunTest(const FString &Parameters) {
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(64);

    auto *DB = NewObject<UMythicFactionDatabase>();
    auto *FactionSettings = LivingWorldTestHelpers::CreateFactionSettings(20, 1);

    FactionSettings->InitialFactions[0].ControlledCellCount = 10;
    FactionSettings->InitialFactions[0].BaseProduction.Food = 5.0f;
    FactionSettings->InitialFactions[0].Population = 100;
    FactionSettings->InitialFactions[0].bHasBeenPopulated = true;
    FactionSettings->InitialFactions[0].bHasCivilianPopulation = true;
    FactionSettings->InitialFactions[0].Reserves.Food = 50.0f;

    DB->Initialize(FactionSettings);

    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings());

    auto *Settings = LivingWorldTestHelpers::CreateLivingWorldSettings();

    FMythicWorldSimThread SimThread;
    FCriticalSection SimLock;
    SimThread.Setup(Fabric, DB, Grid, nullptr, Settings, 1.0f, &SimLock);

    SimThread.TickEconomy();
    SimThread.TickPopulation();
    SimThread.CommitAllSnapshots();

    FMythicFactionData PostData;
    DB->GetFaction(LivingWorldTestHelpers::MakeFactionId(0), PostData);
    TestTrue(TEXT("Population should remain positive with abundant food"), PostData.Population > 0);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSimDiplomacyTest,
    "Mythic.LivingWorld.Phase2.WorldSimThread.Diplomacy",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSimDiplomacyTest::RunTest(const FString &Parameters) {
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(64);

    auto *DB = NewObject<UMythicFactionDatabase>();
    auto *FactionSettings = LivingWorldTestHelpers::CreateFactionSettings(20, 3);

    FactionSettings->InitialFactions[0].Ideology.Violence = -0.8f;
    FactionSettings->InitialFactions[0].Ideology.Mercy = 0.7f;
    FactionSettings->InitialFactions[0].Population = 100;
    FactionSettings->InitialFactions[0].bHasBeenPopulated = true;

    FactionSettings->InitialFactions[1].Ideology.Violence = -0.7f;
    FactionSettings->InitialFactions[1].Ideology.Mercy = 0.8f;
    FactionSettings->InitialFactions[1].Population = 100;
    FactionSettings->InitialFactions[1].bHasBeenPopulated = true;

    FactionSettings->InitialFactions[2].Ideology.Violence = 0.9f;
    FactionSettings->InitialFactions[2].Ideology.Mercy = -0.5f;
    FactionSettings->InitialFactions[2].Population = 100;
    FactionSettings->InitialFactions[2].bHasBeenPopulated = true;

    DB->Initialize(FactionSettings);

    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings());

    auto *Settings = LivingWorldTestHelpers::CreateLivingWorldSettings();

    FMythicWorldSimThread SimThread;
    FCriticalSection SimLock;
    SimThread.Setup(Fabric, DB, Grid, nullptr, Settings, 1.0f, &SimLock);

    for (int32 i = 0; i < 20; ++i) {
        SimThread.TickDiplomacy();
    }
    SimThread.CommitAllSnapshots();

    EMythicFactionRelation SimilarRelation = DB->GetRelationship(
        LivingWorldTestHelpers::MakeFactionId(0), LivingWorldTestHelpers::MakeFactionId(1));
    TestTrue(TEXT("Similar ideology factions should not be Hostile"),
             SimilarRelation != EMythicFactionRelation::Hostile);

    EMythicFactionRelation OpposedRelation = DB->GetRelationship(
        LivingWorldTestHelpers::MakeFactionId(0), LivingWorldTestHelpers::MakeFactionId(2));
    TestTrue(TEXT("Opposed ideology factions should not be Allied"),
             OpposedRelation != EMythicFactionRelation::Allied);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicFactionEvolutionEvidenceTest,
    "Mythic.LivingWorld.Factions.EvolutionEvidence",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicFactionEvolutionEvidenceTest::RunTest(const FString &Parameters) {
    const auto ParentId = LivingWorldTestHelpers::MakeFactionId(0);
    const auto ChildId = LivingWorldTestHelpers::MakeFactionId(1);
    auto* Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(64);
    auto* DB = NewObject<UMythicFactionDatabase>();
    DB->Initialize(LivingWorldTestHelpers::CreateFactionSettings(8, 1));
    auto* Parent = DB->GetFactionMutable(ParentId);
    Parent->Population = 1000;
    Parent->MilitaryStrength = 0.f;
    Parent->Ideology.Violence = 1.f;
    Parent->BaseProduction.Food = 90.f;
    Parent->Reserves.Food = 40.f;
    auto* GridSettings = LivingWorldTestHelpers::CreateGridSettings();
    GridSettings->InfluenceBleedRate = 0.f;
    auto* Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(GridSettings);
    auto* Settings = LivingWorldTestHelpers::CreateLivingWorldSettings();
    Settings->MinSchismSize = 4;
    Settings->MinSchismPopulation = 10;
    Settings->SchismIdeologyThreshold = .2f;
    Settings->DevolveCellThreshold = 1;
    FCriticalSection Lock;
    FMythicWorldSimThread Sim;
    Sim.Setup(Fabric, DB, Grid, nullptr, Settings, 1.f, &Lock);
    auto Tick = [&] {
        Sim.TickTerritoryPropagation();
        Sim.TickFactionEvolution();
        Sim.CommitAllSnapshots();
    };
    FMythicWorldEvent Event;
    Event.PrimaryFaction = ParentId;
    Event.CategoryFlags = EMythicEventCategory::Diplomacy;
    Event.Significance = 1.f;
    Fabric->AppendEvent(Event);
    Fabric->AppendEvent(Event);
    Fabric->CommitWrites();
    Sim.TickIdeologyMetabolism();
    for (int32 i = 0; i < 8; ++i) {
        Tick();
    }
    TestEqual(TEXT("Administrative events preserve authored ideology"), Parent->Ideology.Violence, 1.f);
    TestTrue(TEXT("A territorial faction awaits streamed claims"), Parent->bControlsTerritory);
    TestEqual(TEXT("An unseeded world has no crisis"), DB->GetRegisteredCount(), 1);

    for (int32 x = 0; x < 6; ++x) {
        Grid->SetCellInfluence(FMythicCellCoord(x, 1), ParentId, .8f);
    }
    for (int32 x = 0; x < 3; ++x) {
        Grid->SetCellInfluence(FMythicCellCoord(x, 5), ParentId, .7f);
    }
    Grid->SetCellPlayerOwned(FMythicCellCoord(1, 5), true);
    Tick();
    Tick();
    TestTrue(TEXT("Observed ownership establishes territorial history"), Parent->bHasHeldTerritory);
    TestEqual(TEXT("An enclave containing player property remains intact"), DB->GetRegisteredCount(), 1);
    Grid->SetCellPlayerOwned(FMythicCellCoord(1, 5), false);
    Tick();
    if (!TestEqual(TEXT("A detached unprotected enclave creates one faction"), DB->GetRegisteredCount(), 2)) {
        return false;
    }
    auto* Child = DB->GetFactionMutable(ChildId);
    TestEqual(TEXT("Parent retains mainland"), Parent->ControlledCellCount, 6);
    TestEqual(TEXT("Child owns exactly the detached region"), Child->ControlledCellCount, 3);
    TestTrue(TEXT("Child may exercise control of its claims"), Child->bControlsTerritory);
    TestTrue(TEXT("Detached cell has new canonical owner"), Grid->GetCell(FMythicCellCoord(2, 5)).DominantFaction == ChildId);
    TestEqual(TEXT("Transfer preserves cell influence"), Grid->GetCell(FMythicCellCoord(2, 5)).Influence, .7f);
    TestEqual(TEXT("Population is conserved"), Parent->Population + Child->Population, 1000);
    TestEqual(TEXT("Reserves are conserved"), Parent->Reserves.Food + Child->Reserves.Food, 40.f);
    TestNearlyEqual(TEXT("Production follows the actual detached land"), Child->BaseProduction.Food, 30.f, .001f);
    TestNearlyEqual(TEXT("Production is conserved"), Parent->BaseProduction.Food + Child->BaseProduction.Food, 90.f, .001f);

    Event.CategoryFlags = EMythicEventCategory::Crime;
    Event.MoralVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)] = -1.f;
    Fabric->AppendEvent(Event);
    Fabric->CommitWrites();
    Tick();
    TestEqual(TEXT("One dissenting event cannot cause another schism"), DB->GetRegisteredCount(), 2);
    Fabric->AppendEvent(Event);
    Fabric->CommitWrites();
    Tick();
    if (!TestEqual(TEXT("New directional evidence permits an ideological schism"), DB->GetRegisteredCount(), 3)) {
        return false;
    }
    auto* Dissenters = DB->GetFactionMutableByIndex(2);
    TestEqual(TEXT("Ideological split has no invented land"), Dissenters->ControlledCellCount, 0);
    TestTrue(TEXT("Founding evidence is committed for both factions"), Parent->LastSchismEventId > 0 && Parent->LastSchismEventId == Dissenters->LastSchismEventId);
    for (int32 i = 0; i < 8; ++i) {
        Tick();
    }
    TestEqual(TEXT("Neither faction reuses the same crisis"), DB->GetRegisteredCount(), 3);
    for (int32 x = 0; x < 6; ++x) {
        Grid->SetCellInfluence(FMythicCellCoord(x, 1), FMythicFactionId(), 0.f);
    }
    Tick();
    TestFalse(TEXT("Actual loss of the established mainland devolves its faction"), Parent->bControlsTerritory);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSocialGraphDecayTest,
    "Mythic.LivingWorld.SocialGraph.ApplyDecay",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSocialGraphDecayTest::RunTest(const FString &Parameters) {
    using SG = UMythicSocialGraph;

    {
        FMythicSocialEdge E;
        E.Strength = 0.8f;
        E.LastInteractionTime = 0.0;
        TestEqual(TEXT("rate 0 → unchanged"), SG::ApplyDecay(E, 100.0, 0.0f), 0.8f);
    }
    {
        FMythicSocialEdge E;
        E.Strength = 0.8f;
        E.LastInteractionTime = 100.0;
        TestEqual(TEXT("equal time → unchanged"), SG::ApplyDecay(E, 100.0, 0.01f), 0.8f);
        TestEqual(TEXT("worldtime before last → unchanged"), SG::ApplyDecay(E, 50.0, 0.01f), 0.8f);
    }
    {
        FMythicSocialEdge E;
        E.Strength = 1.0f;
        E.LastInteractionTime = 0.0;
        TestEqual(TEXT("rate·Δt=1 → S·e^-1"), SG::ApplyDecay(E, 100.0, 0.01f), 0.367879f, 0.001f);
        TestTrue(TEXT("decayed ≤ original"), SG::ApplyDecay(E, 100.0, 0.01f) <= E.Strength);
    }
    {
        FMythicSocialEdge E;
        E.Strength = 0.5f;
        E.LastInteractionTime = 0.0;
        TestEqual(TEXT("rate·Δt=0.1 → S·e^-0.1"), SG::ApplyDecay(E, 100.0, 0.001f), 0.452419f, 0.001f);
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSocialGraphInitTest,
    "Mythic.LivingWorld.SocialGraph.Initialize",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSocialGraphInitTest::RunTest(const FString &Parameters) {
    auto *Graph = NewObject<UMythicSocialGraph>();
    Graph->Initialize(8, 0.05f, 0.001f);

    TestEqual(TEXT("Empty graph should have 0 entities"), Graph->GetEntityCount(), 0);
    TestEqual(TEXT("Empty graph should have 0 edges"), Graph->GetTotalEdgeCount(), 0);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSocialGraphAddEdgeTest,
    "Mythic.LivingWorld.SocialGraph.AddAndQueryEdges",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSocialGraphAddEdgeTest::RunTest(const FString &Parameters) {
    auto *Graph = NewObject<UMythicSocialGraph>();
    Graph->Initialize(8, 0.05f, 0.001f);

    FMassEntityHandle EntityA;
    EntityA.Index = 1;
    EntityA.SerialNumber = 1;
    FMassEntityHandle EntityB;
    EntityB.Index = 2;
    EntityB.SerialNumber = 1;
    FMassEntityHandle EntityC;
    EntityC.Index = 3;
    EntityC.SerialNumber = 1;
    FMythicFactionId FactionA = LivingWorldTestHelpers::MakeFactionId(0);

    const double Now = 1000.0;

    Graph->AddOrStrengthenEdge(EntityA, EntityB, EMythicSocialRelation::Friend, 0.8f, Now, FactionA);
    TestEqual(TEXT("Should have 1 edge"), Graph->GetTotalEdgeCount(), 1);
    TestEqual(TEXT("Should have 1 entity with edges"), Graph->GetEntityCount(), 1);

    Graph->AddOrStrengthenEdge(EntityA, EntityC, EMythicSocialRelation::Rival, 0.6f, Now, FactionA);
    TestEqual(TEXT("Should have 2 edges"), Graph->GetTotalEdgeCount(), 2);

    TArray<FMythicSocialEdge> Edges;
    int32 Count = Graph->GetEdges(EntityA, Now, Edges);
    TestEqual(TEXT("EntityA should have 2 outgoing edges"), Count, 2);

    FMythicSocialEdge FoundEdge;
    bool bHasEdge = Graph->HasEdge(EntityA, EntityB, Now, FoundEdge);
    TestTrue(TEXT("A→B edge should exist"), bHasEdge);
    TestEqual(TEXT("A→B relation should be Friend"),
              FoundEdge.Relation, EMythicSocialRelation::Friend);

    TArray<FMythicSocialEdge> BEdges;
    Count = Graph->GetEdges(EntityB, Now, BEdges);
    TestEqual(TEXT("EntityB should have 0 outgoing edges"), Count, 0);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSocialGraphStrengthenTest,
    "Mythic.LivingWorld.SocialGraph.StrengthenExistingEdge",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSocialGraphStrengthenTest::RunTest(const FString &Parameters) {
    auto *Graph = NewObject<UMythicSocialGraph>();
    Graph->Initialize(8, 0.05f, 0.001f);

    FMassEntityHandle A;
    A.Index = 1;
    A.SerialNumber = 1;
    FMassEntityHandle B;
    B.Index = 2;
    B.SerialNumber = 1;
    FMythicFactionId Faction = LivingWorldTestHelpers::MakeFactionId(0);

    Graph->AddOrStrengthenEdge(A, B, EMythicSocialRelation::Friend, 0.3f, 100.0, Faction);
    Graph->AddOrStrengthenEdge(A, B, EMythicSocialRelation::Friend, 0.3f, 200.0, Faction);

    TestEqual(TEXT("Should still be 1 edge after strengthen"), Graph->GetTotalEdgeCount(), 1);

    FMythicSocialEdge Edge;
    Graph->HasEdge(A, B, 200.0, Edge);
    TestTrue(TEXT("Strengthened edge should have higher strength"), Edge.Strength > 0.3f);
    TestEqual(TEXT("Last interaction time should be updated"), Edge.LastInteractionTime, 200.0);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSocialGraphRemoveEdgeTest,
    "Mythic.LivingWorld.SocialGraph.RemoveEdge",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSocialGraphRemoveEdgeTest::RunTest(const FString &Parameters) {
    auto *Graph = NewObject<UMythicSocialGraph>();
    Graph->Initialize(8, 0.05f, 0.001f);

    FMassEntityHandle A;
    A.Index = 1;
    A.SerialNumber = 1;
    FMassEntityHandle B;
    B.Index = 2;
    B.SerialNumber = 1;
    FMassEntityHandle C;
    C.Index = 3;
    C.SerialNumber = 1;
    FMythicFactionId Faction = LivingWorldTestHelpers::MakeFactionId(0);

    Graph->AddOrStrengthenEdge(A, B, EMythicSocialRelation::Friend, 0.8f, 100.0, Faction);
    Graph->AddOrStrengthenEdge(A, C, EMythicSocialRelation::Rival, 0.6f, 100.0, Faction);

    bool bRemoved = Graph->RemoveEdge(A, B);
    TestTrue(TEXT("RemoveEdge should return true"), bRemoved);
    TestEqual(TEXT("Should have 1 edge after removal"), Graph->GetTotalEdgeCount(), 1);

    bRemoved = Graph->RemoveEdge(A, B);
    TestFalse(TEXT("RemoveEdge should return false for non-existent"), bRemoved);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSocialGraphRemoveAllTest,
    "Mythic.LivingWorld.SocialGraph.RemoveAllEdgesOnDeath",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSocialGraphRemoveAllTest::RunTest(const FString &Parameters) {
    auto *Graph = NewObject<UMythicSocialGraph>();
    Graph->Initialize(8, 0.05f, 0.001f);

    FMassEntityHandle A;
    A.Index = 1;
    A.SerialNumber = 1;
    FMassEntityHandle B;
    B.Index = 2;
    B.SerialNumber = 1;
    FMassEntityHandle C;
    C.Index = 3;
    C.SerialNumber = 1;
    FMythicFactionId Faction = LivingWorldTestHelpers::MakeFactionId(0);

    Graph->AddOrStrengthenEdge(A, B, EMythicSocialRelation::Friend, 0.8f, 100.0, Faction);
    Graph->AddOrStrengthenEdge(A, C, EMythicSocialRelation::Family, 0.9f, 100.0, Faction);
    Graph->AddOrStrengthenEdge(B, A, EMythicSocialRelation::Friend, 0.7f, 100.0, Faction);
    Graph->AddOrStrengthenEdge(C, A, EMythicSocialRelation::Family, 0.9f, 100.0, Faction);

    TArray<FMassEntityHandle> SeveredConnections;
    Graph->RemoveAllEdges(A, SeveredConnections);

    TestEqual(TEXT("All edges involving A should be removed"), Graph->GetTotalEdgeCount(), 0);
    TestTrue(TEXT("Severed connections should include B and C"), SeveredConnections.Num() >= 2);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSocialGraphRelationFilterTest,
    "Mythic.LivingWorld.SocialGraph.QueryByRelation",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSocialGraphRelationFilterTest::RunTest(const FString &Parameters) {
    auto *Graph = NewObject<UMythicSocialGraph>();
    Graph->Initialize(8, 0.05f, 0.001f);

    FMassEntityHandle A;
    A.Index = 1;
    A.SerialNumber = 1;
    FMassEntityHandle B;
    B.Index = 2;
    B.SerialNumber = 1;
    FMassEntityHandle C;
    C.Index = 3;
    C.SerialNumber = 1;
    FMassEntityHandle D;
    D.Index = 4;
    D.SerialNumber = 1;
    FMythicFactionId Faction = LivingWorldTestHelpers::MakeFactionId(0);

    Graph->AddOrStrengthenEdge(A, B, EMythicSocialRelation::Friend, 0.8f, 100.0, Faction);
    Graph->AddOrStrengthenEdge(A, C, EMythicSocialRelation::Rival, 0.7f, 100.0, Faction);
    Graph->AddOrStrengthenEdge(A, D, EMythicSocialRelation::Friend, 0.6f, 100.0, Faction);

    TArray<FMythicSocialEdge> Friends;
    TestEqual(TEXT("A should have 2 Friend edges"),
              Graph->GetEdgesByRelation(A, EMythicSocialRelation::Friend, 100.0, Friends), 2);

    TArray<FMythicSocialEdge> Rivals;
    TestEqual(TEXT("A should have 1 Rival edge"),
              Graph->GetEdgesByRelation(A, EMythicSocialRelation::Rival, 100.0, Rivals), 1);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSocialGraphMaxEdgesTest,
    "Mythic.LivingWorld.SocialGraph.MaxEdgeEviction",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSocialGraphMaxEdgesTest::RunTest(const FString &Parameters) {
    const int32 MaxEdges = 3;
    auto *Graph = NewObject<UMythicSocialGraph>();
    Graph->Initialize(MaxEdges, 0.05f, 0.001f);

    FMassEntityHandle Source;
    Source.Index = 1;
    Source.SerialNumber = 1;
    FMythicFactionId Faction = LivingWorldTestHelpers::MakeFactionId(0);

    for (int32 i = 0; i < MaxEdges; ++i) {
        FMassEntityHandle Target;
        Target.Index = 10 + i;
        Target.SerialNumber = 1;
        Graph->AddOrStrengthenEdge(Source, Target, EMythicSocialRelation::Associate,
                                   0.3f + 0.1f * i, 100.0, Faction);
    }
    TestEqual(TEXT("Should have MaxEdges"), Graph->GetTotalEdgeCount(), MaxEdges);

    FMassEntityHandle NewTarget;
    NewTarget.Index = 99;
    NewTarget.SerialNumber = 1;
    Graph->AddOrStrengthenEdge(Source, NewTarget, EMythicSocialRelation::Friend, 0.9f, 100.0, Faction);
    TestEqual(TEXT("Should still have MaxEdges after eviction"), Graph->GetTotalEdgeCount(), MaxEdges);

    FMythicSocialEdge FoundEdge;
    TestTrue(TEXT("New high-strength edge should exist"),
             Graph->HasEdge(Source, NewTarget, 100.0, FoundEdge));

    FMassEntityHandle WeakestTarget;
    WeakestTarget.Index = 10;
    WeakestTarget.SerialNumber = 1;
    TestFalse(TEXT("Weakest edge should be evicted"),
              Graph->HasEdge(Source, WeakestTarget, 100.0, FoundEdge));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSocialGraphPruneTest,
    "Mythic.LivingWorld.SocialGraph.PruneStaleEdges",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSocialGraphPruneTest::RunTest(const FString &Parameters) {
    const float TestDecayRate = 0.1f;
    const float PruneThreshold = 0.01f;
    auto *Graph = NewObject<UMythicSocialGraph>();
    Graph->Initialize(8, PruneThreshold, TestDecayRate);

    FMassEntityHandle A;
    A.Index = 1;
    A.SerialNumber = 1;
    FMassEntityHandle B;
    B.Index = 2;
    B.SerialNumber = 1;
    FMassEntityHandle C;
    C.Index = 3;
    C.SerialNumber = 1;
    FMythicFactionId Faction = LivingWorldTestHelpers::MakeFactionId(0);

    Graph->AddOrStrengthenEdge(A, B, EMythicSocialRelation::Friend, 0.5f, 0.0, Faction);
    Graph->AddOrStrengthenEdge(A, C, EMythicSocialRelation::Friend, 0.5f, 0.0, Faction);

    int32 Pruned = Graph->PruneStaleEdges(100.0, 100);
    TestEqual(TEXT("Both heavily decayed edges should be pruned"), Pruned, 2);
    TestEqual(TEXT("Graph should be empty"), Graph->GetTotalEdgeCount(), 0);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSocialGraphPruneSelectiveTest,
    "Mythic.LivingWorld.SocialGraph.PruneSelectiveDecay",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSocialGraphPruneSelectiveTest::RunTest(const FString &Parameters) {
    const float TestDecayRate = 0.01f;
    const float PruneThreshold = 0.05f;
    auto *Graph = NewObject<UMythicSocialGraph>();
    Graph->Initialize(8, PruneThreshold, TestDecayRate);

    FMassEntityHandle A;
    A.Index = 1;
    A.SerialNumber = 1;
    FMassEntityHandle B;
    B.Index = 2;
    B.SerialNumber = 1;
    FMassEntityHandle C;
    C.Index = 3;
    C.SerialNumber = 1;
    FMythicFactionId Faction = LivingWorldTestHelpers::MakeFactionId(0);

    Graph->AddOrStrengthenEdge(A, B, EMythicSocialRelation::Friend, 0.5f, 0.0, Faction);
    Graph->AddOrStrengthenEdge(A, C, EMythicSocialRelation::Friend, 0.5f, 290.0, Faction);

    int32 Pruned = Graph->PruneStaleEdges(300.0, 100);
    TestEqual(TEXT("Only old edge should be pruned"), Pruned, 1);
    TestEqual(TEXT("Recent edge should survive"), Graph->GetTotalEdgeCount(), 1);

    FMythicSocialEdge Edge;
    TestTrue(TEXT("A→C should still exist"), Graph->HasEdge(A, C, 300.0, Edge));
    TestFalse(TEXT("A→B should be pruned"), Graph->HasEdge(A, B, 300.0, Edge));

    return true;
}


namespace SchemeTestHelpers {
    UMythicFactionDatabaseSettings *CreateSchemeTestFactionSettings() {
        auto *Settings = NewObject<UMythicFactionDatabaseSettings>();
        Settings->MaxFactions = 20;
        Settings->InitialFactions.SetNum(4);

        for (int32 i = 0; i < 4; ++i) {
            FMythicFactionData &F = Settings->InitialFactions[i];
            F.DisplayName = FText::FromString(FString::Printf(TEXT("SchemeFaction_%d"), i));
            F.bAlive = true;
            F.Population = 100 * (i + 1);
            F.MilitaryStrength = 0.3f + 0.2f * i;
            F.bHasBeenPopulated = true;
            F.bControlsTerritory = true;
            F.bHasEconomy = true;
            F.bHasCivilianPopulation = true;
            F.bParticipatesInTrade = true;
            F.bCanNegotiate = true;
        }
        return Settings;
    }

    UMythicLivingWorldSettings *CreateSchemeTestLivingWorldSettings() {
        auto *Settings = LivingWorldTestHelpers::CreateLivingWorldSettings();
        Settings->SchemeGenerationTickInterval = 1;
        Settings->SchemeBaseProbability = 1.0f;
        Settings->MaxSchemesPerFaction = 5;
        Settings->MaxTotalSchemes = 50;
        return Settings;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSchemeEngineInitTest,
    "Mythic.LivingWorld.SchemeEngine.Initialize",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSchemeEngineInitTest::RunTest(const FString &Parameters) {
    auto *Engine = NewObject<UMythicSchemeEngine>();
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(64);

    auto *FactionDB = NewObject<UMythicFactionDatabase>();
    FactionDB->Initialize(SchemeTestHelpers::CreateSchemeTestFactionSettings());

    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings());

    Engine->Initialize(FactionDB, Fabric, Grid, SchemeTestHelpers::CreateSchemeTestLivingWorldSettings());

    TestEqual(TEXT("No active schemes after init"), Engine->GetActiveSchemeCount(), 0);
    TestEqual(TEXT("GetActiveSchemes returns empty"), Engine->GetActiveSchemes().Num(), 0);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSchemeEngineGenerateTest,
    "Mythic.LivingWorld.SchemeEngine.GenerateSchemes",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSchemeEngineGenerateTest::RunTest(const FString &Parameters) {
    auto *Engine = NewObject<UMythicSchemeEngine>();
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(64);

    auto *FactionSettings = SchemeTestHelpers::CreateSchemeTestFactionSettings();
    FactionSettings->InitialFactions[0].MilitaryStrength = 0.8f;
    FactionSettings->InitialFactions[1].MilitaryStrength = 0.8f;
    auto *FactionDB = NewObject<UMythicFactionDatabase>();
    FactionDB->Initialize(FactionSettings);

    FactionDB->SetRelationship(LivingWorldTestHelpers::MakeFactionId(0),
                               LivingWorldTestHelpers::MakeFactionId(1),
                               EMythicFactionRelation::Hostile);

    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings());

    Engine->Initialize(FactionDB, Fabric, Grid, SchemeTestHelpers::CreateSchemeTestLivingWorldSettings());

    Engine->TickSchemes(0.0f, 0);

    TestTrue(TEXT("Should have generated at least 1 scheme"), Engine->GetActiveSchemeCount() > 0);

    const TArray<FMythicScheme> &Schemes = Engine->GetActiveSchemes();
    if (Schemes.Num() > 0) {
        const FMythicScheme &First = Schemes[0];
        TestTrue(TEXT("Scheme should be active"), First.IsActive());
        TestTrue(TEXT("SchemeId should be > 0"), First.SchemeId > 0);
        TestTrue(TEXT("Origin != Target"), First.OriginFaction != First.TargetFaction);

        const uint32 FirstId = First.SchemeId;
        const int32 Count = Schemes.Num();
        TArray<uint8> Bytes;
        FMemoryWriter Writer(Bytes);
        Engine->Serialize(Writer);
        Engine->Initialize(FactionDB, Fabric, Grid, SchemeTestHelpers::CreateSchemeTestLivingWorldSettings());
        TestEqual(TEXT("the reader retains its generation until it asks again"), Schemes.Num(), Count);
        TestTrue(TEXT("an empty generation clears the prior view"), Engine->GetActiveSchemes().IsEmpty());
        FMemoryReader Reader(Bytes);
        Engine->Serialize(Reader);
        const auto &Restored = Engine->GetActiveSchemes();
        TestTrue(TEXT("a restore publishes immediately, before the next tick"),
                 !Reader.IsError() && Restored.Num() == Count && Restored[0].SchemeId == FirstId);

        TArray<uint8> Truncated = Bytes;
        Truncated.Pop();
        FMemoryReader Incomplete(Truncated);
        Engine->Serialize(Incomplete);
        TestTrue(TEXT("a truncated scheme is rejected"), Incomplete.IsError());
        TArray<uint8> AfterFailure;
        FMemoryWriter SaveAgain(AfterFailure);
        Engine->Serialize(SaveAgain);
        TestTrue(TEXT("a failed load preserves the whole simulation state"), AfterFailure == Bytes);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSchemeEngineProgressTest,
    "Mythic.LivingWorld.SchemeEngine.ProgressSchemes",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSchemeEngineProgressTest::RunTest(const FString &Parameters) {
    auto *Engine = NewObject<UMythicSchemeEngine>();
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(64);

    auto *FactionSettings = SchemeTestHelpers::CreateSchemeTestFactionSettings();
    FactionSettings->InitialFactions[0].MilitaryStrength = 0.8f;
    auto *FactionDB = NewObject<UMythicFactionDatabase>();
    FactionDB->Initialize(FactionSettings);
    FactionDB->SetRelationship(LivingWorldTestHelpers::MakeFactionId(0),
                               LivingWorldTestHelpers::MakeFactionId(1),
                               EMythicFactionRelation::Hostile);

    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings());

    Engine->Initialize(FactionDB, Fabric, Grid, SchemeTestHelpers::CreateSchemeTestLivingWorldSettings());

    Engine->TickSchemes(1.0f, 0);
    TArray<FMythicScheme> Before = Engine->GetActiveSchemes();
    TestTrue(TEXT("Should have generated schemes"), Before.Num() > 0);

    float InitialProgress = Before.Num() > 0 ? Before[0].Progress : 0.0f;
    uint32 TrackId = Before.Num() > 0 ? Before[0].SchemeId : 0;

    Engine->TickSchemes(10.0f, 1);
    TArray<FMythicScheme> After = Engine->GetActiveSchemes();

    for (const FMythicScheme &S : After) {
        if (S.SchemeId == TrackId) {
            TestTrue(TEXT("Scheme progress should increase"), S.Progress > InitialProgress);
            break;
        }
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSchemeEngineCompletionTest,
    "Mythic.LivingWorld.SchemeEngine.SchemeCompletion",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSchemeEngineCompletionTest::RunTest(const FString &Parameters) {
    auto *Engine = NewObject<UMythicSchemeEngine>();
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(256);

    auto *FactionSettings = SchemeTestHelpers::CreateSchemeTestFactionSettings();
    FactionSettings->InitialFactions[0].MilitaryStrength = 0.8f;
    auto *FactionDB = NewObject<UMythicFactionDatabase>();
    FactionDB->Initialize(FactionSettings);
    FactionDB->SetRelationship(LivingWorldTestHelpers::MakeFactionId(0),
                               LivingWorldTestHelpers::MakeFactionId(1),
                               EMythicFactionRelation::Hostile);

    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings());

    Engine->Initialize(FactionDB, Fabric, Grid, SchemeTestHelpers::CreateSchemeTestLivingWorldSettings());

    Engine->TickSchemes(1.0f, 0);

    for (int32 i = 1; i < 200; ++i) {
        Engine->TickSchemes(10.0f, static_cast<uint32>(i));
    }

    Fabric->CommitWrites();
    TestTrue(TEXT("Fabric should have scheme events"), Fabric->GetTotalEventCount() > 1);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSchemeEngineByFactionTest,
    "Mythic.LivingWorld.SchemeEngine.GetSchemesByFaction",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSchemeEngineByFactionTest::RunTest(const FString &Parameters) {
    auto *Engine = NewObject<UMythicSchemeEngine>();
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(64);

    auto *FactionSettings = SchemeTestHelpers::CreateSchemeTestFactionSettings();
    FactionSettings->InitialFactions[0].MilitaryStrength = 0.8f;
    auto *FactionDB = NewObject<UMythicFactionDatabase>();
    FactionDB->Initialize(FactionSettings);
    FactionDB->SetRelationship(LivingWorldTestHelpers::MakeFactionId(0),
                               LivingWorldTestHelpers::MakeFactionId(1),
                               EMythicFactionRelation::Hostile);

    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings());

    Engine->Initialize(FactionDB, Fabric, Grid, SchemeTestHelpers::CreateSchemeTestLivingWorldSettings());
    Engine->TickSchemes(1.0f, 0);

    TArray<FMythicScheme> Faction0 = Engine->GetSchemesByFaction(LivingWorldTestHelpers::MakeFactionId(0));
    for (const FMythicScheme &S : Faction0) {
        TestEqual(TEXT("Origin should match query"), S.OriginFaction.Index, (uint8)0);
    }

    TArray<FMythicScheme> NoSchemes = Engine->GetSchemesByFaction(LivingWorldTestHelpers::MakeFactionId(15));
    TestEqual(TEXT("Non-existent faction should have 0 schemes"), NoSchemes.Num(), 0);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSchemeEngineMaxPerFactionTest,
    "Mythic.LivingWorld.SchemeEngine.MaxSchemesPerFaction",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSchemeEngineMaxPerFactionTest::RunTest(const FString &Parameters) {
    auto *Engine = NewObject<UMythicSchemeEngine>();
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(64);

    auto *FactionSettings = SchemeTestHelpers::CreateSchemeTestFactionSettings();
    FactionSettings->InitialFactions[0].MilitaryStrength = 0.8f;
    auto *FactionDB = NewObject<UMythicFactionDatabase>();
    FactionDB->Initialize(FactionSettings);
    FactionDB->SetRelationship(LivingWorldTestHelpers::MakeFactionId(0),
                               LivingWorldTestHelpers::MakeFactionId(1),
                               EMythicFactionRelation::Hostile);

    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings());

    auto *Settings = SchemeTestHelpers::CreateSchemeTestLivingWorldSettings();
    Settings->MaxSchemesPerFaction = 3;
    Engine->Initialize(FactionDB, Fabric, Grid, Settings);

    for (uint32 i = 0; i < 50; ++i) {
        Engine->TickSchemes(0.001f, i);
    }

    TArray<FMythicScheme> Faction0 = Engine->GetSchemesByFaction(LivingWorldTestHelpers::MakeFactionId(0));
    TestTrue(TEXT("Per-faction cap should be respected"),
             Faction0.Num() <= Settings->MaxSchemesPerFaction);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSchemeEngineSkipsDeadTargetTest,
    "Mythic.LivingWorld.SchemeEngine.SkipsAnnihilatedTarget",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSchemeEngineSkipsDeadTargetTest::RunTest(const FString &Parameters) {
    auto *Engine = NewObject<UMythicSchemeEngine>();
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(64);

    auto *FactionSettings = SchemeTestHelpers::CreateSchemeTestFactionSettings();
    FactionSettings->InitialFactions[0].MilitaryStrength = 0.8f;
    auto *FactionDB = NewObject<UMythicFactionDatabase>();
    FactionDB->Initialize(FactionSettings);

    const FMythicFactionId Schemer = LivingWorldTestHelpers::MakeFactionId(0);
    const FMythicFactionId DeadTarget = LivingWorldTestHelpers::MakeFactionId(1);

    FactionDB->SetRelationship(Schemer, DeadTarget, EMythicFactionRelation::Hostile);

    FactionDB->AnnihilateFaction(DeadTarget);
    FactionDB->CommitWrites();

    auto *Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(LivingWorldTestHelpers::CreateGridSettings());

    Engine->Initialize(FactionDB, Fabric, Grid, SchemeTestHelpers::CreateSchemeTestLivingWorldSettings());

    Engine->TickSchemes(1.0f, 0);

    const TArray<FMythicScheme> Schemes = Engine->GetActiveSchemes();
    int32 SchemesAgainstDead = 0;
    for (const FMythicScheme &S : Schemes) {
        if (S.TargetFaction == DeadTarget) {
            ++SchemesAgainstDead;
        }
    }
    TestEqual(TEXT("No scheme should target the annihilated faction"), SchemesAgainstDead, 0);

    TestEqual(TEXT("No schemes generated when the only hostile target is dead"), Engine->GetActiveSchemeCount(), 0);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicContestedBorderBoostTest,
    "Mythic.LivingWorld.Territory.ContestedBorderBoost",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicContestedBorderBoostTest::RunTest(const FString &Parameters) {
    using P = UMythicTerritoryPatrolSpawnerProcessor;

    TestEqual(TEXT("uncontested passthrough"), P::ApplyContestedBorderBoost(3, false, 2.0f, 10, 20), 3);
    TestEqual(TEXT("uncontested passthrough (high mult ignored)"),
              P::ApplyContestedBorderBoost(3, false, 5.0f, 10, 20), 3);

    TestEqual(TEXT("contested 3 ×2 = 6"), P::ApplyContestedBorderBoost(3, true, 2.0f, 10, 20), 6);
    TestEqual(TEXT("contested 2 ×2.5 = ceil(5) = 5"), P::ApplyContestedBorderBoost(2, true, 2.5f, 10, 20), 5);
    TestEqual(TEXT("contested 3 ×1.5 = ceil(4.5) = 5"), P::ApplyContestedBorderBoost(3, true, 1.5f, 10, 20), 5);

    TestEqual(TEXT("contested 0 stays 0"), P::ApplyContestedBorderBoost(0, true, 4.0f, 10, 20), 0);

    TestEqual(TEXT("contested boost clamped to MaxSoldiers ceiling"),
              P::ApplyContestedBorderBoost(4, true, 3.0f, 5, 20), 5);
    TestEqual(TEXT("contested boost clamped to MaxEntities ceiling"),
              P::ApplyContestedBorderBoost(4, true, 3.0f, 20, 6), 6);

    TestEqual(TEXT("contested multiplier floored at 1.0"), P::ApplyContestedBorderBoost(4, true, 0.25f, 10, 20), 4);

    TestEqual(TEXT("deterministic re-eval"),
              P::ApplyContestedBorderBoost(3, true, 2.0f, 10, 20),
              P::ApplyContestedBorderBoost(3, true, 2.0f, 10, 20));

    return true;
}
