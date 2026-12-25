#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/StaticMesh.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Mass/Processors/WitnessPerceptionProcessor.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"
#include "Narrative/MythicNarrativeStateComponent.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicNpcReplication.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Secrets/MythicTags_Secrets.h"
#include "World/Sites/MythicWorldSites.h"
#include "World/Switches/MythicMovingPartComponent.h"
#include "World/Switches/MythicMovingPartSubsystem.h"
#include "World/Switches/MythicSwitchComponent.h"
#include "World/Switches/MythicSwitches.h"
#if WITH_EDITOR
#include "Components/SceneComponent.h"
#include "Engine/Level.h"
#include "Misc/DataValidation.h"
#include "World/Props/MythicPropCellTransformer.h"
#endif

struct FMythicSwitchTestAccess {
    /** Where the one part of a switch stands, as players see it. Far away when it has none. */
    static FTransform FindPart(const UMythicMovingPartSubsystem& Parts, const FGuid& Switch) {
        const auto* Row = Parts.Parts.Find(Switch);
        if (!Row) return FTransform(FVector(UE_BIG_NUMBER));
        const auto& Part = (*Row)[0];
        FTransform Place;
        if (const auto* Own = Part.Own.Get()) Place = Own->GetComponentTransform();
        else Part.Mesh->GetInstanceTransform(Part.Mesh->GetInstanceIndexForId(Part.Instance), Place, true);
        return Place;
    }
};

namespace {
/** The look of a grave stands in for a door, because a switch takes any identity. */
const TSoftObjectPtr<UMythicEntityIdentityDefinition> TestDoor(FSoftObjectPath(TEXT("/Game/Mythic/World/Entity/Identity/DA_Identity_Grave.DA_Identity_Grave")));
const FTransform DoorPlace(FVector(1000., 0., 0.));

UMythicContextActionDefinition* LoadSwitchAction(const TCHAR* Name) {
    return LoadObject<UMythicContextActionDefinition>(nullptr,
        *FString::Printf(TEXT("/Game/Mythic/Interaction/ContextActions/Definitions/DA_Action_%s.DA_Action_%s"), Name, Name));
}

/** One switch in a test world, with its prompt. */
struct FSwitchStudy {
    explicit FSwitchStudy(FMythicNpcTestWorld& InFixture, uint32 Number, FName Mechanism = {}) : Fixture(InFixture) {
        Switch.Reset(NewObject<UMythicSwitchComponent>());
        Switch->Identity = TestDoor;
        Switch->Mechanism = Mechanism;
        Switch->UseAction = Open.Get();
        Switch->ReturnAction = Close.Get();
        Spot.Id = FGuid(Number, 0, 0, 1);
        Spot.Pose = DoorPlace;
        Spot.Anchor = DoorPlace.GetLocation();
        Id = UMythicWorldSites::MakeId(Spot.Id);
    }

    bool Place() {
        auto& Sites = *Fixture.Living->GetSites();
        return Sites.Add(*Switch, Spot) && Sites.Show(*Fixture.Manager, Id);
    }

    FMythicEntityPresentationInstance GetSubject() const {
        const auto* Views = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
        return Views->Find(Fixture.Living->GetSites()->FindView(Id))->Frame.Instance;
    }

    TArray<FMythicContextActionOffer> GetOffers() const {
        TArray<FMythicContextActionOffer> Offers;
        IMythicContextActionProvider::Execute_GatherContextActions(Fixture.Living->GetSwitches(), Fixture.Controller, GetSubject(), Offers);
        return Offers;
    }

    bool Offers(const TStrongObjectPtr<UMythicContextActionDefinition>& Action) const {
        return GetOffers().ContainsByPredicate([&Action](const FMythicContextActionOffer& Offer) {
            return Offer.Definition == Action.Get() && Offer.Availability == EMythicContextActionAvailability::Available;
        });
    }

    bool Use(const TStrongObjectPtr<UMythicContextActionDefinition>& Action) {
        return IMythicContextActionProvider::Execute_ExecuteContextAction(
            Fixture.Living->GetSwitches(), Fixture.Controller, GetSubject(), Action->ActionTag, 0, Failure);
    }

    FMythicNpcTestWorld& Fixture;
    const TStrongObjectPtr<UMythicContextActionDefinition> Open{LoadSwitchAction(TEXT("Open"))};
    const TStrongObjectPtr<UMythicContextActionDefinition> Close{LoadSwitchAction(TEXT("Close"))};
    const TStrongObjectPtr<UMythicContextActionDefinition> Pick{LoadSwitchAction(TEXT("PickLock"))};
    TStrongObjectPtr<UMythicSwitchComponent> Switch;
    FMythicSiteSpot Spot;
    FMythicEntityId Id;
    FGameplayTag Failure;
};

void PreparePart(UMythicMovingPartComponent& Leaf) {
    Leaf.SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    Leaf.SetCollisionProfileName(TEXT("BlockAll"));
    Leaf.Moved = FTransform(FVector(0., 300., 0.));
}

bool ExerciseDoor(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    auto& Parts = *Fixture.World->GetSubsystem<UMythicMovingPartSubsystem>();
    auto& Switches = *Fixture.Living->GetSwitches();
    FSwitchStudy Lever(Fixture, 1, TEXT("Gate"));
    FSwitchStudy Gate(Fixture, 2, TEXT("gate"));
    if (!Test.TestTrue(TEXT("Both stand in the world"), Lever.Place() && Gate.Place())) return false;
    const auto Key = Lever.Switch->FindKey(Lever.Spot.Id);
    Test.TestEqual(TEXT("A mechanism is one switch, however its name is spelled"), Gate.Switch->FindKey(Gate.Spot.Id), Key);

    auto* Prop = Fixture.World->SpawnActor<AActor>();
    auto* Leaf = NewObject<UMythicMovingPartComponent>(Prop);
    PreparePart(*Leaf);
    Leaf->SetWorldTransform(DoorPlace);
    Leaf->RegisterComponent();
    Parts.Add(*Leaf, Key);
    const auto Moved = Leaf->FindPose(DoorPlace, 1.f);

    Fixture.Pawn->SetActorLocation(Moved.GetLocation());
    Test.TestTrue(TEXT("A gate does not close on somebody"), !Lever.Use(Lever.Open)
        && Lever.Failure == CONTEXT_ACTION_REASON_OBSTRUCTED && !Switches.Find(Key));
    Fixture.Pawn->SetActorLocation(FVector::ZeroVector);
    auto* Trigger = NewObject<USphereComponent>(Fixture.Pawn);
    Trigger->SetCollisionProfileName(TEXT("CharacterMesh"));
    Trigger->SetSphereRadius(Moved.GetLocation().Size());
    Trigger->SetupAttachment(Fixture.Pawn->GetRootComponent());
    Trigger->RegisterComponent();
    Test.TestTrue(TEXT("The lever can be pulled, though the player's trigger reaches the gate"), Lever.Use(Lever.Open));
    Test.TestTrue(TEXT("The gate offers the way back"), Gate.Offers(Gate.Close) && !Gate.Offers(Gate.Open));
    Parts.Tick(Leaf->MoveSeconds / 2.f);
    const auto Halfway = FMythicSwitchTestAccess::FindPart(Parts, Key).GetLocation();
    Test.TestTrue(TEXT("The gate takes its time"), Halfway.Y > 0. && Halfway.Y < Moved.GetLocation().Y);
    Parts.Tick(Leaf->MoveSeconds);
    Test.TestTrue(TEXT("The gate arrives"), FMythicSwitchTestAccess::FindPart(Parts, Key).Equals(Moved, .01) && !Parts.IsTickable());

    TArray<uint8> Bytes;
    UMythicSwitches::FCheckpoint Saved;
    FMemoryWriter Writer(Bytes, true);
    if (!Switches.CaptureCheckpoint(Saved)) return false;
    UMythicSwitches::SerializeCheckpoint(Writer, Saved);
    Test.TestTrue(TEXT("The gate can be used too"), Gate.Use(Gate.Close) && Switches.GetUsed().IsEmpty());
    UMythicSwitches::FCheckpoint Loaded;
    FMemoryReader Reader(Bytes, true);
    UMythicSwitches::SerializeCheckpoint(Reader, Loaded);
    if (!Test.TestTrue(TEXT("The save reads back whole"), !Reader.IsError() && Reader.AtEnd())) return false;
    Switches.InstallCheckpoint(MoveTemp(Loaded));
    Test.TestTrue(TEXT("A loaded gate stands open at once"), Switches.GetUsed().Contains(Key)
        && FMythicSwitchTestAccess::FindPart(Parts, Key).Equals(Moved, .01) && !Parts.IsTickable());
    Parts.Remove(*Leaf);
    return true;
}

bool ExerciseLock(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnWearer(Test)) return false;
    auto& Switches = *Fixture.Living->GetSwitches();
    auto* Apple = LoadObject<UItemDefinition>(nullptr, TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/Apple.Apple"));
    if (!Test.TestNotNull(TEXT("An item to use as a key"), Apple)) return false;

    FSwitchStudy Door(Fixture, 1);
    Door.Switch->bLocked = true;
    Door.Switch->bUsesUpKey = true;
    Door.Switch->Key = Apple->ItemType;
    if (!Door.Place()) return false;
    const auto Offers = Door.GetOffers();
    Test.TestTrue(TEXT("A player without the key reads that it is locked"), Offers.Num() == 1
        && Offers[0].Availability == EMythicContextActionAvailability::UnavailableWithReason
        && Offers[0].UnavailableReasonTag == CONTEXT_ACTION_REASON_LOCKED && !Door.Use(Door.Open));
    Fixture.World->GetSubsystem<UMythicLootManagerSubsystem>()->CreateAndGive(Apple, 1, Fixture.Controller, Fixture.Controller);
    auto* Pack = Fixture.Controller->GetInventoryForItemDefinition(Apple);
    if (!Test.TestTrue(TEXT("The player carries one key"), Pack && Pack->GetItemCount(Apple) == 1)) return false;
    Test.TestTrue(TEXT("The key opens it"), Door.Use(Door.Open));
    Test.TestEqual(TEXT("The lock uses the key up"), Pack->GetItemCount(Apple), 0);
    Test.TestTrue(TEXT("It stays unlocked"), Door.Use(Door.Close) && Door.Use(Door.Open));

    FSwitchStudy Gate(Fixture, 2);
    Gate.Switch->bLocked = true;
    Gate.Switch->PickAction = Gate.Pick.Get();
    if (!Gate.Place()) return false;
    constexpr int32 Enough = 100;
    int32 Tries = 0;
    while (Tries < Enough && Gate.Use(Gate.Pick)) ++Tries;
    const auto* Record = Switches.Find(Gate.Spot.Id);
    Test.TestTrue(TEXT("Trying long enough opens it"), Record && Record->bUnlocked && Record->Tries == Tries && Tries < Enough);
    return Test.TestTrue(TEXT("Picking does not open the door itself"), !Record->bUsed && Gate.Offers(Gate.Open));
}

bool ExerciseWitness(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    FMythicFactionId Owner;
    FGameplayTag OwnerTag;
    float Strictest = 0.f;
    Fixture.Living->GetFactionDatabase()->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData& Faction) {
        const float Theft = Faction.Ideology.GetAxis(EMythicMoralAxis::Theft);
        if (Theft >= Strictest) return;
        Strictest = Theft;
        Owner = Id;
        OwnerTag = Faction.FactionTag;
    });
    if (!Test.TestTrue(TEXT("A faction that hates theft"), Owner.IsValid())) return false;

    FSwitchStudy Gate(Fixture, 1);
    Gate.Switch->bLocked = true;
    Gate.Switch->PickAction = Gate.Pick.Get();
    Gate.Switch->Ownership.OwnerFactionTag = OwnerTag;
    if (!Gate.Place()) return false;
    auto* Leaf = NewObject<UMythicMovingPartComponent>(Fixture.World->SpawnActor<AActor>());
    PreparePart(*Leaf);
    // Thin, and too wide and tall to look past.
    Leaf->SetWorldTransform(FTransform(FQuat::Identity, DoorPlace.GetLocation(), FVector(.1, 6., 8.)));
    Leaf->RegisterComponent();
    auto& Parts = *Fixture.World->GetSubsystem<UMythicMovingPartSubsystem>();
    Parts.Add(*Leaf, Gate.Spot.Id);

    const FVector Apart(300., 0., 0.), Aside(0., 100., 0.);
    Fixture.Pawn->SetActorLocation(DoorPlace.GetLocation() - Apart / 2.);
    FMythicEntityId Seeing;
    for (const double Side : {-1., 1.}) {
        const auto Guard = MythicTestIdentity::SpawnNpc(*Fixture.Living, MythicTestIdentity::GuardRole(), Owner, DoorPlace.GetLocation() + Apart * Side + Aside);
        if (!Test.TestTrue(TEXT("A guard on each side"), Fixture.Manager->IsEntityValid(Guard))) return false;
        Fixture.Manager->GetFragmentDataChecked<FTransformFragment>(Guard).GetMutableTransform().SetRotation((-Apart * Side - Aside).ToOrientationQuat());
        if (Side < 0.) Seeing = Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Guard).GetEntityId();
    }
    Fixture.IndexTargets();
    if (!Test.TestTrue(TEXT("The lock can be picked"), Gate.Use(Gate.Pick))) return false;

    auto* Witness = NewObject<UMythicWitnessPerceptionProcessor>(Fixture.World);
    Witness->CallInitialize(Fixture.World, Fixture.Manager->AsShared());
    UE::Mass::FProcessingContext Context(*Fixture.Manager, 0.f);
    UE::Mass::Executor::Run(*Witness, Context);
    const auto* Report = Fixture.World->GetSubsystem<UMythicActionEventSubsystem>()->GetRecentCrimeIncidents().FindByPredicate(
        [&Gate](const FMythicCrimeRecord& Crime) { return Crime.SubjectEntityId == Gate.Id; });
    Parts.Remove(*Leaf);
    if (!Test.TestNotNull(TEXT("Somebody reports a lock picked in front of them"), Report)) return false;
    return Test.TestTrue(TEXT("The closed door hides the thief from the guard behind it"),
        Report->BystanderWitnessIds.Num() == 1 && Report->BystanderWitnessIds.Contains(Seeing));
}

bool ExerciseFind(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    auto& Switches = *Fixture.Living->GetSwitches();
    FSwitchStudy Carving(Fixture, 1);
    Carving.Switch->ReturnAction = nullptr;
    Carving.Switch->Secret.InitializeAs<FMythicSecretDef>();
    Carving.Switch->Secret.GetMutablePtr()->FoundTag = TAG_Secret_Found;
    if (!Carving.Place()) return false;
    Test.TestTrue(TEXT("A character finds it"), Carving.Use(Carving.Open)
        && Fixture.Player->GetNarrativeState()->GetOwnedTags().HasTagExact(TAG_Secret_Found));
    Test.TestTrue(TEXT("It has nothing more for them"), Carving.GetOffers().IsEmpty());
    Test.TestNull(TEXT("It looks the same to everyone else"), Switches.Find(Carving.Spot.Id));

    FSwitchStudy Stone(Fixture, 2);
    Stone.Switch->ReturnAction = nullptr;
    Stone.Switch->Secret.InitializeAs<FMythicSecretDef>();
    if (!Stone.Place()) return false;
    Test.TestTrue(TEXT("The first player to use it finds it"), Stone.Use(Stone.Open));
    return Test.TestTrue(TEXT("It is gone for everyone"), Stone.GetOffers().IsEmpty() && Switches.GetUsed().Contains(Stone.Spot.Id));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSwitchDoorTest, "Mythic.World.Switch.Mechanism",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSwitchDoorTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseDoor);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSwitchLockTest, "Mythic.World.Switch.Lock",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSwitchLockTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseLock);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSwitchWitnessTest, "Mythic.World.Switch.Witness",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSwitchWitnessTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseWitness);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSwitchSecretTest, "Mythic.World.Switch.Secret",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSwitchSecretTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseFind);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLockRulesTest, "Mythic.World.Switch.Chance",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicLockRulesTest::RunTest(const FString&) {
    const auto& Rules = UMythicRelationsAndLawSettings::Get().Locks;
    TestEqual(TEXT("A player at the lock's level has the base chance"), Rules.FindChance(0), Rules.BaseChance);
    TestTrue(TEXT("Skill helps"), Rules.FindChance(1) > Rules.FindChance(0));
    TestTrue(TEXT("No lock is hopeless or certain"), Rules.FindChance(-1000) > 0.f && Rules.FindChance(1000) < 1.f);
    return TestTrue(TEXT("The player reads what happened"), !Rules.GaveWay.IsEmpty() && !Rules.Held.IsEmpty());
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSwitchPlacedTest, "Mythic.World.Switch.Placed",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicSwitchPlacedTest::RunTest(const FString&) {
    return RunNpcTest(*this, [](FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
        auto* Level = Fixture.World->PersistentLevel.Get();
        constexpr int32 Copies = 20;
        constexpr double Spacing = 1000.;
        TArray<FGuid> Keys;
        for (int32 Index = 0; Index < Copies; ++Index) {
            auto* Door = Fixture.World->SpawnActor<AActor>();
            auto* Root = NewObject<USceneComponent>(Door, TEXT("Root"));
            Root->SetMobility(EComponentMobility::Static);
            Door->SetRootComponent(Root);
            Root->SetWorldLocation(FVector(Index * Spacing, 0., 0.));
            auto* Leaf = NewObject<UMythicMovingPartComponent>(Door, TEXT("Leaf"));
            PreparePart(*Leaf);
            Leaf->SetupAttachment(Root);
            auto* Switch = NewObject<UMythicSwitchComponent>(Door, TEXT("Switch"));
            Switch->Identity = TestDoor;
            Switch->UseAction = LoadSwitchAction(TEXT("Open"));
            Door->AddOwnedComponent(Leaf);
            Door->AddOwnedComponent(Switch);
            Keys.Add(Switch->FindKey(*Door));
        }
        GetMutableDefault<UMythicPropCellTransformer>()->Transform(Level);
        const auto* Cell = Cast<UMythicMovingPartCell>(Level->GetAssetUserDataOfClass(UMythicMovingPartCell::StaticClass()));
        if (!Test.TestTrue(TEXT("Equal doors share one part"), Cell && Cell->Sources.Num() == 1 && Cell->Sources[0].Spots.Num() == Copies)) return false;
        auto& Parts = *Fixture.World->GetSubsystem<UMythicMovingPartSubsystem>();
        FWorldDelegates::LevelAddedToWorld.Broadcast(Level, Fixture.World);
        int32 Found = 0;
        for (int32 Index = 0; Index < Copies; ++Index) {
            Found += FMythicSwitchTestAccess::FindPart(Parts, Keys[Index]).GetLocation().Equals(FVector(Index * Spacing, 0., 0.));
        }
        Test.TestEqual(TEXT("Every door stands where it was placed"), Found, Copies);
        const auto IsHidden = [&Fixture](const FVector& Eye, const FVector& Aim) {
            return UMythicMovingPartSubsystem::BlocksSight(*Fixture.World, Eye, Aim, ECC_Visibility, FCollisionQueryParams());
        };
        const FVector Middle(Spacing, 0., 0.), Step(Spacing / 4., 0., 0.);
        Test.TestTrue(TEXT("A closed door can be used from both sides"), !IsHidden(Middle - Step, Middle) && !IsHidden(Middle + Step, Middle));
        Test.TestTrue(TEXT("It hides what is behind it"), IsHidden(Middle - Step, Middle + Step));
        Test.TestTrue(TEXT("It hides the next door"), IsHidden(Middle - Step, Middle + FVector(Spacing, 0., 0.)));
        Parts.Follow({Keys[1]});
        Parts.Tick(2.f * Cell->Sources[0].Settings->MoveSeconds);
        Test.TestTrue(TEXT("Only the used one moves"),
            FMythicSwitchTestAccess::FindPart(Parts, Keys[1]).GetLocation().Equals(FVector(Spacing, 300., 0.))
            && FMythicSwitchTestAccess::FindPart(Parts, Keys[2]).GetLocation().Equals(FVector(2. * Spacing, 0., 0.)));

        const auto Reads = [&Test](const UActorComponent& Part, const TCHAR* Setting) {
            FDataValidationContext Context;
            Part.IsDataValid(Context);
            TArray<FText> Warnings, Errors;
            Context.SplitIssues(Warnings, Errors);
            Test.TestTrue(FString::Printf(TEXT("The message names %s"), Setting),
                Errors.ContainsByPredicate([Setting](const FText& Error) { return Error.ToString().Contains(Setting); }));
        };
        auto* Unfinished = NewObject<UMythicSwitchComponent>();
        Unfinished->bLocked = true;
        for (const TCHAR* Setting : {TEXT("Identity"), TEXT("Use Action"), TEXT("Pick Action")}) Reads(*Unfinished, Setting);
        auto* Leaf = NewObject<UMythicMovingPartComponent>();
        for (const TCHAR* Setting : {TEXT("Static Mesh"), TEXT("Moved")}) Reads(*Leaf, Setting);
        Leaf->SetStaticMesh(NewObject<UStaticMesh>());
        Reads(*Leaf, TEXT("simple collision"));

        auto* DoorClass = LoadClass<AActor>(nullptr, TEXT("/Game/Mythic/World/Doors/BP_Door.BP_Door_C"));
        if (!Test.TestNotNull(TEXT("The authored door"), DoorClass)) return false;
        AActor::ForEachComponentOfActorClassDefault(DoorClass, UActorComponent::StaticClass(), [&Test](const UActorComponent* Part) {
            FDataValidationContext Context;
            return Test.TestTrue(FString::Printf(TEXT("%s of the authored door is ready"), *Part->GetName()),
                Part->IsDataValid(Context) != EDataValidationResult::Invalid);
        });
        return true;
    });
}
#endif
#endif
