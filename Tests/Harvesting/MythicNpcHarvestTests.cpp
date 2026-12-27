#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/MythicResidentPack.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Itemization/MythicLootSettings.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntityManager.h"
#include "Resources/MythicResourceISM.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Interaction/MythicActionStudy.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "TimerManager.h"
#include "World/Harvesting/MythicHarvestPCGIdentity.h"
#include "World/Harvesting/MythicHarvestSaveTypes.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"
#include "World/Harvesting/MythicHarvestableDefinition.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
/** Puts one tree at the middle of the world. */
FMythicEntityId GrowTree(FAutomationTestBase& Test, UWorld& World) {
    auto* Kind = LoadObject<UMythicHarvestableDefinition>(nullptr,
        TEXT("/Game/Mythic/World/Harvesting/Harvestables/DA_Harvestable_Tree.DA_Harvestable_Tree"));
    auto* Owner = World.SpawnActor<AActor>();
    const FGuid Name(0x17600001, 0x17600002, 0x17600003, 0x17600004);
    TArray<float> Packed;
    if (!Test.TestTrue(TEXT("The shipped tree"), Kind && Owner && MythicHarvestPCGIdentity::AppendPackedNodeId(FMythicHarvestNodeId(Name), Packed))) return {};
    auto* Trees = NewObject<UMythicResourceISM>(Owner);
    Owner->AddInstanceComponent(Trees);
    Trees->HarvestableDefinition = Kind;
    Trees->IdentitySource = EMythicHarvestIdentitySource::PCGPacked;
    Trees->IdentityCustomDataStartIndex = 0;
    Trees->SetNumCustomDataFloats(MythicHarvestPCGIdentity::PackedFloatCount);
    Trees->AddInstance(FTransform::Identity);
    Trees->SetCustomData(0, MakeArrayView(Packed));
    Trees->RegisterComponent();
    // The trees register on the next timer pass, and one frame allows only one pass.
    for (int32 Pass = 0; Pass < 3; ++Pass) {
        ++GFrameCounter;
        World.GetTimerManager().Tick(.1f);
    }
    return FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::AuthoredWorld, Name);
}

bool ExerciseFelling(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    auto& Living = *Fixture.Living;
    const auto Npc = Fixture.Place(MythicTestIdentity::CivilianRole());
    const auto Id = Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Npc).GetEntityId();
    const bool bEmpty = FMythicResidentInventoryEdit::Apply(Living, Id, [](auto Slots) {
        for (auto& Slot : Slots) Slot.SlottedItemInstance = nullptr;
        return true;
    });
    const auto Tree = GrowTree(Test, *Fixture.World);
    auto* Gather = UMythicLootSettings::Get().GatherAction.LoadSynchronous();
    if (!Test.TestTrue(TEXT("Somebody without a tool in front of a tree"), bEmpty && Tree.IsValid() && Gather)) return false;

    // The tree stands on the land of another faction.
    auto& Grid = *Living.GetTerritoryGrid();
    const auto Own = Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Npc).GetFaction();
    FMythicFactionId Owner;
    Living.GetFactionDatabase()->ForEachAliveFaction([&](FMythicFactionId Side, const FMythicFactionData& Data) {
        if (Side != Own && Data.bHasEconomy) Owner = Side;
    });
    Grid.SetCellInfluence(Grid.WorldToCell(FVector::ZeroVector), Owner, 1.f);
    Grid.CommitWrites();
    const float Stock = Living.GetStores(Owner).Materials;

    FMythicActionStudy Worker(Living, Id);
    const auto Wish = Worker.Find(Tree, Gather->ActionTag);
    if (!Test.TestTrue(TEXT("The tree says what is missing"), Wish && Wish->Refusal == CONTEXT_ACTION_REASON_NO_ITEM && Wish->Missing.Num() == 1)) return false;
    Test.TestFalse(TEXT("Bare hands fell nothing"), Worker.Do(Tree, Gather->ActionTag));

    auto* AxeKind = LoadObject<UItemDefinition>(nullptr, TEXT("/Game/Mythic/Itemization/ItemDefinitions/Tools/Tool_IronAxe.Tool_IronAxe"));
    auto* Axe = Fixture.World->GetSubsystemChecked<UMythicLootManagerSubsystem>()->Create(AxeKind, 1, nullptr, 1);
    if (!Test.TestTrue(TEXT("An axe is what it needs"), Axe && Worker.Act()->Keep(*Axe) == 1 && Worker.Offers(Tree, Gather))) return false;
    const int32 Rounds = Worker.Find(Tree, Gather->ActionTag)->Effect.Rounds;
    Test.TestTrue(TEXT("One stroke does not fell it"), Rounds > 1 && Worker.Do(Tree, Gather->ActionTag) && Worker.Offers(Tree, Gather));

    FMythicHarvestWorldSaveV1 Saved;
    FName Problem;
    const auto& Rules = UMythicLootSettings::Get();
    Test.TestTrue(TEXT("A tree that an NPC began to cut can be saved"),
        Fixture.World->GetSubsystem<UMythicHarvestWorldSubsystem>()->BuildSaveSnapshot(Saved, Problem) && Saved.Nodes.Num() == 1
        && Saved.Nodes[0].Contributors.Num() == 1);
    Test.AddInfo(FString::Printf(TEXT("Saving said '%s'; strokes %d; a stroke lasts %.1f seconds"), *Problem.ToString(), Rounds, Rules.StrokeSeconds));

    int32 Strokes = 1;
    while (Strokes < Rounds && Worker.Do(Tree, Gather->ActionTag)) ++Strokes;
    Test.TestEqual(TEXT("It falls after as many strokes as it said"), Strokes, Rounds);
    int32 Logs = 0;
    for (const auto& Stack : FMythicResidentPack::Read(Living, Id)) {
        if (Stack.Definition->GetName() == TEXT("Wood")) Logs += Stack.Quantity;
    }
    Test.TestTrue(TEXT("The one who felled it has the logs"), Logs > 0);
    Test.TestTrue(TEXT("It says whose tree it is"), Owner.IsValid() && Wish->Effect.Wrongs.Faction == Owner);
    Test.TestNearlyEqual(TEXT("The logs come out of the owner's stores"), Stock - Living.GetStores(Owner).Materials,
        Logs / UMythicWorldSimulationSettings::Get().Trading.GoodsPerUnit, .01f);
    const auto Stump = Worker.Find(Tree, Gather->ActionTag);
    return Test.TestTrue(TEXT("Nothing is left to cut"), Stump && Stump->Refusal == CONTEXT_ACTION_REASON_UNAVAILABLE && !Worker.Do(Tree, Gather->ActionTag));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcHarvestTest, "Mythic.Harvesting.ByNpc",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcHarvestTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseFelling);
}
#endif
