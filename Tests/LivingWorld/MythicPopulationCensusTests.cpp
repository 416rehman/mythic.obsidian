#include "Misc/AutomationTest.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "MassArchetypeTypes.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPopulationCensusIncrementalParityTest,
    "Mythic.LivingWorld.PopulationCensus.IncrementalParity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPopulationCensusIncrementalParityTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };

    UWorld *World = Game->GetWorld();
    auto *Mass = World ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    auto *Census = World ? World->GetSubsystem<UMythicPopulationCensusSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("Mass subsystem"), Mass) || !TestNotNull(TEXT("Population census"), Census)) {
        return false;
    }

    FMassEntityManager &Manager = Mass->GetMutableEntityManager();

    const auto CreateNpc = [&](FMythicCellCoord Cell, bool bEncounterOnly) {
        TArray<const UScriptStruct *> Types = {
            FMythicIdentityFragment::StaticStruct(),
            FMythicConditionFragment::StaticStruct(),
            FMythicSignificanceFragment::StaticStruct(),
            FMythicNPCTag::StaticStruct()
        };
        if (bEncounterOnly) {
            Types.Add(FMythicEncounterEntityTag::StaticStruct());
        }
        FMassArchetypeCompositionDescriptor Desc;
        for (const UScriptStruct *T : Types) {
            Desc.Add(T);
        }
        const auto Creation = Manager.GetOrMakeCreationContext();
        const FMassEntityHandle Entity = Manager.CreateEntity(Manager.CreateArchetype(Desc));
        FMythicIdentityFragment &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        MythicTestIdentity::Edit(Identity).EntityId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
        Identity.Cell = Cell;
        return Entity;
    };

    const auto CreateFauna = [&](FMythicCellCoord Cell, uint8 SpeciesId, uint16 PackId, float LivestockRadius, const FVector &Anchor) {
        const UScriptStruct *Types[] = {
            FMythicIdentityFragment::StaticStruct(),
            FMythicConditionFragment::StaticStruct(),
            FMythicSignificanceFragment::StaticStruct(),
            FMythicCreatureFragment::StaticStruct(),
            FMythicCreatureTag::StaticStruct()
        };
        FMassArchetypeCompositionDescriptor Desc;
        for (const UScriptStruct *T : Types) {
            Desc.Add(T);
        }
        const auto Creation = Manager.GetOrMakeCreationContext();
        const FMassEntityHandle Entity = Manager.CreateEntity(Manager.CreateArchetype(Desc));
        FMythicIdentityFragment &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        MythicTestIdentity::Edit(Identity).EntityId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
        Identity.Cell = Cell;
        Identity.SpawnOverridePos = Anchor;
        FMythicCreatureFragment &Fauna = Manager.GetFragmentDataChecked<FMythicCreatureFragment>(Entity);
        Fauna.SpeciesId = SpeciesId;
        Fauna.PackId = PackId;
        Fauna.LivestockRadius = LivestockRadius;
        return Entity;
    };

    const FMythicCellCoord NegCell(-4, -3);
    const FMythicCellCoord NearNegCell(-3, -3);
    const FMythicCellCoord FarCell(12, -9);
    const FVector AnchorA(1200.0, -3400.0, 0.0);

    const FMassEntityHandle Npc1 = CreateNpc(NegCell, false);
    const FMassEntityHandle Npc2 = CreateNpc(NegCell, false);
    const FMassEntityHandle EncounterNpc = CreateNpc(NegCell, true);
    const FMassEntityHandle Wild1 = CreateFauna(NegCell, 1, 10, 0.0f, FVector::ZeroVector);
    const FMassEntityHandle Wild2 = CreateFauna(NearNegCell, 2, 11, 0.0f, FVector::ZeroVector);
    const FMassEntityHandle Domestic1 = CreateFauna(NegCell, 21, 77, 500.0f, AnchorA);
    const FMassEntityHandle Domestic2 = CreateFauna(FarCell, 21, 77, 500.0f, AnchorA);

    for (FMassEntityHandle E : {Npc1, Npc2, EncounterNpc, Wild1, Wild2, Domestic1, Domestic2}) {
        Census->SyncEntity(Manager, E);
    }

    TestEqual(TEXT("Encounter-tagged NPC is excluded from patrol/group cell count"), Census->GetNpcCountAtCell(NegCell), 2);
    const FMythicWildCellPopulation *NegWild = Census->FindWildCellPopulation(NegCell);
    TestNotNull(TEXT("Wild population tracked in negative cell"), NegWild);
    if (NegWild) {
        TestEqual(TEXT("Wild count at (-4,-3)"), NegWild->Count, 1);
    }
    const FMythicLivestockCount *Stock = Census->FindLivestockCount(AnchorA, 21);
    TestNotNull(TEXT("Domestic stock tracked at anchor"), Stock);
    if (Stock) {
        TestEqual(TEXT("Domestic anchor count"), Stock->Count, 2);
        TestEqual(TEXT("Domestic pack id"), static_cast<int32>(Stock->PackId), 77);
    }
    TestEqual(TEXT("Domestic entity list tracks live domestic entities"), Census->GetDomesticCreatures().Num(), 2);

    TArray<FMassEntityHandle> Found;
    Census->QueryCellRange(NegCell, 1, Found);
    TestEqual(TEXT("Negative cell radius query returns all 6 nearby live entities"), Found.Num(), 6);
    TestTrue(TEXT("Spatial range query finds negative-cell NPC"), Found.Contains(Npc1));
    TestTrue(TEXT("Spatial range query finds adjacent wild entity"), Found.Contains(Wild2));
    TestFalse(TEXT("Spatial range query excludes distant entity"), Found.Contains(Domestic2));

    // Move Npc2 out of NegCell into FarCell and verify incremental cell and spatial grid update.
    Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Npc2).Cell = FarCell;
    Census->NotifyEntityMoved(Npc2, FarCell);
    TestEqual(TEXT("Old cell count decremented after move"), Census->GetNpcCountAtCell(NegCell), 1);
    TestEqual(TEXT("Destination cell count incremented after move"), Census->GetNpcCountAtCell(FarCell), 1);
    Found.Reset();
    Census->QueryCellRange(NegCell, 1, Found);
    TestFalse(TEXT("Moved entity left source spatial bucket"), Found.Contains(Npc2));
    Found.Reset();
    Census->QueryCellRange(FarCell, 0, Found);
    TestTrue(TEXT("Moved entity entered destination spatial bucket"), Found.Contains(Npc2));

    Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Wild1).Cell = FarCell;
    Census->NotifyEntityMoved(Wild1, FarCell);
    Census->SyncEntity(Manager, Wild1);
    Found.Reset();
    Census->QueryCellRange(FarCell, 0, Found);
    TestTrue(TEXT("Spatial queries follow a roaming NPC"), Found.Contains(Wild1));
    NegWild = Census->FindWildCellPopulation(NegCell);
    TestTrue(TEXT("A walk does not trigger a replacement at home"), NegWild && NegWild->Count == 1);
    TestNull(TEXT("A visitor does not consume the destination's spawn allowance"), Census->FindWildCellPopulation(FarCell));

    // Kill Wild1 and Domestic1 via deferred/immediate tag addition and verify observers prune them.
    Manager.AddTagToEntity(Wild1, FMythicDeadTag::StaticStruct());
    Manager.AddTagToEntity(Domestic1, FMythicDeadTag::StaticStruct());
    Census->SyncEntity(Manager, Wild1);
    Census->SyncEntity(Manager, Domestic1);
    TestNull(TEXT("Wild cell removed when last wild entity dies"), Census->FindWildCellPopulation(NegCell));
    Stock = Census->FindLivestockCount(AnchorA, 21);
    TestTrue(TEXT("Domestic count decremented on death"), Stock && Stock->Count == 1);
    TestEqual(TEXT("Domestic list removes dead entity"), Census->GetDomesticCreatures().Num(), 1);

    // Destroy remaining entities and confirm empty census.
    for (FMassEntityHandle E : {Npc1, Npc2, EncounterNpc, Wild1, Wild2, Domestic1, Domestic2}) {
        Manager.DestroyEntity(E);
        Census->RemoveEntity(E);
    }
    TestEqual(TEXT("Tracked entities return to zero after cleanup"), Census->GetTrackedEntityCount(), 0);
    TestEqual(TEXT("Domestic entities return to zero after cleanup"), Census->GetDomesticCreatures().Num(), 0);
    TestEqual(TEXT("Far cell NPC count clears on destroy"), Census->GetNpcCountAtCell(FarCell), 0);
    return true;
}

#endif
