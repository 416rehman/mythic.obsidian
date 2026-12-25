#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Itemization/Conversion/ConversionSubsystem.h"
#include "Itemization/Conversion/MythicStationComponent.h"
#include "Itemization/Inventory/Fragments/Passive/PlaceableFragment.h"
#include "Itemization/Inventory/Fragments/Passive/SeedFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Itemization/Loot/MythicWorldItems.h"
#include "Itemization/MythicTags_Conversion.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Itemization/Storage/MythicStorageComponent.h"
#include "Itemization/Storage/MythicWorldStorage.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicCharacter_Player.h"
#include "Rewards/ItemReward.h"
#include "Settings/MythicDirectorSettings.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Hunting/MythicSpoorTestAccess.h"
#include "Tests/Interaction/MythicActionStudy.h"
#include "Tests/Itemization/MythicStorageStudy.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Death/MythicCorpses.h"
#include "World/Death/MythicGraves.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Farming/MythicCropDefinition.h"
#include "World/Farming/MythicFarmPlotComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Props/MythicPlacedProps.h"
#include "World/Sites/MythicWorldSites.h"
#include "World/Switches/MythicSwitchComponent.h"

namespace {
constexpr const TCHAR* ItemFolder = TEXT("/Game/Mythic/Itemization/ItemDefinitions/");

UMythicContextActionDefinition* LoadWorldAction(const TCHAR* Name) {
    return LoadObject<UMythicContextActionDefinition>(nullptr,
        *FString::Printf(TEXT("/Game/Mythic/Interaction/ContextActions/Definitions/DA_Action_%s.DA_Action_%s"), Name, Name));
}

UItemDefinition* LoadWorldItem(const TCHAR* Path) {
    return LoadObject<UItemDefinition>(nullptr, *(ItemFolder + FString(Path) + TEXT(".") + FPaths::GetBaseFilename(Path)));
}

struct FGoodsInHand {
    const TCHAR* Path;
    int32 Count;
};

/** Hands the same thing in the same state to a player and to an NPC, and compares what comes of it. */
struct FSameActionsStudy {
    /** Makes a fresh copy of the thing for one of them. */
    using FMake = TFunctionRef<FMythicEntityId(const FMythicEntityId& User, const FVector& Place)>;

    struct FAttempt {
        const TCHAR* What;
        TArray<FGoodsInHand> Goods = {};
        /** What they do with it. None only compares what is offered. */
        const TCHAR* Action = nullptr;
        FMythicActionChoice Choice = {};
        bool bWorks = true;
    };

    FSameActionsStudy(FAutomationTestBase& InTest, FMythicNpcTestWorld& InFixture) : Test(InTest), Fixture(InFixture) {}

    bool Start() {
        if (!Fixture.SpawnWearer(Test)) return false;
        Npc = Fixture.Place(MythicTestIdentity::CivilianRole());
        PlayerId = Fixture.Player->GetPersistentEntityId();
        NpcId = Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Npc).GetEntityId();
        return Test.TestTrue(TEXT("A player and an NPC"), Act(PlayerId) && Act(NpcId));
    }

    TUniquePtr<FMythicParticipant> Act(const FMythicEntityId& Id) const { return FMythicActionStudy(*Fixture.Living, Id).Act(); }

    UMythicItemInstance* MakeItem(const TCHAR* Path, int32 Count) const {
        return Fixture.World->GetSubsystemChecked<UMythicLootManagerSubsystem>()->Create(LoadWorldItem(Path), Count, nullptr, 1);
    }

    FMythicEntityId PutSite(UMythicSiteComponent& Settings, const FVector& Place) {
        Kept.Emplace(&Settings);
        // The look of a grave stands in for everything, because a site takes any identity.
        Settings.Identity = TSoftObjectPtr<UMythicEntityIdentityDefinition>(
            FSoftObjectPath(TEXT("/Game/Mythic/World/Entity/Identity/DA_Identity_Grave.DA_Identity_Grave")));
        FMythicSiteSpot Spot;
        Spot.Id = FGuid::NewGuid();
        Spot.Pose = FTransform(Place);
        Spot.Anchor = Place;
        const auto Id = UMythicWorldSites::MakeId(Spot.Id);
        auto& Sites = *Fixture.Living->GetSites();
        return Sites.Add(Settings, Spot) && Sites.Show(*Fixture.Manager, Id) ? Id : FMythicEntityId();
    }

    void Compare(const FAttempt& Attempt, FMake Make) {
        // Each round gets its own ground, so that nothing from an earlier one is in reach.
        const FVector Ground(0., 5000. * ++Round, 0.);
        const auto ByPlayer = Try(PlayerId, Ground, Attempt, Make);
        const auto ByNpc = Try(NpcId, Ground + FVector(20000., 0., 0.), Attempt, Make);
        Test.TestEqual(FString::Printf(TEXT("%s: the same for both"), Attempt.What), ByNpc, ByPlayer);
        Test.TestTrue(FString::Printf(TEXT("%s: something is offered"), Attempt.What), !ByPlayer.StartsWith(TEXT("Nothing")));
        if (Attempt.Action) {
            Test.TestEqual(FString::Printf(TEXT("%s: %s"), Attempt.What, *ByPlayer), ByPlayer.Contains(TEXT("It works")), Attempt.bWorks);
        }
    }

private:
    void Stand(const FMythicEntityId& Id, const FVector& Place) const {
        if (Id == PlayerId) Fixture.Pawn->SetActorLocation(Place);
        else Fixture.Manager->GetFragmentDataChecked<FTransformFragment>(Npc).GetMutableTransform().SetLocation(Place);
    }

    void EmptyPack(const FMythicEntityId& Id) const {
        const auto User = Act(Id);
        TArray<FMythicCarriedStack> Stacks;
        User->VisitCarried([&Stacks](const auto& Stack) {
            Stacks.Add(Stack);
            return true;
        });
        for (const auto& Stack : Stacks) User->Consume(Stack, Stack.Quantity);
    }

    FString ListPack(const FMythicEntityId& Id) const {
        TMap<FString, int32> Totals;
        Act(Id)->VisitCarried([&Totals](const auto& Stack) {
            Totals.FindOrAdd(Stack.Definition->GetName()) += Stack.Quantity;
            return true;
        });
        Totals.KeySort(TLess<FString>());
        return FString::JoinBy(Totals, TEXT(", "), [](const auto& Row) { return FString::Printf(TEXT("%d %s"), Row.Value, *Row.Key); });
    }

    static FString ListOffers(TConstArrayView<FMythicWorldActionOffer> Offers) {
        TArray<FString> Lines;
        for (const auto& Offer : Offers) {
            Lines.Add(FString::Printf(TEXT("%s %s [%s, needs %d, gives %d, rounds %d]"), *Offer.Definition->ActionTag.ToString(),
                *Offer.Choice.ToString(), Offer.IsAvailable() ? TEXT("free") : *Offer.Refusal.ToString(), Offer.Missing.Num(),
                Offer.Effect.Goods.Num(), Offer.Effect.Rounds));
        }
        Lines.Sort();
        return Lines.IsEmpty() ? TEXT("Nothing") : FString::Join(Lines, TEXT("; "));
    }

    FString Try(const FMythicEntityId& Id, const FVector& Place, const FAttempt& Attempt, FMake Make) const {
        FMythicActionStudy Study(*Fixture.Living, Id);
        EmptyPack(Id);
        for (const auto& Goods : Attempt.Goods) {
            auto* Item = MakeItem(Goods.Path, Goods.Count);
            if (!Item || Act(Id)->Keep(*Item) < Goods.Count) return FString::Printf(TEXT("Nothing: %s is not in the pack"), Goods.Path);
        }
        Stand(Id, Place);
        const auto Subject = Make(Id, Place);
        auto Report = ListOffers(Study.Gather(Subject));
        TArray<FMythicWorldActionOffer> Choices;
        Study.Actions.GatherChoices(*Act(Id), Subject, Choices);
        if (!Choices.IsEmpty()) Report += TEXT(". Choices: ") + ListOffers(Choices);
        if (Attempt.Action) {
            const bool bDone = Study.Do(Subject, LoadWorldAction(Attempt.Action)->ActionTag, Attempt.Choice);
            Report += bDone ? TEXT(". It works") : TEXT(". Refused: ") + Study.Failure.ToString();
            Report += TEXT(". Carries ") + ListPack(Id);
        }
        Study.Actions.Release(Id);
        return Report;
    }

public:
    FAutomationTestBase& Test;
    FMythicNpcTestWorld& Fixture;
    FMassEntityHandle Npc;
    FMythicEntityId PlayerId;
    FMythicEntityId NpcId;

private:
    int32 Round = 0;
    TArray<TStrongObjectPtr<UMythicSiteComponent>> Kept;
};

bool ExerciseSameActions(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FlushAsyncLoading();
    FSameActionsStudy Study(Test, Fixture);
    if (!Study.Start()) return false;
    auto& Living = *Fixture.Living;

    Study.Compare({.What = TEXT("Goods on the ground"), .Action = TEXT("WorldItemPickup")}, [&](const auto&, const FVector& Place) {
        auto* Item = Study.MakeItem(TEXT("Materials/Wood"), 3);
        const auto Id = Living.GetWorldItems()->Drop(*Item, Place, nullptr);
        Item->Destroy();
        return Id;
    });

    const auto Lever = [&](bool bLocked, bool bUsesUpKey) {
        return [&Study, bLocked, bUsesUpKey](const auto&, const FVector& Place) {
            auto* Switch = NewObject<UMythicSwitchComponent>();
            Switch->UseAction = LoadWorldAction(TEXT("Open"));
            Switch->ReturnAction = LoadWorldAction(TEXT("Close"));
            Switch->bLocked = bLocked;
            Switch->bUsesUpKey = bUsesUpKey;
            Switch->Key = LoadWorldItem(TEXT("Materials/Wood"))->ItemType;
            return Study.PutSite(*Switch, Place);
        };
    };
    Study.Compare({.What = TEXT("A door"), .Action = TEXT("Open")}, Lever(false, false));
    Study.Compare({.What = TEXT("A locked door"), .Action = TEXT("Open"), .bWorks = false}, Lever(true, false));
    Study.Compare({.What = TEXT("A locked door and its key"), .Goods = {{TEXT("Materials/Wood"), 2}}, .Action = TEXT("Open")}, Lever(true, true));

    Study.Compare({.What = TEXT("A body")}, [&](const auto&, const FVector& Place) {
        const auto Id = Fixture.LayBody(Place);
        auto* Pockets = Living.GetStorage()->Open(Id);
        if (!Pockets || Pockets->AddToAnySlot(Study.MakeItem(TEXT("Materials/Wood"), 1)) <= 0) return FMythicEntityId();
        Pockets->PutAwayIfUnused();
        return Id;
    });
    Study.Compare({.What = TEXT("The body of somebody with a trade")}, [&](const auto&, const FVector& Place) {
        const auto Id = Fixture.LayBody(Place);
        auto* Pockets = Living.GetStorage()->Open(Id);
        if (!Pockets || Pockets->AddToAnySlot(Study.MakeItem(TEXT("Materials/Wood"), 1)) <= 0) return FMythicEntityId();
        Pockets->PutAwayIfUnused();
        const auto Search = FMythicActionStudy(Living, Study.NpcId).Gather(Id);
        Test.TestTrue(TEXT("Their clothes tell what they may have on them"),
            Search.ContainsByPredicate([](const auto& Offer) { return !Offer.Effect.Goods.IsEmpty(); }));
        return Id;
    });
    Study.Compare({.What = TEXT("A gravestone"), .Action = TEXT("Read")}, [&](const auto&, const FVector& Place) {
        const auto Id = Fixture.LayBody(Place);
        UMythicGraves::FRecord Death;
        Death.Name = TEXT("Aldric");
        Death.DiedAt = 1.;
        Death.Place = Place;
        Living.GetGraves()->Bury(Id, Death, Living.GetTerritoryGrid()->WorldToCell(Place));
        Living.GetCorpses()->Remove(Id);
        return Id;
    });

    auto& Tracks = GetMutableDefault<UMythicDirectorSettings>()->Spoor;
    const TGuardValue<FMythicSpoorConfig> RestoreTracks(Tracks, Tracks);
    Tracks.Tracks = TSoftObjectPtr<UMythicEntityIdentityDefinition>(
        FSoftObjectPath(TEXT("/Game/Mythic/World/Entity/Identity/DA_Identity_Grave.DA_Identity_Grave")));
    Living.GetSpoor()->Initialize(Living);
    const auto Quarry = Fixture.Place(MythicTestIdentity::CivilianRole(), EMythicEntityIdentityProvenance::Runtime, FVector(-3000., 0., 0.));
    Study.Compare({.What = TEXT("Tracks"), .Action = TEXT("Read")}, [&](const auto&, const FVector& Place) {
        const auto Id = FMythicSpoorTestAccess::Leave(*Living.GetSpoor(), Quarry, Place);
        Living.GetSites()->Show(*Fixture.Manager, Id);
        return Id;
    });

    Study.Compare({.What = TEXT("A chest")}, [&](const auto&, const FVector& Place) {
        auto* Chest = NewObject<UMythicStorageComponent>();
        Chest->OpenAction = LoadWorldAction(TEXT("Open"));
        Chest->Slots = FStorageStudy::MakeSlots(*Chest, 4);
        return Study.PutSite(*Chest, Place);
    });

    if (!Test.TestTrue(TEXT("The recipes load"), Fixture.Game->GetSubsystem<UConversionSubsystem>()->AreRecipesReady())) return false;
    const auto Bench = [&Study](const auto&, const FVector& Place) {
        auto* Station = NewObject<UMythicStationComponent>();
        Station->OpenAction = LoadWorldAction(TEXT("Craft"));
        Station->Slots = FStorageStudy::MakeSlots(*Station, 4);
        Station->StationTags.AddTag(ITEMIZATION_STATION_CRAFTINGBENCH);
        return Study.PutSite(*Station, Place);
    };
    const auto Axe = FGameplayTag::RequestGameplayTag(TEXT("Itemization.Recipe.IronAxe"));
    Study.Compare({.What = TEXT("A bench without materials"), .Action = TEXT("Craft"), .Choice = {Axe}, .bWorks = false}, Bench);
    Study.Compare({.What = TEXT("A bench with materials"), .Goods = {{TEXT("Materials/Metal"), 2}, {TEXT("Materials/Wood"), 7}},
        .Action = TEXT("Craft"), .Choice = {Axe}}, Bench);

    auto* Crop = NewObject<UMythicCropDefinition>();
    Crop->StageDurations = {1000.f, 1000.f};
    for (const TCHAR* Mesh : {TEXT("/Engine/BasicShapes/Cone.Cone"), TEXT("/Engine/BasicShapes/Cube.Cube"), TEXT("/Engine/BasicShapes/Sphere.Sphere")}) {
        Crop->StageMeshes.Emplace(FSoftObjectPath(Mesh));
    }
    auto* Yield = NewObject<UItemReward>(Crop);
    Yield->Item = LoadWorldItem(TEXT("Materials/Wood"));
    Crop->HarvestRewards.ItemReward = Yield;
    auto* Seed = LoadWorldItem(TEXT("Consumables/Apple"));
    auto* Part = NewObject<USeedFragment>(Seed);
    Part->Crop = Crop;
    Seed->Fragments.Add(Part);
    ON_SCOPE_EXIT { Seed->Fragments.Remove(Part); };
    const auto Field = [&Study](const auto&, const FVector& Place) { return Study.PutSite(*NewObject<UMythicFarmPlotComponent>(), Place); };
    Study.Compare({.What = TEXT("Bare soil without a seed"), .Action = TEXT("Plant"), .bWorks = false}, Field);
    Study.Compare({.What = TEXT("Bare soil with seeds"), .Goods = {{TEXT("Consumables/Apple"), 1}}, .Action = TEXT("Plant")}, Field);

    const auto* Kit = UItemDefinition::GetFragment<UPlaceableFragment>(LoadWorldItem(TEXT("Deployables/CraftingTable")));
    if (!Test.TestTrue(TEXT("A bench to put down"), Kit && Kit->DeployedActorClass.LoadSynchronous())) return false;
    Study.Compare({.What = TEXT("Their own bench"), .Action = TEXT("PackUp")}, [&](const FMythicEntityId& User, const FVector& Place) {
        return Living.GetPlacedProps()->Place(User, *Study.MakeItem(TEXT("Deployables/CraftingTable"), 1), FTransform(Place));
    });
    Study.Compare({.What = TEXT("The bench of somebody else")}, [&](const auto&, const FVector& Place) {
        const auto Stranger = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
        return Living.GetPlacedProps()->Place(Stranger, *Study.MakeItem(TEXT("Deployables/CraftingTable"), 1), FTransform(Place));
    });
    Study.Compare({.What = TEXT("Their own sheepfold")}, [&](const FMythicEntityId& User, const FVector& Place) {
        return Living.GetDomesticPopulation()->Deploy(User, FTransform(Place));
    });
    Study.Compare({.What = TEXT("Somebody to talk to")}, [&](const auto&, const FVector& Place) {
        const auto Speaker = Fixture.Place(MythicTestIdentity::CivilianRole(), EMythicEntityIdentityProvenance::Runtime, Place);
        return Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Speaker).GetEntityId();
    });
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSameActionsTest, "Mythic.Interaction.SameForEverybody",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSameActionsTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseSameActions);
}
#endif
