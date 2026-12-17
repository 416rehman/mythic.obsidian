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
#include "Mass/Fragments/MythicTravelerFragment.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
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

    const auto CreateNpc = [&](FMythicCellCoord Cell, const UScriptStruct* Post, bool bEncounterOnly) {
        TArray<const UScriptStruct *> Types = {
            FMythicIdentityFragment::StaticStruct(),
            FMythicConditionFragment::StaticStruct(),
            FMythicSignificanceFragment::StaticStruct(),
            FMythicNPCTag::StaticStruct(), Post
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

    const auto CreateFauna = [&](FMythicCellCoord Cell, FMythicKindId KindId, uint64 PackId, float LivestockRadius, const FVector &Anchor) {
        const UScriptStruct *Types[] = {
            FMythicIdentityFragment::StaticStruct(),
            FMythicConditionFragment::StaticStruct(),
            FMythicSignificanceFragment::StaticStruct(),
            FMythicHabitatFragment::StaticStruct(),
            FMythicNPCTag::StaticStruct()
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
        FMythicHabitatFragment &Fauna = Manager.GetFragmentDataChecked<FMythicHabitatFragment>(Entity);
        Fauna.KindId = KindId;
        Fauna.PackId = PackId;
        Fauna.LivestockRadius = LivestockRadius;
        return Entity;
    };

    const FMythicCellCoord NegCell(-4, -3);
    const FMythicCellCoord NearNegCell(-3, -3);
    const FMythicCellCoord FarCell(12, -9);
    const FVector AnchorA(1200.0, -3400.0, 0.0);

    const FMassEntityHandle Npc1 = CreateNpc(NegCell, FMythicTravelerTag::StaticStruct(), false);
    const FMassEntityHandle Npc2 = CreateNpc(NegCell, FMythicSoldierTag::StaticStruct(), false);
    const FMassEntityHandle EncounterNpc = CreateNpc(NegCell, FMythicSoldierTag::StaticStruct(), true);
    const auto& Kinds = MythicNpcSpawner::GetKinds();
    TArray<FMythicKindId> Wild;
    for (const auto& Kind : Kinds.Definitions) {
        if (Kind->Profile.Habitat == EMythicNpcHabitat::Wild) Wild.Add(Kinds.KindRelations.Find(Kind->Profile.KindTag));
    }
    if (!TestTrue(TEXT("The census can mix wild and domestic kinds"), Wild.Num() >= 2 && !Kinds.Domestic.IsEmpty())) return false;
    const auto Domestic = Kinds.KindRelations.Find(Kinds.Domestic[0]->KindTag);
    const FMassEntityHandle Wild1 = CreateFauna(NegCell, Wild[0], 10, 0.0f, FVector::ZeroVector);
    const FMassEntityHandle Wild2 = CreateFauna(NearNegCell, Wild[1], 11, 0.0f, FVector::ZeroVector);
    constexpr uint64 Herd = uint64{1} << 32;
    const FMassEntityHandle Domestic1 = CreateFauna(NegCell, Domestic, Herd, 500.0f, AnchorA);
    const FMassEntityHandle Domestic2 = CreateFauna(FarCell, Domestic, Herd, 500.0f, AnchorA);

    for (FMassEntityHandle E : {Npc1, Npc2, EncounterNpc, Wild1, Wild2, Domestic1, Domestic2}) {
        Census->SyncEntity(Manager, E);
    }

    TestEqual(TEXT("Only the garrison occupies a soldier post"), Census->PatrolAt(NegCell, {}).Soldiers, 1);
    TestEqual(TEXT("A passerby is counted separately"), Census->PatrolAt(NegCell, {}).Passersby, 1);
    const auto MemberId = [&](FMassEntityHandle Entity) {
        return Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
    };
    const auto Roamer = MemberId(Wild1);
    const auto First = MemberId(Domestic1);
    const auto Second = MemberId(Domestic2);
    const auto InPack = [&](const FMythicEntityId &Id, uint64 Expected) {
        const auto *Pack = Census->FindLivePack(Id);
        return Pack && *Pack == Expected;
    };
    TestTrue(TEXT("The census tracks a roaming member"), InPack(Roamer, 10));
    TestTrue(TEXT("Stock from one anchor keeps its group across cells"), InPack(First, Herd) && InPack(Second, Herd));
    TestNull(TEXT("Encounters cannot fill a home"), Census->FindLivePack(MemberId(EncounterNpc)));

    TArray<FMassEntityHandle> Found;
    Census->QueryCellRange(NegCell, 1, Found);
    TestEqual(TEXT("Negative cell radius query returns all 6 nearby live entities"), Found.Num(), 6);
    TestTrue(TEXT("Spatial range query finds negative-cell NPC"), Found.Contains(Npc1));
    TestTrue(TEXT("Spatial range query finds adjacent wild entity"), Found.Contains(Wild2));
    TestFalse(TEXT("Spatial range query excludes distant entity"), Found.Contains(Domestic2));

    Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Npc2).Cell = FarCell;
    Census->NotifyEntityMoved(Npc2, FarCell);
    TestEqual(TEXT("The soldier left the source cell"), Census->PatrolAt(NegCell, {}).Soldiers, 0);
    TestEqual(TEXT("The passerby stayed behind"), Census->PatrolAt(NegCell, {}).Passersby, 1);
    TestEqual(TEXT("The destination counts the soldier"), Census->PatrolAt(FarCell, {}).Soldiers, 1);
    Found.Reset();
    Census->QueryCellRange(NegCell, 1, Found);
    TestFalse(TEXT("Moved entity left source spatial bucket"), Found.Contains(Npc2));
    Found.Reset();
    Census->QueryCellRange(FarCell, 0, Found);
    TestTrue(TEXT("Moved entity entered destination spatial bucket"), Found.Contains(Npc2));

    Manager.AddFragmentToEntity(Npc1, FMythicTravelerFragment::StaticStruct());
    TestEqual(TEXT("A route does not claim a local post"), Census->PatrolAt(NegCell, {}).Passersby, 0);
    Manager.RemoveFragmentFromEntity(Npc1, FMythicTravelerFragment::StaticStruct());
    TestEqual(TEXT("A local traveler can resume its post"), Census->PatrolAt(NegCell, {}).Passersby, 1);
    Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Npc1).Cell = FarCell;
    Census->NotifyEntityMoved(Npc1, FarCell);
    TestEqual(TEXT("Leaving town releases its local post"), Census->PatrolAt(NegCell, {}).Passersby, 0);
    TestEqual(TEXT("Another post can share the soldier's cell"), Census->PatrolAt(FarCell, {}).Passersby, 1);

    Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Wild1).Cell = FarCell;
    Census->NotifyEntityMoved(Wild1, FarCell);
    Census->SyncEntity(Manager, Wild1);
    Found.Reset();
    Census->QueryCellRange(FarCell, 0, Found);
    TestTrue(TEXT("Spatial queries follow a roaming NPC"), Found.Contains(Wild1));
    TestTrue(TEXT("A walk does not trigger a replacement at home"), InPack(Roamer, 10));

    Manager.AddTagToEntity(Wild1, FMythicDeadTag::StaticStruct());
    Manager.AddTagToEntity(Domestic1, FMythicDeadTag::StaticStruct());
    Census->SyncEntity(Manager, Wild1);
    Census->SyncEntity(Manager, Domestic1);
    TestNull(TEXT("A loss frees only the dead member"), Census->FindLivePack(Roamer));
    TestNull(TEXT("The first member left its herd"), Census->FindLivePack(First));
    TestTrue(TEXT("The survivor still owns its place"), InPack(Second, Herd));

    for (FMassEntityHandle E : {Npc1, Npc2, EncounterNpc, Wild1, Wild2, Domestic1, Domestic2}) {
        Manager.DestroyEntity(E);
        Census->RemoveEntity(E);
    }
    TestEqual(TEXT("Tracked entities return to zero after cleanup"), Census->GetTrackedEntityCount(), 0);
    TestNull(TEXT("Removing a projection clears its live group"), Census->FindLivePack(Second));
    TestEqual(TEXT("Retirement releases the post"), Census->PatrolAt(FarCell, {}).Soldiers, 0);
    TestEqual(TEXT("Retirement releases the passerby"), Census->PatrolAt(FarCell, {}).Passersby, 0);
    return true;
}

#endif
