#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/StaticMesh.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Itemization/Inventory/Fragments/Passive/SeedFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "MassEntityManager.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Replication/MythicNpcReplication.h"
#include "Rewards/ItemReward.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Tests/Interaction/MythicActionStudy.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Farming/MythicBeehiveComponent.h"
#include "World/Farming/MythicCropDefinition.h"
#include "World/Farming/MythicFarmPlotComponent.h"
#include "World/Farming/MythicFarms.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Sites/MythicWorldSites.h"

namespace {
constexpr float StageLength = 1000.f;

/** One plot or hive in a test world, with its prompt. */
struct FFarmStudy {
    FFarmStudy(FMythicNpcTestWorld& InFixture, UMythicSiteComponent& InSettings, uint32 Number, const FVector& Place) : Fixture(InFixture), Settings(&InSettings) {
        InSettings.Identity = FSoftObjectPath(TEXT("/Game/Mythic/World/Entity/Identity/DA_Identity_Grave.DA_Identity_Grave"));
        Spot.Id = FGuid(Number, 0, 0, 2);
        Spot.Pose = FTransform(Place);
        Spot.Anchor = Place + FVector(0., 0., 20.);
        Id = UMythicWorldSites::MakeId(Spot.Id);
    }

    bool Place() {
        auto& Sites = *Fixture.Living->GetSites();
        return Sites.Add(*Settings, Spot) && Sites.Show(*Fixture.Manager, Id);
    }

    const FMythicNpcFrame& GetFrame() const {
        const auto* Views = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
        return Views->Find(Fixture.Living->GetSites()->FindView(Id))->Frame;
    }

    /** The crop as a joined player gets it, once the row for this place has been sent again. */
    const TOptional<FMythicCropLook>& Send() {
        Sent.Publish(GetFrame(), 0);
        return Sent.Read().Crop;
    }

    /** Why an action cannot be done now, or an invalid tag when it can. */
    FGameplayTag FindReason(const TSoftObjectPtr<UMythicContextActionDefinition>& Action) const {
        const auto Offer = FMythicActionStudy(*Fixture.Controller).Find(Id, Action->ActionTag);
        return Offer ? Offer->Refusal : CONTEXT_ACTION_REASON_UNAVAILABLE.GetTag();
    }

    bool Do(const TSoftObjectPtr<UMythicContextActionDefinition>& Action) {
        Fixture.Pawn->SetActorLocation(Spot.Anchor);
        return FMythicActionStudy(*Fixture.Controller).Do(Id, Action->ActionTag);
    }

    FMythicNpcTestWorld& Fixture;
    TStrongObjectPtr<UMythicSiteComponent> Settings;
    FMythicSiteSpot Spot;
    FMythicEntityId Id;
    FMythicNpcSnapshot Sent;
};

UItemDefinition* LoadTestItem(const TCHAR* Path) {
    return LoadObject<UItemDefinition>(nullptr, Path);
}

bool ExerciseFarm(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnWearer(Test)) return false;
    const auto& Actions = GetDefault<UMythicWorldSimulationSettings>()->Farming.Actions;
    auto& Farms = *Fixture.Living->GetFarms();
    auto* Seed = LoadTestItem(TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/Apple.Apple"));
    auto* Produce = LoadTestItem(TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Wood.Wood"));
    if (!Test.TestTrue(TEXT("Items for a seed and its produce"), Seed && Produce)) return false;

    auto* Crop = NewObject<UMythicCropDefinition>();
    Crop->StageDurations = {StageLength, StageLength};
    for (const TCHAR* Mesh : {TEXT("/Engine/BasicShapes/Cone.Cone"), TEXT("/Engine/BasicShapes/Cube.Cube"), TEXT("/Engine/BasicShapes/Sphere.Sphere")}) {
        Crop->StageMeshes.Emplace(FSoftObjectPath(Mesh));
    }
    auto* Reward = NewObject<UItemReward>(Crop);
    Reward->Item = Produce;
    Crop->HarvestRewards.ItemReward = Reward;
    auto* Part = NewObject<USeedFragment>(Seed);
    Part->Crop = Crop;
    Seed->Fragments.Add(Part);
    ON_SCOPE_EXIT { Seed->Fragments.Remove(Part); };

    const FVector Field(1000., 0., 0.);
    FFarmStudy Plot(Fixture, *NewObject<UMythicFarmPlotComponent>(), 1, Field);
    if (!Test.TestTrue(TEXT("The plot stands in the world"), Plot.Place())) return false;
    Test.TestEqual(TEXT("A player without seeds reads why"), Plot.FindReason(Actions.Plant), CONTEXT_ACTION_REASON_NO_ITEM.GetTag());
    Test.TestFalse(TEXT("Nothing grows on bare soil"), Plot.Send().IsSet());

    Fixture.World->GetSubsystem<UMythicLootManagerSubsystem>()->CreateAndGive(Seed, 1, Fixture.Controller, Fixture.Controller);
    auto* Pack = Fixture.Controller->GetInventoryForItemDefinition(Seed);
    if (!Test.TestTrue(TEXT("The player carries one seed"), Pack && Pack->GetItemCount(Seed) == 1)) return false;
    Test.TestTrue(TEXT("It can be planted"), Plot.Do(Actions.Plant));
    Test.TestEqual(TEXT("Planting uses the seed up"), Pack->GetItemCount(Seed), 0);
    Test.TestTrue(TEXT("Viewers see the first stage"), Plot.Send().IsSet() && Plot.Send()->Stage == 0);
    Test.TestEqual(TEXT("Wet soil needs no water"), Plot.FindReason(Actions.Water), CONTEXT_ACTION_REASON_UNAVAILABLE.GetTag());

    Fixture.Step(StageLength + 1.);
    Test.TestTrue(TEXT("Viewers see it grow"), Plot.Send().IsSet() && Plot.Send()->Stage == 1);
    const float Before = Farms.FindPlot(Plot.Id)->Moisture;
    Test.TestTrue(TEXT("The soil dries, and water fills it"), Before < 1.f && Plot.Do(Actions.Water) && Farms.FindPlot(Plot.Id)->Moisture > Before);
    const auto CountRipe = [&Farms] {
        int32 Ripe = 0;
        Farms.VisitRipe([&Ripe](const FVector&) { ++Ripe; });
        return Ripe;
    };
    Test.TestEqual(TEXT("It is not ripe yet"), CountRipe(), 0);

    TArray<uint8> Bytes;
    UMythicFarms::FCheckpoint Saved;
    Farms.CaptureCheckpoint(Saved);
    FMemoryWriter Writer(Bytes);
    UMythicFarms::SerializeCheckpoint(Writer, Saved);

    // Sleep moves the clock at once.
    auto& Clock = *Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    Clock.Restore(Clock.GetWorldTime() + StageLength);
    Fixture.Step(2.);
    Test.TestTrue(TEXT("It ripens while everybody sleeps"), CountRipe() == 1 && !Plot.FindReason(Actions.Harvest).IsValid());
    Test.TestEqual(TEXT("Raiders set it back"), Farms.Trample(1, [&Field](const FVector& Place) { return Place.Equals(Field); }), 1);
    Test.TestTrue(TEXT("Viewers see the damage"), CountRipe() == 0 && Plot.Send() && Plot.Send()->Stage == 1);
    Fixture.Step(StageLength + 1.);

    const auto* Store = Fixture.Controller->GetInventoryForItemDefinition(Produce);
    if (!Test.TestNotNull(TEXT("A place to carry the produce"), Store)) return false;
    const int32 Carried = Store->GetItemCount(Produce);
    CastChecked<UMythicFarmPlotComponent>(Plot.Settings.Get())->Ownership =
        {EMythicPropertyOf::Faction, FGameplayTag::RequestGameplayTag(TEXT("Faction.AzrianRepublic"))};
    Test.TestTrue(TEXT("The crop can be harvested"), Plot.Do(Actions.Harvest));
    const auto& Acts = Fixture.World->GetSubsystem<UMythicActionEventSubsystem>()->GetPendingEvents();
    Test.TestTrue(TEXT("Taking a farmer's crop is a crime above the soil, where people can see it"),
        Acts.ContainsByPredicate([&Plot](const FMythicPendingActionEvent& Act) {
            return Act.WorldEvent.VictimEntityId == Plot.Id && Act.IncidentLocation.Equals(Plot.Spot.Anchor);
        }));
    Test.TestTrue(TEXT("The player gets the produce"), Store->GetItemCount(Produce) > Carried);
    Test.TestTrue(TEXT("The soil is bare again"), !Farms.FindPlot(Plot.Id) && !Plot.Send().IsSet());

    UMythicFarms::FCheckpoint Loaded;
    FMemoryReader Reader(Bytes);
    UMythicFarms::SerializeCheckpoint(Reader, Loaded);
    if (!Test.TestTrue(TEXT("The save can be read"), !Reader.IsError() && Reader.AtEnd())) return false;
    Farms.InstallCheckpoint(MoveTemp(Loaded));
    const auto* Restored = Farms.FindPlot(Plot.Id);
    Test.TestTrue(TEXT("Loading brings the crop back as it was"), Restored && Restored->Stage == 1 && Restored->Place.Equals(Field)
        && Plot.Send().IsSet() && Plot.Send()->Stage == 1);

    auto* Bees = NewObject<UMythicBeehiveComponent>();
    Bees->SecondsPerUnit = StageLength;
    Bees->Capacity = 3;
    auto* Honey = NewObject<UItemReward>(Bees);
    Honey->Item = Produce;
    Bees->Varieties.AddDefaulted_GetRef().Rewards.ItemReward = Honey;
    FFarmStudy Hive(Fixture, *Bees, 2, Field + FVector(0., 500., 0.));
    if (!Test.TestTrue(TEXT("The hive stands in the world"), Hive.Place())) return false;
    const int32 Had = Store->GetItemCount(Produce);
    Test.TestTrue(TEXT("A hive nobody touched is full"), Hive.Do(Actions.Collect) && Store->GetItemCount(Produce) == Had + Bees->Capacity);
    Test.TestEqual(TEXT("An empty hive says so"), Hive.FindReason(Actions.Collect), CONTEXT_ACTION_REASON_UNAVAILABLE.GetTag());
    Fixture.Step(StageLength + 1.);
    const auto* Work = Farms.FindHive(Hive.Id);
    Test.TestTrue(TEXT("The bees fill it again"), Work && Work->Units == 1 && !Hive.FindReason(Actions.Collect).IsValid());
    Fixture.Step(StageLength * Bees->Capacity);
    return Test.TestNull(TEXT("A full hive needs no record"), Farms.FindHive(Hive.Id));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFarmTest, "Mythic.World.Farms",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicFarmTest::RunTest(const FString&) {
    GetDefault<UMythicWorldSimulationSettings>()->Farming.Actions.ForEach([this](const TCHAR* Name, const TSoftObjectPtr<UMythicContextActionDefinition>& Action) {
        TestNotNull(FString::Printf(TEXT("Farming > Actions > %s"), Name), Action.LoadSynchronous());
    });
    return !HasAnyErrors() && RunNpcTest(*this, ExerciseFarm);
}
#endif
