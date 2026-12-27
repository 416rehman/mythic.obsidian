#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Cognition/MythicErrands.h"
#include "AI/Cognition/MythicWorthRules.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/WorldActions/MythicWorldActions.h"
#include "Itemization/Conversion/ConversionSubsystem.h"
#include "Itemization/Conversion/MythicStationComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/MythicResidentPack.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Itemization/Loot/MythicWorldItems.h"
#include "Itemization/MythicTags_Conversion.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Itemization/Storage/MythicStorageComponent.h"
#include "Itemization/Storage/MythicWorldStorage.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Processors/WitnessPerceptionProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassExecutor.h"
#include "MassNavigationFragments.h"
#include "MassProcessingContext.h"
#include "Replication/MythicNpcReplication.h"
#include "Rewards/LootReward.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Interaction/MythicActionStudy.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "Tests/Itemization/MythicStorageStudy.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpses.h"
#include "World/Death/MythicGraves.h"
#include "World/Farming/MythicFarmPlotComponent.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Relations/MythicReputation.h"
#include "World/LivingWorld/Senses/MythicSigns.h"
#include "World/LivingWorld/Senses/MythicTags_Senses.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Sites/MythicWorldSites.h"
#include "World/Switches/MythicMovingPartComponent.h"
#include "World/Switches/MythicMovingPartSubsystem.h"
#include "World/Switches/MythicSwitchComponent.h"
#include "World/Switches/MythicSwitches.h"

struct FMythicErrandTestAccess {
    static void Think(UMythicCognitiveBrainSubsystem& Brain) { Brain.RunDue(0.f); }
    static void Choose(UMythicCognitiveBrainSubsystem& Brain) {
        auto& World = *Brain.GetWorld();
        Brain.Errands->LookAround(World.GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager(), UMythicClockSubsystem::Now(World), 0.);
    }
    static float FindScore(const UMythicCognitiveBrainSubsystem& Brain, FMassEntityHandle Entity, EMythicDesireType Desire) {
        return Brain.LastScore(Entity, Desire);
    }
};

namespace {
constexpr const TCHAR* SwordFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Weapons/Sword_Wayfarer.Sword_Wayfarer");
constexpr const TCHAR* SickleFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Tools/Tool_IronSickle.Tool_IronSickle");
constexpr const TCHAR* TimberFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Wood.Wood");
constexpr const TCHAR* MetalFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Metal.Metal");
constexpr const TCHAR* FoodFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/Apple.Apple");
constexpr const TCHAR* PotionFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/HealingPotion/HealingPotion.HealingPotion");
constexpr const TCHAR* MeatFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/RawGameMeat.RawGameMeat");

UMythicContextActionDefinition* LoadErrandAction(const TCHAR* Name) {
    return LoadObject<UMythicContextActionDefinition>(nullptr,
        *FString::Printf(TEXT("/Game/Mythic/Interaction/ContextActions/Definitions/DA_Action_%s.DA_Action_%s"), Name, Name));
}

/** An NPC that decides for itself. A test world has no navigation, so its feet are moved to wherever it is heading. */
struct FThinker {
    FMassEntityHandle Entity;
    FMythicEntityId Id;
};

struct FErrandStudy {
    explicit FErrandStudy(FMythicNpcTestWorld& InFixture)
        : Fixture(InFixture), Tuning(GetMutableDefault<UMythicDecisionSettings>()->Errands),
          Restore(Tuning, Tuning), Brain(*InFixture.World->GetSubsystem<UMythicCognitiveBrainSubsystem>()),
          Faction(MythicTestIdentity::CivicFaction(*InFixture.Living)) {
        // Strong wants, so that the tests check the choices and not the balance of the game.
        Tuning.WearWeight = 1.f;
        Tuning.TemptingCoins = 1.f;
        Tuning.TravelCost = 0.05f;
        Tuning.SearchSeconds = 0.f;
        // What they find must not depend on the speed of this machine.
        Tuning.SearchMicroseconds = MAX_int32;
    }

    /** Somebody with empty pockets, the first one in the middle of the map and the others beside them. */
    TOptional<FThinker> Spawn(FGameplayTag Role = MythicTestIdentity::CivilianRole()) {
        const auto Place = Middle ? TOptional<FVector>(*Middle + FVector(0., 200. * Everyone.Num(), 0.)) : TOptional<FVector>();
        FThinker Npc;
        Npc.Entity = MythicTestIdentity::SpawnThinker(*Fixture.Living, Role, Faction, Place);
        if (!Npc.Entity.IsSet()) return {};
        Fixture.Entities.Add(Npc.Entity);
        Npc.Id = Read<FMythicIdentityFragment>(Npc).GetEntityId();
        Read<FMythicScheduleFragment>(Npc).Phase = EMythicSchedulePhase::Idle;
        if (!Middle) Middle = FindFeet(Npc);
        const bool bEmpty = FMythicResidentInventoryEdit::Apply(*Fixture.Living, Npc.Id, [](auto Slots) {
            for (auto& Slot : Slots) Slot.SlottedItemInstance = nullptr;
            return true;
        });
        // An empty meal writes the needs of a body that nothing has happened to yet.
        if (!bEmpty || !Fixture.Living->MassCombat().Feed(*Fixture.Manager, {Npc.Entity, Npc.Id}, 0.f, 0.f, 0.f)) return {};
        SetHunger(Npc, 0.f);
        Everyone.Add(Npc);
        return Npc;
    }

    template <typename T>
    T& Read(const FThinker& Npc) const { return Fixture.Manager->GetFragmentDataChecked<T>(Npc.Entity); }

    FVector FindFeet(const FThinker& Npc) const { return Read<FTransformFragment>(Npc).GetTransform().GetLocation(); }

    void SetHunger(const FThinker& Npc, float Hunger) const {
        auto& Values = Read<FMythicConditionFragment>(Npc).Values;
        Values.Needs.Nourishment.Value = Values.Needs.MaxNourishment * (1.f - Hunger);
        Values.Needs.Nourishment.PerSecond = 0.f;
    }

    float FindHunger(const FThinker& Npc) const {
        float Hunger = 0.f, Thirst = 0.f;
        Fixture.Living->ReadNpcNeeds(Npc.Entity, Npc.Id, Hunger, Thirst);
        return Hunger;
    }

    /** What their people have in store. False for people without an economy. */
    bool SetFood(float Food, bool bFamine) const {
        auto& Factions = *Fixture.Living->GetFactionDatabase();
        auto* Side = Factions.GetFactionMutable(Faction);
        if (!Side || !Side->bHasEconomy) return false;
        Side->Reserves.Food = Food;
        Side->bFamineActive = bFamine;
        Factions.CommitWrites();
        return true;
    }

    /** How willing somebody is to take what belongs to others. */
    void SetGreed(const FThinker& Npc, float Greed) const {
        Read<FMythicPersonalityFragment>(Npc).VentWeights[static_cast<int32>(EMythicVentChannel::Exploit)] = Greed;
    }

    UMythicItemInstance* Make(const TCHAR* File, int32 Count) const {
        return Fixture.World->GetSubsystemChecked<UMythicLootManagerSubsystem>()->Create(FStorageStudy::LoadItem(File), Count, nullptr, 1);
    }

    FMythicEntityId Drop(const TCHAR* File, int32 Count, const FVector& Offset) const {
        auto* Item = Make(File, Count);
        const auto Id = Item ? Fixture.Living->GetWorldItems()->Drop(*Item, *Middle + Offset, nullptr) : FMythicEntityId();
        if (Item) Item->Destroy();
        return Id;
    }

    FMythicEntityId Place(UMythicSiteComponent& Settings, uint32 Number, const TCHAR* Look, const FVector& Offset) {
        Kept.Emplace(&Settings);
        Settings.Identity = TSoftObjectPtr<UMythicEntityIdentityDefinition>(
            FSoftObjectPath(FString::Printf(TEXT("/Game/Mythic/World/Entity/Identity/%s.%s"), Look, Look)));
        FMythicSiteSpot Spot;
        Spot.Id = FGuid(Number, 0, 0, 176);
        Spot.Pose = FTransform(*Middle + Offset);
        Spot.Anchor = Spot.Pose.GetLocation();
        return Fixture.Living->GetSites()->Add(Settings, Spot) ? UMythicWorldSites::MakeId(Spot.Id) : FMythicEntityId();
    }

    /** A chest that is known to hold food. */
    FMythicEntityId PlaceFood(uint32 Number, const FGameplayTag& Owner, const FVector& Offset) {
        auto* Chest = NewObject<UMythicStorageComponent>();
        auto* Table = NewObject<UMythicLootTable>(Chest);
        Table->DropChance = 1.f;
        auto& Row = Table->Entries.AddDefaulted_GetRef();
        Row.Item = FStorageStudy::LoadItem(FoodFile);
        Row.OverrideDropChance = 1.f;
        Chest->Stock.Tables = {Table};
        Chest->OpenAction = LoadErrandAction(TEXT("Open"));
        Chest->Slots = FStorageStudy::MakeSlots(*Chest, 4);
        if (Owner.IsValid()) Chest->Ownership = {EMythicPropertyOf::Faction, Owner};
        const auto Id = Place(*Chest, Number, TEXT("DA_Identity_Chest"), Offset);
        auto* Goods = Id.IsValid() ? Fixture.Living->GetStorage()->Open(Id) : nullptr;
        if (!Goods || Goods->IsEmpty()) return {};
        Goods->PutAwayIfUnused();
        return Id;
    }

    int32 Count(const FThinker& Npc, const TCHAR* File) const {
        int32 Total = 0;
        for (const auto& Stack : FMythicResidentPack::Read(*Fixture.Living, Npc.Id)) {
            if (Stack.Definition == FStorageStudy::LoadItem(File)) Total += Stack.Quantity;
        }
        return Total;
    }

    /** Lets everybody think and act for a while. Reaches says whether somebody gets to where they are heading. */
    void Live(double Seconds, TFunctionRef<bool(const FThinker&)> Reaches) const {
        const auto& Actions = *Fixture.Living->GetWorldActions();
        for (double Passed = 0.; Passed < Seconds; ++Passed) {
            Fixture.Step(1.);
            Fixture.AdvanceTo(UMythicClockSubsystem::Now(*Fixture.World));
            // They choose once they know what the walls hide.
            FMythicErrandTestAccess::Think(Brain);
            Fixture.FinishSightLines(*Fixture.World);
            FMythicErrandTestAccess::Choose(Brain);
            for (const auto& Npc : Everyone) {
                auto Goal = Actions.FindClaimedPlace(Npc.Id);
                // A place that is only remembered cannot be claimed.
                const auto& Agent = Read<FMythicNpcAgentFragment>(Npc);
                if (!Goal && Agent.bErrand && Agent.bTravel) Goal = Agent.Destination;
                if (Goal && Reaches(Npc)) Read<FTransformFragment>(Npc).GetMutableTransform().SetLocation(*Goal);
            }
        }
    }

    void Live(double Seconds) const {
        Live(Seconds, [](const FThinker&) { return true; });
    }

    FMythicNpcTestWorld& Fixture;
    FMythicErrandTuning& Tuning;
    TGuardValue<FMythicErrandTuning> Restore;
    UMythicCognitiveBrainSubsystem& Brain;
    FMythicFactionId Faction;
    TOptional<FVector> Middle;
    TArray<FThinker> Everyone;
    TArray<TStrongObjectPtr<UMythicSiteComponent>> Kept;
};

/** Nothing here says what to make or how. The recipes, the goods on the ground and a liking for money have to lead to it. */
bool ExerciseMaking(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FlushAsyncLoading();
    if (!Test.TestTrue(TEXT("The recipes load"), Fixture.Game->GetSubsystem<UConversionSubsystem>()->AreRecipesReady())) return false;
    FErrandStudy Study(Fixture);
    const auto Npc = Study.Spawn();
    if (!Test.TestTrue(TEXT("An NPC with nothing"), Npc && FMythicResidentPack::Read(*Fixture.Living, Npc->Id).IsEmpty())) return false;
    auto* Bench = NewObject<UMythicStationComponent>();
    Bench->OpenAction = LoadErrandAction(TEXT("Craft"));
    Bench->Slots = FStorageStudy::MakeSlots(*Bench, 4);
    Bench->StationTags.AddTag(ITEMIZATION_STATION_CRAFTINGBENCH);
    if (!Test.TestTrue(TEXT("A bench and what lies around it"), Study.Place(*Bench, 1, TEXT("DA_Identity_Workbench"), FVector(600., 0., 0.)).IsValid()
        && Study.Drop(MetalFile, 1, FVector(0., 500., 0.)).IsValid() && Study.Drop(TimberFile, 3, FVector(0., -500., 0.)).IsValid())) return false;
    Study.SetGreed(*Npc, 1.f);
    // The materials alone are not worth the way, and what can be made of them is.
    Study.Tuning.TemptingCoins = 20.f;

    FString Reasons;
    for (int32 Second = 0; Second < 60 && !Study.Count(*Npc, SickleFile); ++Second) {
        Study.Live(1.);
        const auto Doing = Study.Brain.DescribeErrand(Npc->Id);
        if (!Doing.IsEmpty() && !Reasons.EndsWith(Doing)) Reasons += TEXT("\n") + Doing;
    }
    Test.AddInfo(TEXT("Its errands:") + Reasons);
    Test.TestEqual(TEXT("It collects the materials and makes itself a tool"), Study.Count(*Npc, SickleFile), 1);
    Test.TestTrue(TEXT("The materials are used up"), Study.Count(*Npc, MetalFile) == 0 && Study.Count(*Npc, TimberFile) == 0);
    Study.Live(Study.Tuning.PlaceSeconds + 5.);
    return Test.TestEqual(TEXT("The bench is free again"), Fixture.Living->GetWorldActions()->CountClaims(), 0);
}

/** A crowd shares the time of a frame. A search that does not fit into one goes on in the next, and finds the same. */
bool ExerciseLongSearch(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    const auto Npc = Study.Spawn();
    if (!Test.TestTrue(TEXT("Somebody looks around"), Npc.IsSet())) return false;
    // Fights that take longer than a frame has for searches leave them one look in every second frame.
    Study.Tuning.SearchMicroseconds = 1000;
    Study.Brain.ExpectFights(UMythicClockSubsystem::Now(*Fixture.World), 1., 0.);
    for (int32 Index = 0; Index < 4; ++Index) Study.Drop(TimberFile, 1, FVector(200. + 50. * Index, 300., 0.));
    const auto Sword = Study.Drop(SwordFile, 1, FVector(600., -100., 0.));
    if (!Test.TestTrue(TEXT("A sword among other things"), Sword.IsValid())) return false;
    const auto& Actions = *Fixture.Living->GetWorldActions();
    Study.Live(2., [](const FThinker&) { return false; });
    Test.TestNull(TEXT("It has not seen everything yet"), Actions.FindClaim(Npc->Id));
    Study.Live(20., [](const FThinker&) { return false; });
    const auto* Claim = Actions.FindClaim(Npc->Id);
    Test.TestTrue(TEXT("Then it sets out for the best"), Claim && *Claim == Sword);
    Fixture.Living->GetWorldItems()->Remove(Sword);
    Study.Live(3., [](const FThinker&) { return false; });
    Study.Read<FMythicConditionFragment>(*Npc).Values.Life.Phase = EMythicLifePhase::Dead;
    const auto Other = Study.Spawn();
    Study.Drop(SwordFile, 1, FVector(600., -100., 0.));
    Study.Live(20., [](const FThinker&) { return false; });
    return Test.TestTrue(TEXT("Who dies during a search does not hold up the others"), Other && Actions.FindClaim(Other->Id));
}

bool ExerciseSharing(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    const auto First = Study.Spawn();
    const auto Second = Study.Spawn();
    if (!Test.TestTrue(TEXT("Two people"), First && Second)) return false;
    const auto Sword = Study.Drop(SwordFile, 1, FVector(400., 100., 0.));
    if (!Test.TestTrue(TEXT("One sword"), Sword.IsValid())) return false;
    int32 Most = 0;
    Study.Live(3., [&](const FThinker&) {
        Most = FMath::Max(Most, Fixture.Living->GetWorldActions()->CountClaims());
        return false;
    });
    Test.TestEqual(TEXT("Only one of them sets out for it"), Most, 1);
    Study.Live(5.);
    Test.TestEqual(TEXT("One of them has it"), Study.Count(*First, SwordFile) + Study.Count(*Second, SwordFile), 1);
    Test.TestNull(TEXT("It is gone from the ground"), Fixture.Living->GetWorldItems()->Find(Sword));

    const auto Other = Study.Drop(SwordFile, 1, FVector(400., 100., 0.));
    Study.Live(2., [](const FThinker&) { return false; });
    if (!Test.TestEqual(TEXT("The other one sets out for the next"), Fixture.Living->GetWorldActions()->CountClaims(), 1)) return false;
    Fixture.Living->GetWorldItems()->Remove(Other);
    Study.Live(2., [](const FThinker&) { return false; });
    Test.TestEqual(TEXT("Nobody walks on once somebody else took it"), Fixture.Living->GetWorldActions()->CountClaims(), 0);

    const auto Last = Study.Drop(SwordFile, 1, FVector(400., 100., 0.));
    Study.Live(2., [](const FThinker&) { return false; });
    const auto& Actions = *Fixture.Living->GetWorldActions();
    const bool bFirst = Actions.FindClaim(First->Id) != nullptr;
    const auto& Walker = bFirst ? *First : *Second;
    const auto& Friend = bFirst ? *Second : *First;
    if (!Test.TestTrue(TEXT("Somebody is on the way to the last one"), Actions.IsTaken(Last, Friend.Id))) return false;
    Study.Read<FMythicConditionFragment>(Walker).Values.Life.Phase = EMythicLifePhase::Dead;
    Test.TestFalse(TEXT("Who dies on the way keeps it from nobody"), Actions.IsTaken(Last, Friend.Id));
    Study.Live(1., [](const FThinker&) { return false; });
    return Test.TestNull(TEXT("And the errand ends"), Actions.FindClaim(Walker.Id));
}

bool ExerciseHunger(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    const auto Npc = Study.Spawn();
    if (!Test.TestTrue(TEXT("Somebody with a faction"), Npc.IsSet())) return false;
    FGameplayTag Ours, Theirs;
    Fixture.Living->GetFactionDatabase()->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData& Side) {
        (Id == Study.Faction ? Ours : Theirs) = Side.FactionTag;
    });
    const auto Shared = Study.PlaceFood(1, Ours, FVector(500., 0., 0.));
    const auto Foreign = Study.PlaceFood(2, Theirs, FVector(300., 0., 0.));
    if (!Test.TestTrue(TEXT("Food of their own and food of others"), Ours.IsValid() && Theirs.IsValid() && Shared.IsValid() && Foreign.IsValid())) return false;
    const auto& Storage = *Fixture.Living->GetStorage();

    Study.SetGreed(*Npc, 0.f);
    Study.Live(5.);
    Test.TestTrue(TEXT("Somebody who is full leaves the food alone"), !Storage.IsEmpty(Shared) && !Storage.IsEmpty(Foreign));

    Study.SetHunger(*Npc, 1.f);
    if (!Test.TestEqual(TEXT("Somebody starving"), Study.FindHunger(*Npc), 1.f)) return false;
    Study.Live(2.);
    Test.TestTrue(TEXT("At home they simply have a meal"), Study.FindHunger(*Npc) < 1.f && !Storage.IsEmpty(Shared) && !Storage.IsEmpty(Foreign));
    ++Study.Read<FMythicScheduleFragment>(*Npc).HomeCell.X;

    Study.SetHunger(*Npc, 1.f);
    Test.TestTrue(TEXT("What they weigh up can be read"), Study.Brain.ExplainErrands(Npc->Id).Num() > 2);
    Study.Live(8.);
    Test.TestTrue(TEXT("Hunger leads to the food that they may take, not to the closest"), Storage.IsEmpty(Shared) && !Storage.IsEmpty(Foreign));
    Test.TestTrue(TEXT("And they eat it"), Study.FindHunger(*Npc) < 1.f && Study.Count(*Npc, FoodFile) == 0);

    Study.SetHunger(*Npc, 1.f);
    Study.Live(8.);
    Test.TestFalse(TEXT("An honest person goes hungry"), Storage.IsEmpty(Foreign));
    auto& Acts = *Fixture.World->GetSubsystem<UMythicActionEventSubsystem>();
    const auto IsTheft = [&](const FMythicPendingActionEvent& Act) { return Act.WorldEvent.VictimEntityId == Foreign && !Act.Verdicts.IsEmpty(); };
    Test.TestFalse(TEXT("Nobody stole anything"), Acts.GetPendingEvents().ContainsByPredicate(IsTheft));

    Study.SetGreed(*Npc, 1.f);
    Study.Live(8.);
    Test.TestTrue(TEXT("A greedy one steals and eats"), Storage.IsEmpty(Foreign) && Study.FindHunger(*Npc) < 1.f);
    return Test.TestTrue(TEXT("Which is a crime that people can see"), Acts.GetPendingEvents().ContainsByPredicate(IsTheft));
}

/** Nobody calls the guard. Seeing the theft has to be enough. */
bool ExerciseTheft(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    const auto& Factions = *Fixture.Living->GetFactionDatabase();
    FMythicFactionId Owner;
    FGameplayTag OwnerTag;
    float Strictest = 0.f;
    Factions.ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData& Side) {
        const float Theft = Side.Ideology.GetAxis(EMythicMoralAxis::Theft);
        if (Theft >= Strictest) return;
        Strictest = Theft;
        Owner = Id;
        OwnerTag = Side.FactionTag;
    });
    Factions.ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData& Side) {
        if (Id != Owner && Side.bCanNegotiate && Side.Status == EMythicFactionStatus::Active) Study.Faction = Id;
    });
    const auto Thief = Study.Spawn(MythicTestIdentity::TravelerRole());
    if (!Test.TestTrue(TEXT("A stranger among people who hate theft"), Thief && Owner.IsValid() && Study.Faction != Owner)) return false;
    const FVector ToChest(300., 0., 0.), Aside(0., 200., 0.);
    const auto Chest = Study.PlaceFood(1, OwnerTag, ToChest);
    const auto Guard = MythicTestIdentity::SpawnNpc(*Fixture.Living, MythicTestIdentity::GuardRole(), Owner, *Study.Middle + ToChest + Aside);
    if (!Test.TestTrue(TEXT("A guard beside a chest"), Chest.IsValid() && Fixture.Manager->IsEntityValid(Guard))) return false;
    Fixture.Entities.Add(Guard);
    Fixture.Manager->GetFragmentDataChecked<FTransformFragment>(Guard).GetMutableTransform().SetRotation((-Aside).ToOrientationQuat());
    const auto* Reputation = Fixture.Living->GetReputation();
    const auto* Theft = UMythicRelationsAndLawSettings::Get().FindCrimeFor(TAG_LIVINGWORLD_ACTION_THEFT_STEAL);

    ++Study.Read<FMythicScheduleFragment>(*Thief).HomeCell.X;
    Study.SetGreed(*Thief, 1.f);
    Study.SetHunger(*Thief, 1.f);
    Study.Live(8.);
    if (!Test.TestTrue(TEXT("The stranger steals"), Fixture.Living->GetStorage()->IsEmpty(Chest) && !Reputation->Find(Thief->Id, Owner))) return false;

    Fixture.IndexTargets();
    auto* Witness = NewObject<UMythicWitnessPerceptionProcessor>(Fixture.World);
    Witness->CallInitialize(Fixture.World, Fixture.Manager->AsShared());
    UE::Mass::FProcessingContext Context(*Fixture.Manager, 0.f);
    UE::Mass::Executor::Run(*Witness, Context);
    Fixture.FinishSightLines(*Fixture.World);
    UE::Mass::Executor::Run(*Witness, Context);
    const auto* Known = Reputation->Find(Thief->Id, Owner);
    if (!Test.TestTrue(TEXT("The guard who saw it knows the thief"), Theft && Known && Known->Bounty == Theft->Price && Known->IsSuspect())) return false;
    TArray<FMythicWorldActionOffer> Duties;
    Fixture.Living->GetWorldActions()->Gather(Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Guard).GetEntityId(), Thief->Id, Duties);
    return Test.TestTrue(TEXT("and has something to say to them"), Duties.ContainsByPredicate([](const auto& Offer) { return Offer.Effect.bUpholds; }));
}

/** Nobody at home hears of a death that nobody saw, until somebody comes by the body. */
bool ExerciseFindingBody(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    const auto Walker = Study.Spawn();
    const auto Friend = Study.Spawn();
    if (!Test.TestTrue(TEXT("Two people"), Walker && Friend)) return false;
    Study.Everyone.Pop();
    const auto& Corpses = *Fixture.Living->GetCorpses();
    const auto& Minds = *Fixture.Living->GetMinds();
    const FVector Road = Study.FindFeet(*Friend);
    Study.Read<FTransformFragment>(*Walker).GetMutableTransform().SetLocation(Road + FVector(9000., 0., 0.));
    const auto Body = Fixture.LayBody(Friend->Entity);
    if (!Test.TestTrue(TEXT("Nobody saw them die"), Body.IsValid() && Corpses.IsUnfound(Body))) return false;
    const auto FindNews = [&]() -> const FMythicBelief* {
        const auto* Mind = Minds.Find(Walker->Id);
        return Mind ? Mind->Beliefs.FindByPredicate([&Body](const auto& Belief) { return Belief.Subject == Body; }) : nullptr;
    };

    FMythicWorldEvent Death;
    Death.EventTag = TAG_WORLD_EVENT_DEATH_PERMANENT;
    Death.CategoryFlags = EMythicEventCategory::Death;
    Death.VictimEntityId = Body;
    Death.PrimaryFaction = Study.Faction;
    Death.Cell = Fixture.Living->GetTerritoryGrid()->WorldToCell(Road);
    Death.WorldTime = UMythicClockSubsystem::Now(*Fixture.World);
    auto Blow = Death;
    Blow.EventTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Blow.CategoryFlags = EMythicEventCategory::Combat;
    Fixture.Living->SubmitWorldEvent(Blow);
    Fixture.Living->SubmitWorldEvent(Death);
    const auto Stays = [](const FThinker&) { return false; };
    Study.Live(10., Stays);
    Test.TestTrue(TEXT("Nobody knows of it"), !FindNews() && Corpses.IsUnfound(Body));

    Study.Read<FTransformFragment>(*Walker).GetMutableTransform().SetLocation(Road + FVector(300., 0., 0.));
    Study.Read<FTransformFragment>(*Walker).GetMutableTransform().SetRotation(FVector(-1., 0., 0.).ToOrientationQuat());
    for (int32 Second = 0; Second < 20 && Corpses.IsUnfound(Body); ++Second) Study.Live(1., Stays);
    const auto* News = FindNews();
    Test.TestTrue(TEXT("Whoever comes by finds the body"), !Corpses.IsUnfound(Body) && News && News->EventTag == TAG_LIVINGWORLD_EVENT_BODY_FOUND);
    Test.TestTrue(TEXT("without knowing who did it"), News && !News->Culprit.IsValid());
    // The simulation writes it down in its next step.
    Study.Live(3., Stays);
    TArray<FMythicWorldEvent> Records;
    Fixture.Living->GetCausalFabric()->QueryEventsByTag(TAG_LIVINGWORLD_EVENT_BODY_FOUND, 0., MAX_dbl, 8, Records);
    return Test.TestTrue(TEXT("and it goes on record once"), Records.Num() == 1 && Records[0].VictimEntityId == Body);
}

/** The guard has work to do, hears something and goes to see for themselves. */
bool ExerciseLookingInto(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    const auto Guard = Study.Spawn(MythicTestIdentity::GuardRole());
    if (!Test.TestTrue(TEXT("A guard"), Guard.IsSet())) return false;
    auto& Signs = *Fixture.Living->GetSigns();
    const FVector Spot = *Study.Middle + FVector(900., 0., 0.);
    Signs.Notice(*Fixture.Manager, Guard->Entity, Guard->Id, MythicTestIdentity::MakePerson(5), TAG_Sign_Noise_Fight, Spot);
    const auto CountSigns = [&] {
        int32 Count = 0;
        Signs.VisitFor(Guard->Id, [&Count](const FMythicEntityId&, const FMythicSign&) { ++Count; });
        return Count;
    };
    if (!Test.TestTrue(TEXT("They stop and look"), CountSigns() == 1
        && Study.Read<FMythicNpcAgentFragment>(*Guard).IsWatching(UMythicClockSubsystem::Now(*Fixture.World)))) return false;
    double Nearest = MAX_dbl;
    for (int32 Second = 0; Second < 20 && CountSigns(); ++Second) {
        Study.Live(1.);
        Nearest = FMath::Min(Nearest, FVector::Dist2D(Study.FindFeet(*Guard), Spot));
    }
    Test.TestTrue(TEXT("They walk there"), Nearest < 600.);
    Test.TestEqual(TEXT("and wonder no more"), CountSigns(), 0);
    Signs.Notice(*Fixture.Manager, Guard->Entity, Guard->Id, MythicTestIdentity::MakePerson(5), TAG_Sign_Noise_Fight, Spot);
    return Test.TestEqual(TEXT("The same noisemaker does not fool them again right away"), CountSigns(), 0);
}

/** Nobody tells the guard to stay. The demand itself keeps them there until it is answered. */
bool ExerciseDemand(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    const auto Thief = Study.Spawn();
    const auto Guard = Thief ? Study.Spawn(MythicTestIdentity::GuardRole()) : TOptional<FThinker>();
    if (!Test.TestTrue(TEXT("A guard beside a thief"), Guard.IsSet())) return false;
    // Walking off ends the matter, so the thief stands still and looks at nothing.
    Study.Everyone.RemoveAt(0);
    Study.Read<FMythicScheduleFragment>(*Thief).Phase = EMythicSchedulePhase::Rest;
    FMythicActionEvent Act;
    Act.ActionTag = TAG_LIVINGWORLD_ACTION_THEFT_STEAL;
    Act.PerpetratorId = Thief->Id;
    Act.VictimFactionOverride = Study.Faction;
    Act.IncidentLocation = Study.FindFeet(*Thief);
    Act.IncidentId = FGuid::NewGuid();
    const FMythicEyewitness Seen{Guard->Id, Study.Faction, Study.FindFeet(*Guard), true};
    MythicTestIdentity::Witnessed(*Fixture.World, Act, MakeArrayView(&Seen, 1));
    const auto& Actions = *Fixture.Living->GetWorldActions();
    const auto& Warning = UMythicRelationsAndLawSettings::Get().Sanctions[0];
    const auto FindRung = [&] {
        const auto* Row = Fixture.Living->GetReputation()->Find(Thief->Id, Study.Faction);
        return Row ? Row->Suspicion.Rung : INDEX_NONE;
    };
    for (int32 Moment = 0; Moment < 20 && FindRung() == INDEX_NONE; ++Moment) Study.Live(1.);
    if (!Test.TestEqual(TEXT("The guard has a word with them"), FindRung(), 0)) return false;
    Study.Live(Warning.Seconds * .5);
    Test.TestTrue(TEXT("and waits beside them"), Actions.IsUsing(Guard->Id, Thief->Id));
    Study.Live(Warning.Seconds);
    Test.TestTrue(TEXT("and asks again without an answer"), FindRung() > 0);
    const auto& GiveUp = *UMythicRelationsAndLawSettings::Get().Law.GiveUp.LoadSynchronous();
    Test.TestTrue(TEXT("The thief gives up"), FMythicActionStudy(*Fixture.Living, Thief->Id).Do(Guard->Id, GiveUp.ActionTag));
    Test.TestFalse(TEXT("which lets the guard go"), Actions.IsUsing(Guard->Id, Thief->Id));
    return true;
}

/** Nobody can eat raw meat, but it feeds a settlement. */
bool ExerciseFamine(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    const auto Npc = Study.Spawn();
    if (!Test.TestTrue(TEXT("Somebody whose people have food in store"), Npc && Study.SetFood(Study.Tuning.ReserveTarget, false))) return false;
    Study.SetGreed(*Npc, 0.f);
    const auto Meat = Study.Drop(MeatFile, 2, FVector(400., 0., 0.));
    Study.SetHunger(*Npc, 1.f);
    Study.Live(5.);
    Test.TestTrue(TEXT("They eat at home"), Study.FindHunger(*Npc) < 1.f && Fixture.Living->GetWorldItems()->Find(Meat));

    Study.SetFood(0.f, true);
    Study.SetHunger(*Npc, 1.f);
    bool bCarried = false;
    for (int32 Second = 0; Second < 10; ++Second) {
        Study.Live(1.);
        bCarried |= Study.Count(*Npc, MeatFile) == 2;
    }
    Test.TestEqual(TEXT("A famine stops the meals"), Study.FindHunger(*Npc), 1.f);
    Test.TestTrue(TEXT("The hungry fetch what feeds everybody"), bCarried && !Fixture.Living->GetWorldItems()->Find(Meat));
    return Test.TestEqual(TEXT("And hand it in"), Study.Count(*Npc, MeatFile), 0);
}

/** Nobody brings down a deer with bare hands. What the deer yields has to make a weapon worth fetching. */
bool ExerciseHunt(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    const auto Npc = Study.Spawn();
    if (!Test.TestTrue(TEXT("Somebody in a famine"), Npc && Study.SetFood(0.f, true))) return false;
    Study.SetGreed(*Npc, 0.f);
    Study.Tuning.WearWeight = 0.f;
    Study.SetHunger(*Npc, 1.f);
    const auto Sword = Study.Drop(SwordFile, 1, FVector(0., 300., 0.));
    Study.Live(5.);
    Test.TestTrue(TEXT("They have no use for a sword"), Sword.IsValid() && Fixture.Living->GetWorldItems()->Find(Sword));

    const auto Deer = Fixture.PlaceWild(TEXT("Npc.Kind.Deer"), *Study.Middle + FVector(600., 0., 0.));
    if (!Test.TestTrue(TEXT("A deer"), Deer.IsSet())) return false;
    Fixture.World->GetSubsystem<UMythicPopulationCensusSubsystem>()->SyncEntity(*Fixture.Manager, Deer);
    const auto DeerId = Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Deer).GetEntityId();
    FString Reasons;
    for (int32 Second = 0; Second < 20 && Study.Read<FMythicNpcFightFragment>(*Npc).Focus != DeerId; ++Second) {
        Study.SetHunger(*Npc, 1.f);
        Study.Live(1.);
        for (const auto& Line : Study.Brain.ExplainErrands(Npc->Id)) Reasons += TEXT("\n") + Line;
    }
    Test.AddInfo(TEXT("What they weighed up:") + Reasons);
    Test.TestEqual(TEXT("The deer gives them a use for it"), Study.Count(*Npc, SwordFile), 1);
    return Test.TestTrue(TEXT("And they hunt"), Study.Read<FMythicNpcFightFragment>(*Npc).Focus == DeerId);
}

/** Nobody tells them to ride. The mount stands there, and what they want is far away. */
bool ExerciseRiding(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    auto& Domestic = *Fixture.Living->GetDomesticPopulation();
    const auto Npc = Study.Spawn();
    const UMythicNpcKindDefinition* Kind = nullptr;
    for (const auto& Entry : MythicNpcSpawner::GetKinds().Definitions) {
        if (Entry && Entry->Riding.IsRideable()) Kind = Entry.Get();
    }
    if (!Test.TestTrue(TEXT("An NPC and a kind that carries people"), Npc && Kind)) return false;
    const FVector Stable = *Study.Middle + FVector(500., 0., 0.);
    const auto MountId = Domestic.PlaceMount(FGuid::NewGuid(), Kind->Profile.KindTag, FTransform(Stable));
    const auto Mount = Domestic.Find(MountId);
    if (!Test.TestTrue(TEXT("A mount that belongs to nobody"), Mount.IsSet())) return false;
    MythicNpcSpawner::ActivateAgents(*Fixture.Manager, *Fixture.Living, {{Mount, Stable}});

    const auto Near = Study.Drop(SwordFile, 1, FVector(0., 600., 0.));
    Study.Tuning.RideSaving = 5.f;
    bool bRode = false;
    Study.Live(8., [&](const FThinker& Walker) {
        bRode |= Domestic.IsRiding(Walker.Entity);
        return true;
    });
    Test.TestTrue(TEXT("They walk to something close by"), !bRode && Near.IsValid() && Study.Count(*Npc, SwordFile) == 1);

    const float OnFoot = Study.Read<FMythicNpcAgentFragment>(*Npc).TopSpeed();
    const float Eyes = Study.Read<FMythicCombatCapsuleFragment>(*Npc).CenterHeightOffset;
    const FVector Far(9000., 0., 0.);
    FMythicFactionData Side;
    if (!Test.TestTrue(TEXT("Food of their own far away"), Fixture.Living->GetFactionDatabase()->GetFaction(Study.Faction, Side)
        && Study.PlaceFood(7, Side.FactionTag, Far).IsValid())) return false;
    ++Study.Read<FMythicScheduleFragment>(*Npc).HomeCell.X;
    Study.SetHunger(*Npc, 1.f);
    FString Reasons;
    float Ridden = 0.f, Seated = 0.f;
    bool bTogether = false, bShown = false, bTaken = false, bClear = false;
    const auto& Views = *Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    for (int32 Second = 0; Second < 40 && Study.FindHunger(*Npc) >= 1.f; ++Second) {
        Study.Live(1., [&](const FThinker& Walker) {
            const auto Doing = Study.Brain.DescribeErrand(Walker.Id);
            if (!Reasons.EndsWith(Doing)) Reasons += TEXT("\n") + Doing;
            if (!Domestic.IsRiding(Walker.Entity)) return true;
            Ridden = Study.Read<FMythicNpcAgentFragment>(Walker).RouteSpeed();
            Seated = Study.Read<FMythicCombatCapsuleFragment>(Walker).CenterHeightOffset;
            bTaken = !Domestic.AvailableMount(Mount, FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid()), Stable, false);
            bClear = !Fixture.Manager->DoesEntityHaveElement<FMassInNavigationObstacleGridTag>(Mount);
            const auto* View = Views.Find(Walker.Entity);
            bShown |= View && View->Frame.bSeated && View->Seat.Z > 0.;
            // One step on the way shows whether the mount comes along.
            auto& Pose = Study.Read<FTransformFragment>(Walker).GetMutableTransform();
            if (Pose.GetLocation().Equals(*Study.Middle + Far * .5, 1.)) return true;
            Pose.SetLocation(*Study.Middle + Far * .5);
            Domestic.FollowRiders(*Fixture.Manager);
            bTogether |= Fixture.Manager->GetFragmentDataChecked<FTransformFragment>(Mount).GetTransform().GetLocation().Equals(Pose.GetLocation(), 1.);
            return false;
        });
    }
    Test.AddInfo(TEXT("Its errands:") + Reasons);
    Test.TestTrue(TEXT("They ride to something far away, as fast as the mount"), Ridden > OnFoot && Seated > Eyes);
    Test.TestTrue(TEXT("The mount goes along, and everybody sees them on it"), bTogether && bShown);
    Test.TestTrue(TEXT("Nobody else can take it meanwhile"), bTaken);
    Test.TestTrue(TEXT("Its rider does not step around it"), bClear);
    Test.TestTrue(TEXT("They get what they came for"), Study.FindHunger(*Npc) < 1.f);
    const auto& Legs = Study.Read<FMythicNpcAgentFragment>(*Npc);
    Test.TestTrue(TEXT("They got down and are on foot again"), !Domestic.IsRiding(Npc->Entity) && Legs.TopSpeed() == OnFoot
        && FMath::IsNearlyEqual(Study.Read<FMythicCombatCapsuleFragment>(*Npc).CenterHeightOffset, Eyes, 0.1f));
    const auto& Home = Fixture.Manager->GetFragmentDataChecked<FMythicNpcAgentFragment>(Mount);
    Test.TestTrue(TEXT("The mount goes home"), Home.bTravel && Home.Destination.Equals(Stable, 1.)
        && !Fixture.Manager->DoesEntityHaveElement<FMythicRiddenTag>(Mount));
    Test.TestTrue(TEXT("Others step around it again"),
        Fixture.Manager->DoesEntityHaveElement<FMassNavigationObstacleGridCellLocationFragment>(Mount));

    const auto Rider = FMythicParticipant::Find(*Fixture.World, Npc->Id);
    if (!Test.TestTrue(TEXT("They mount again"), Rider && Rider->CanRide() && Rider->Ride(Mount, *Kind) && !Rider->CanRide())) return false;
    Study.Read<FMythicNpcAgentFragment>(*Npc).bEngaged = true;
    Domestic.FollowRiders(*Fixture.Manager);
    return Test.TestTrue(TEXT("A fight takes them out of the saddle"), !Domestic.IsRiding(Npc->Entity)
        && !Fixture.Manager->DoesEntityHaveElement<FMythicRiddenTag>(Mount));
}

/** The same goods, first in peace and then while running from something. */
bool ExerciseThreat(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    const auto Npc = Study.Spawn();
    if (!Test.TestTrue(TEXT("An NPC"), Npc.IsSet())) return false;
    Study.SetGreed(*Npc, 1.f);
    Study.SetHunger(*Npc, 1.f);
    const auto Weigh = [&](const TCHAR* File, int32 Count) {
        const auto Rules = FMythicWorthRules::Read(*Fixture.Living, Npc->Id);
        return Rules ? Rules->Weigh(*FStorageStudy::LoadItem(File), Count, {}) : -1.f;
    };
    const float Food = Weigh(FoodFile, 1), Goods = Weigh(MetalFile, 20), Weapon = Weigh(SwordFile, 1);
    Test.TestTrue(TEXT("Everything is worth something in peace"), Food > 0.f && Goods > 0.f && Weapon > 0.f);

    Study.Read<FMythicNpcAgentFragment>(*Npc).bEscaping = true;
    Test.TestTrue(TEXT("Nobody eats or picks up valuables while they run"), Weigh(FoodFile, 1) == 0.f && Weigh(MetalFile, 20) == 0.f);
    Test.TestTrue(TEXT("A weapon is worth more to them"), Weigh(SwordFile, 1) > Weapon);
    auto& Body = Study.Read<FMythicConditionFragment>(*Npc).Values;
    Body.Health.Value = Body.MaxHealth * .5f;
    return Test.TestTrue(TEXT("Whatever heals still counts for the wounded"), Weigh(PotionFile, 1) > 0.f && Weigh(FoodFile, 1) > 0.f);
}

/** Somebody they knew died beside a field, with a sword on them and no grave of their own. */
bool ExerciseBody(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    const auto Npc = Study.Spawn();
    const auto Friend = Study.Spawn();
    if (!Test.TestTrue(TEXT("Two people"), Npc && Friend)) return false;
    Study.SetGreed(*Npc, 1.f);
    Study.Read<FMythicPersonalityFragment>(*Npc).VentWeights[static_cast<int32>(EMythicVentChannel::Tend)] = 1.f;
    Study.Everyone.Pop();
    const FVector Field = Study.FindFeet(*Friend);
    const auto Body = Fixture.LayBody(Friend->Entity);
    auto* Pockets = Fixture.Living->GetStorage()->Open(Body);
    if (!Test.TestTrue(TEXT("A body with a sword"), Pockets && Pockets->AddToAnySlot(Study.Make(SwordFile, 1)) == 1)) return false;
    Pockets->PutAwayIfUnused();
    if (!Test.TestTrue(TEXT("A field to bury them in"), LoadErrandAction(TEXT("Bury"))
        && Study.Place(*NewObject<UMythicFarmPlotComponent>(), 1, TEXT("DA_Identity_Grave"), Field - *Study.Middle).IsValid())) return false;

    for (int32 Second = 0; Second < 30 && Fixture.Living->GetCorpses()->Find(Body); ++Second) Study.Live(1.);
    return Test.TestTrue(TEXT("They lay their friend to rest"), !Fixture.Living->GetCorpses()->Find(Body));
}

/** A stranger was armed, so there may be something to take. */
bool ExerciseLooting(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    const auto Npc = Study.Spawn();
    if (!Test.TestTrue(TEXT("An NPC"), Npc.IsSet())) return false;
    Study.SetGreed(*Npc, 1.f);
    const auto Body = Fixture.LayBody(*Study.Middle + FVector(400., 0., 0.));
    auto* Pockets = Fixture.Living->GetStorage()->Open(Body);
    if (!Test.TestTrue(TEXT("A body with a sword"), Pockets && Pockets->AddToAnySlot(Study.Make(SwordFile, 1)) == 1)) return false;
    Pockets->PutAwayIfUnused();
    for (int32 Second = 0; Second < 20 && !Study.Count(*Npc, SwordFile); ++Second) Study.Live(1.);
    return Test.TestEqual(TEXT("They search the body and take the sword"), Study.Count(*Npc, SwordFile), 1);
}

/** The way is blocked by a locked door. Its key lies on the near side. */
bool ExerciseDoor(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    const auto Npc = Study.Spawn();
    if (!Test.TestTrue(TEXT("An NPC"), Npc.IsSet())) return false;
    const FVector Gate(300., 0., 0.);
    auto* Lock = NewObject<UMythicSwitchComponent>();
    Lock->UseAction = LoadErrandAction(TEXT("Open"));
    Lock->bLocked = true;
    Lock->Key = FStorageStudy::LoadItem(TimberFile)->ItemType;
    const auto Door = Study.Place(*Lock, 1, TEXT("DA_Identity_Grave"), Gate);
    auto* Leaf = NewObject<UMythicMovingPartComponent>(Fixture.World->SpawnActor<AActor>());
    Leaf->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    Leaf->Moved = FTransform(FVector(0., 300., 0.));
    Leaf->SetWorldLocation(*Study.Middle + Gate);
    Leaf->SetCollisionProfileName(TEXT("BlockAll"));
    Leaf->RegisterComponent();
    auto& Parts = *Fixture.World->GetSubsystem<UMythicMovingPartSubsystem>();
    const auto Switch = Door.GetAuthorityGuid();
    Parts.Add(*Leaf, Switch);
    const auto& Switches = *Fixture.Living->GetSwitches();
    const auto IsOpen = [&] { return Switches.GetUsed().Contains(Switch); };

    const auto Sword = Study.Drop(SwordFile, 1, FVector(600., 0., 0.));
    if (!Test.TestTrue(TEXT("Something worth having behind the door"), Door.IsValid() && Sword.IsValid())) return false;
    const auto Walk = [&](double Seconds) {
        Study.Live(Seconds, [&](const FThinker& Walker) {
            auto& Agent = Study.Read<FMythicNpcAgentFragment>(Walker);
            if (IsOpen() || Agent.Destination.X < Study.Middle->X + Gate.X) return true;
            // What the path processor does with somebody in front of a closed door.
            Study.Read<FTransformFragment>(Walker).GetMutableTransform().SetLocation(*Study.Middle + Gate - FVector(150., 0., 0.));
            if (Agent.LockedOutUntil > UMythicClockSubsystem::Now(*Fixture.World)) Agent.bNoRoute = true;
            else Study.Brain.MeetDoor(Walker.Id, *Study.Middle + Gate);
            return false;
        });
    };
    Walk(10.);
    Test.TestTrue(TEXT("Without the key they give up"), !IsOpen() && Fixture.Living->GetWorldActions()->CountClaims() == 0
        && Fixture.Living->GetWorldItems()->Find(Sword));

    if (!Test.TestTrue(TEXT("The key turns up"), Study.Drop(TimberFile, 1, FVector(-300., 0., 0.)).IsValid())) return false;
    Walk(30.);
    Parts.Remove(*Leaf);
    Test.TestTrue(TEXT("They fetch it because of the door, and open it"), IsOpen());
    return Test.TestEqual(TEXT("And get what they wanted"), Study.Count(*Npc, SwordFile), 1);
}

/** Somebody who was told where something lies goes there, and finds out for themselves whether it still does. */
bool ExerciseRemembering(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    auto& Minds = *Fixture.Living->GetMinds();
    const auto Scout = Study.Spawn();
    const auto Sword = Scout ? Study.Drop(SwordFile, 1, FVector(400., 0., 0.)) : FMythicEntityId();
    if (!Test.TestTrue(TEXT("Somebody near a sword"), Sword.IsValid())) return false;
    Study.Live(2., [](const FThinker&) { return false; });
    const auto FindPlace = [&](const FThinker& Npc) -> const FMythicKnownPlace* {
        const auto* Mind = Minds.Find(Npc.Id);
        return Mind ? Mind->Places.FindByPredicate([&Sword](const auto& Place) { return Place.Subject == Sword; }) : nullptr;
    };
    const auto* Seen = FindPlace(*Scout);
    if (!Test.TestTrue(TEXT("They remember what they saw"), Seen && Seen->Retellings == 0 && Seen->Spot.Equals(*Study.Middle + FVector(400., 0., 0.), 200.))) {
        return false;
    }
    Study.Read<FMythicConditionFragment>(*Scout).Values.Life.Phase = EMythicLifePhase::Dead;

    const auto Far = [&](const FThinker& Npc) {
        const double Sight = Study.Read<FMythicNpcFightFragment>(Npc).Awareness;
        Study.Read<FTransformFragment>(Npc).GetMutableTransform().SetLocation(*Study.Middle - FVector(2. * Sight, 0., 0.));
    };
    const auto Friend = Study.Spawn();
    if (!Friend) return false;
    Far(*Friend);
    Study.Live(3., [](const FThinker&) { return false; });
    Test.TestTrue(TEXT("Out of sight it means nothing to somebody else"), Study.Brain.DescribeErrand(Friend->Id).IsEmpty());
    Test.TestTrue(TEXT("Until they are told"), Minds.Tell(Scout->Id, Friend->Id, UMythicClockSubsystem::Now(*Fixture.World)) > 0
        && FindPlace(*Friend) && FindPlace(*Friend)->Retellings == 1);
    Study.Live(3., [](const FThinker&) { return false; });
    Test.TestTrue(TEXT("Then they set out for it"), !Study.Brain.DescribeErrand(Friend->Id).IsEmpty()
        && !Fixture.Living->GetWorldActions()->FindClaim(Friend->Id));
    Study.Live(5.);
    Test.TestTrue(TEXT("They have it and stop looking for it"), Study.Count(*Friend, SwordFile) == 1 && !FindPlace(*Friend));

    const auto Late = Study.Spawn();
    if (!Late) return false;
    Far(*Late);
    Minds.Tell(Scout->Id, Late->Id, UMythicClockSubsystem::Now(*Fixture.World));
    Study.Live(3., [](const FThinker&) { return false; });
    Test.TestFalse(TEXT("Old news sends the next one off too"), Study.Brain.DescribeErrand(Late->Id).IsEmpty());
    Study.Live(5.);
    return Test.TestTrue(TEXT("They find it gone and give up"), Study.Count(*Late, SwordFile) == 0 && !FindPlace(*Late)
        && Study.Brain.DescribeErrand(Late->Id).IsEmpty());
}

/** Nobody sends them. The loss makes the grave worth a visit, and the visit helps. */
bool ExerciseMourning(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FErrandStudy Study(Fixture);
    auto& Living = *Fixture.Living;
    const auto Npc = Study.Spawn();
    if (!Npc) return false;
    const auto Dead = Living.GetPersistentNPCRegistry()->AllocateEntityIdentity(42, EMythicEntityIdentityProvenance::Runtime);
    const double Now = UMythicClockSubsystem::Now(*Fixture.World);
    Living.GetSocialGraph()->AddOrStrengthenEdge(Npc->Id, Dead, EMythicSocialRelation::Family, 1.f, Now, true);
    const FVector Spot = *Study.Middle + FVector(5000., 0., 0.);
    const auto Cell = Living.GetTerritoryGrid()->WorldToCell(Spot);
    FMythicDeathRecord Death(Dead, Study.Faction, MythicTestIdentity::CivilianRole(), Cell);
    Death.IncidentId = FGuid::NewGuid();
    if (!Test.TestTrue(TEXT("They lose somebody"), Death.Publish(Living))) return false;
    UMythicGraves::FRecord Record;
    Record.Name = TEXT("Aldric");
    Record.DiedAt = Death.WorldTime;
    Record.Place = Spot;
    Living.GetGraves()->Bury(Dead, Record, Cell);
    const auto Grief = [&] {
        return Living.GetMinds()->ReadFeelings(Npc->Id, UMythicClockSubsystem::Now(*Fixture.World))[EMythicPressureChannel::Grief];
    };
    Study.Read<FMythicPersonalityFragment>(*Npc).VentWeights[static_cast<int32>(EMythicVentChannel::Fight)] = 1.f;
    const auto FindRevenge = [&] {
        float Most = 0.f;
        for (int32 Second = 0; Second < 10; ++Second) {
            Study.Live(1.);
            Most = FMath::Max(Most, FMythicErrandTestAccess::FindScore(Study.Brain, Npc->Entity, EMythicDesireType::Avenge));
        }
        return Most;
    };
    Test.TestEqual(TEXT("They cannot take revenge without knowing on whom"), FindRevenge(), 0.f);
    const auto* Mind = Living.GetMinds()->Find(Npc->Id);
    const auto* Known = Mind ? Mind->Beliefs.FindByPredicate([&Dead](const auto& Row) { return Row.Subject == Dead; }) : nullptr;
    if (!Test.TestNotNull(TEXT("They remember the death"), Known)) return false;
    auto Fact = *Known;
    Fact.Culprit = MythicTestIdentity::MakePerson(9);
    Living.GetMinds()->Learn(Npc->Id, Fact, UMythicClockSubsystem::Now(*Fixture.World));
    Test.TestTrue(TEXT("Then they hear who did it"), FindRevenge() > 0.f);

    auto& Clock = *Fixture.World->GetSubsystemChecked<UMythicClockSubsystem>();
    Clock.Restore(Clock.GetWorldTime() + 10. * UMythicDecisionSettings::Get().Utility.AlarmHalfLifeSeconds);
    const float Before = Grief();
    Study.Live(5.);
    Test.TestTrue(TEXT("At work or at rest they do not go"), Before > 0.f && Grief() > 0.9f * Before);
    Study.Read<FMythicScheduleFragment>(*Npc).Phase = EMythicSchedulePhase::Social;
    for (const auto& Line : Study.Brain.ExplainErrands(Npc->Id)) Test.AddInfo(Line);
    Study.Live(10.);
    Test.TestTrue(TEXT("In their free time they visit the grave, which eases the grief"), Grief() < 0.9f * Before);
    return Test.TestTrue(TEXT("They stood at the stone"), FVector::Dist2D(Study.FindFeet(*Npc), Spot) < 500.);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandMakingTest, "Mythic.Decision.Errand.Makes",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandMakingTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseMaking);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandLongSearchTest, "Mythic.Decision.Errand.LooksOn",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandLongSearchTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseLongSearch);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandSharingTest, "Mythic.Decision.Errand.Shares",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandSharingTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseSharing);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandHungerTest, "Mythic.Decision.Errand.Hungers",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandHungerTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseHunger);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandTheftTest, "Mythic.Decision.Errand.Steals",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandTheftTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseTheft);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandDemandTest, "Mythic.Decision.Errand.WaitsForAnswer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandDemandTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseDemand);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandFamineTest, "Mythic.Decision.Errand.Feeds",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandFamineTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseFamine);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandHuntTest, "Mythic.Decision.Errand.Hunts",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandHuntTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseHunt);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandRideTest, "Mythic.Decision.Errand.Rides",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandRideTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseRiding);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandThreatTest, "Mythic.Decision.Errand.Flees",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandThreatTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseThreat);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandBurialTest, "Mythic.Decision.Errand.Buries",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandBurialTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseBody);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandFindTest, "Mythic.Decision.Errand.FindsBodies",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandFindTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseFindingBody);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandLookTest, "Mythic.Decision.Errand.LooksInto",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandLookTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseLookingInto);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandLootTest, "Mythic.Decision.Errand.Searches",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandLootTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseLooting);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandDoorTest, "Mythic.Decision.Errand.Unlocks",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandDoorTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseDoor);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandMemoryTest, "Mythic.Decision.Errand.Remembers",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandMemoryTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseRemembering);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandMourningTest, "Mythic.Decision.Errand.Mourns",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandMourningTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseMourning);
}
#endif
