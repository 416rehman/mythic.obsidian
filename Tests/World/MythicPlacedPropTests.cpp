#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Itemization/Conversion/MythicStationComponent.h"
#include "Itemization/Conversion/MythicStationInventory.h"
#include "Itemization/Inventory/Fragments/Passive/PlaceableFragment.h"
#include "NavAreas/NavArea_Null.h"
#include "Replication/MythicNpcReplication.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicPopulationSettings.h"
#include "Tests/Itemization/MythicStorageStudy.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/Props/MythicPlacedProps.h"
#include "World/Props/MythicPropLayout.h"
#include "World/Props/MythicPropSubsystem.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "System/MythicAssetManager.h"
#endif

namespace {
constexpr const TCHAR* TablePath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Deployables/CraftingTable.CraftingTable");
constexpr const TCHAR* StonePath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Stone.Stone");

/** Where the meshes of every prop put down in this world stand. */
TArray<FTransform> FindPlacedMeshes(const UWorld& World) {
    TArray<FTransform> Found;
    TInlineComponentArray<UInstancedStaticMeshComponent*> Batches(World.GetWorldSettings());
    for (const auto* Batch : Batches) {
        for (int32 Index = 0; Index < Batch->GetInstanceCount(); ++Index) Batch->GetInstanceTransform(Index, Found.AddDefaulted_GetRef(), true);
    }
    return Found;
}

TArray<FGameplayTag> FindOffers(UMythicPlacedProps& Placed, AMythicPlayerController& Player, const FMythicEntityPresentationInstance& Subject,
    FGameplayTag* Refusal = nullptr) {
    TArray<FMythicContextActionOffer> Offers;
    IMythicContextActionProvider::Execute_GatherContextActions(&Placed, &Player, Subject, Offers);
    TArray<FGameplayTag> Tags;
    for (const auto& Offer : Offers) {
        Tags.Add(Offer.GetActionTag());
        if (Refusal && Offer.Definition == UMythicPopulationSettings::Get().PackUpAction.Get()) *Refusal = Offer.UnavailableReasonTag;
    }
    return Tags;
}

void CheckPlacedBench(FStorageStudy& Study) {
    auto& Test = Study.Test;
    auto& World = *Study.World;
    World.BeginPlay();
    auto* Table = FStorageStudy::LoadItem(TablePath);
    const auto* Kit = Table ? UItemDefinition::GetFragment<UPlaceableFragment>(Table) : nullptr;
    UClass* BenchClass = Kit ? Kit->DeployedActorClass.LoadSynchronous() : nullptr;
    const auto* PackUp = UMythicPopulationSettings::Get().PackUpAction.LoadSynchronous();
    if (!Test.TestTrue(TEXT("a bench to put down and an action to take it back"), BenchClass && PackUp)) return;
    const FName Kind = Table->GetPrimaryAssetId().PrimaryAssetName;
    const FTransform Pose(FRotator(0., 90., 0.), FVector(35000., 42000., 15000.));

    // The same Blueprint placed as an actor shows what a copy has to look like.
    auto* Model = World.SpawnActor<AActor>(BenchClass, Pose);
    TArray<FTransform> Expected;
    Model->ForEachComponent<UStaticMeshComponent>(false, [&Expected](const auto* Mesh) { Expected.Add(Mesh->GetComponentTransform()); });
    const auto* Site = Model->FindComponentByClass<UMythicStationComponent>();
    const FVector Anchor = Site ? Site->MakeSpot(*Model).Anchor : FVector::ZeroVector;
    Model->Destroy();

    auto& Props = *World.GetSubsystem<UMythicPropSubsystem>();
    auto& Placed = *Study.Living->GetPlacedProps();
    auto& Sites = *Study.Living->GetSites();
    const FGuid Character = FGuid::NewGuid();
    const auto Owner = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, Character);
    FMythicCreateItemRequest Request;
    Request.ItemDefinition = Table;
    Request.OwningActor = World.SpawnActor<AActor>();
    Request.Quantity = 1;
    auto* Item = Study.Game->GetSubsystem<UMythicItemFactorySubsystem>()->CreateItemReady(Request).Item.Get();
    if (!Test.TestTrue(TEXT("the prop loads"), Item && Props.FindLayout(Kind))) return;
    // A joined player never gets the settings of a part that lives in the item.
    Test.TestTrue(TEXT("the item reads how it is put down from its definition"), UPlaceableFragment::Find(Item) == Kit && Item->GetFragmentsView().IsEmpty());
    const FGuid ItemId = Item->GetItemInstanceGuid();
    const FVector Middle = Props.FindLayout(Kind)->Body.TransformBy(Pose).GetCenter();
    FMythicPlacementParams Space;
    Space.bRequireOutdoorSpace = false;
    Test.TestEqual(TEXT("the ground is free before"), MythicPlacement::CheckSpawn(&World, Space, Middle), EMythicSpawnPlacementResult::Ready);
    Test.TestFalse(TEXT("nobody's bench is refused"), Placed.Place({}, *Item, Pose).IsValid());
    const int32 Actors = World.GetActorCount();
    Study.Id = Placed.Place(Owner, *Item, Pose);
    const auto* Row = World.GetSubsystem<UMythicNpcReplicationSubsystem>()->Find(Sites.FindView(Study.Id));
    if (!Test.TestTrue(TEXT("the bench stands as a row that names its item"), Study.Id.IsValid() && Row && Row->Frame.PlacedItem == Kind)) return;
    Test.TestEqual(TEXT("it adds no actor"), World.GetActorCount(), Actors);
    Test.TestTrue(TEXT("its owner answers for it"), Placed.CountOwned(Owner) == 1 && Placed.CountOwned(Study.Id) == 0);
    Test.TestTrue(TEXT("players aim at the same point as at a placed bench"), Sites.Find(Study.Id)->Anchor.Equals(Anchor, 0.01));

    const auto CheckLook = [&](const TCHAR* What) {
        const auto Meshes = FindPlacedMeshes(World);
        bool bSame = Meshes.Num() == Expected.Num() && !Meshes.IsEmpty();
        for (const auto& Mesh : Expected) {
            bSame &= Meshes.ContainsByPredicate([&Mesh](const auto& Copy) { return Copy.Equals(Mesh, 0.1); });
        }
        Test.TestTrue(What, bSame);
    };
    CheckLook(TEXT("its meshes stand where the Blueprint has them"));
    FHitResult Hit;
    const FVector Above(0., 0., 500.);
    Test.TestTrue(TEXT("it has collision"), World.LineTraceSingleByChannel(Hit, Middle + Above, Middle - Above, ECC_Pawn)
        && Hit.GetComponent()->IsA<UInstancedStaticMeshComponent>());
    const auto Obstacles = Props.FindLayout(Kind)->FindObstacles(Pose);
    Test.TestFalse(TEXT("walking routes go around it"), Obstacles.IsEmpty());
    for (const auto& Obstacle : Obstacles) {
        Test.TestTrue(TEXT("nobody walks through it"), Obstacle.GetAreaClass() == UNavArea_Null::StaticClass() && Obstacle.GetBounds().IsInsideOrOn(Hit.ImpactPoint));
    }
    Test.TestEqual(TEXT("nobody is placed inside it"), MythicPlacement::CheckSpawn(&World, Space, Middle), EMythicSpawnPlacementResult::Protected);
    Test.TestEqual(TEXT("the ground beside it stays free"),
        MythicPlacement::CheckSpawn(&World, Space, Middle + FVector(500., 0., 0.)), EMythicSpawnPlacementResult::Ready);

    // The bench works for everybody, and only its owner can take it back.
    auto* Player = Study.Join(2, Character);
    auto* Stranger = Study.Join(8);
    const auto Craft = Site ? CastChecked<UMythicContainerComponent>(Props.FindLayout(Kind)->Site)->OpenAction->ActionTag : FGameplayTag();
    const auto Instance = Row->Frame.Instance;
    Test.TestEqual(TEXT("the owner can craft and pack up"), FindOffers(Placed, *Player, Instance), {Craft, PackUp->ActionTag});
    Test.TestEqual(TEXT("others can craft"), FindOffers(Placed, *Stranger, Instance), {Craft});
    FGameplayTag Failure;
    Test.TestFalse(TEXT("others cannot take it"),
        IMythicContextActionProvider::Execute_ExecuteContextAction(&Placed, Stranger, Instance, PackUp->ActionTag, 0, Failure));

    const auto Take = [&] {
        Failure = {};
        const auto Subject = World.GetSubsystem<UMythicNpcReplicationSubsystem>()->Find(Sites.FindView(Study.Id))->Frame.Instance;
        return IMythicContextActionProvider::Execute_ExecuteContextAction(&Placed, Player, Subject, PackUp->ActionTag, 0, Failure);
    };
    const auto Recipe = FGameplayTag::RequestGameplayTag(TEXT("Itemization.Recipe.IronAxe"));
    Study.Give(*Stranger, TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Metal.Metal"), 2);
    Study.Give(*Stranger, TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Wood.Wood"), 5);
    auto* Station = Cast<UMythicStationInventory>(Study.Open(*Stranger));
    if (!Test.TestTrue(TEXT("a visitor orders an axe"), Station && Station->Start(*Stranger, Recipe, 1))) return;
    Stranger->CloseContainer();
    FGameplayTag Refusal;
    FindOffers(Placed, *Player, Instance, &Refusal);
    Test.TestTrue(TEXT("the bench stays while somebody's work is on it"), Refusal == CONTEXT_ACTION_REASON_UNAVAILABLE
        && !Take() && Failure == CONTEXT_ACTION_REASON_UNAVAILABLE && Placed.Find(Study.Id));
    Station = Cast<UMythicStationInventory>(Study.Open(*Stranger));
    if (Station) Station->Cancel(Station->GetJobs()[0].Number);
    Stranger->CloseContainer();

    auto* First = Study.Give(*Player, StonePath);
    Study.Give(*Player, TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/Apple.Apple"));
    Test.TestTrue(TEXT("a full pack leaves the bench where it is"), !Take() && Failure == CONTEXT_ACTION_REASON_INVENTORY_FULL && Placed.Find(Study.Id));
    CheckLook(TEXT("a refused bench still stands"));
    First->ConsumeItem(1);

    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Study.Living->SaveLivingWorld(Writer);
    const auto* Bag = Player->GetInventoryView()[0];
    Test.TestTrue(TEXT("the owner packs it up"), Take());
    Test.TestTrue(TEXT("the same item is back"), Bag->GetAllSlots().ContainsByPredicate([ItemId](const auto& Slot) {
        return Slot.SlottedItemInstance && Slot.SlottedItemInstance->GetItemInstanceGuid() == ItemId;
    }));
    Test.TestTrue(TEXT("nothing of the bench is left"), Placed.CountOwned(Owner) == 0 && !Sites.Find(Study.Id) && FindPlacedMeshes(World).IsEmpty());
    Test.TestEqual(TEXT("its ground is free again"), MythicPlacement::CheckSpawn(&World, Space, Middle), EMythicSpawnPlacementResult::Ready);

    FMemoryReader Reader(Bytes);
    Study.Living->LoadLivingWorld(Reader);
    const auto* Record = Placed.Find(Study.Id);
    auto& Manager = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    Test.TestTrue(TEXT("a loaded save has the bench, its owner and its place"), !Reader.IsError() && Record && Record->Owner == Owner
        && Record->Pose.Equals(Pose) && Sites.Show(Manager, Study.Id));
    CheckLook(TEXT("the loaded bench looks the same"));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlacedPropTest, "Mythic.World.Props.PlacedByPlayer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPlacedPropTest::RunTest(const FString&) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckPlacedBench));
    return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlaceableItemTest, "Mythic.World.Props.PlaceableItems",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicPlaceableItemTest::RunTest(const FString&) {
    TArray<FPrimaryAssetId> Ids;
    UMythicAssetManager::Get().GetPrimaryAssetIdList(UMythicAssetManager::ItemDefinitionType, Ids);
    int32 Checked = 0;
    for (const auto& Id : Ids) {
        auto* Item = Cast<UItemDefinition>(UMythicAssetManager::Get().GetPrimaryAssetPath(Id).TryLoad());
        auto* Kit = Item ? const_cast<UPlaceableFragment*>(UItemDefinition::GetFragment<UPlaceableFragment>(Item)) : nullptr;
        if (!Kit) continue;
        ++Checked;
        FDataValidationContext Context;
        if (Kit->IsDataValid(Context) == EDataValidationResult::Invalid) AddError(FString::Printf(TEXT("%s cannot be put down"), *Id.ToString()));
        for (const auto& Issue : Context.GetIssues()) AddError(Issue.Message.ToString());
    }
    TestTrue(TEXT("there are things to put down"), Checked > 0);

    auto* Broken = NewObject<UPlaceableFragment>();
    const auto IsRefused = [Broken](UClass* Prop, bool bPen) {
        Broken->DeployedActorClass = Prop;
        Broken->bLivestockPen = bPen;
        FDataValidationContext Context;
        return Broken->IsDataValid(Context) == EDataValidationResult::Invalid && Context.GetNumErrors() > 0;
    };
    TestTrue(TEXT("an item that becomes nothing is refused"), IsRefused(nullptr, false));
    TestTrue(TEXT("a pen with a prop is refused"), IsRefused(AActor::StaticClass(), true));
    TestTrue(TEXT("a prop without a prompt is refused"), IsRefused(AActor::StaticClass(), false));
    TestTrue(TEXT("a class with code of its own is refused"), IsRefused(APawn::StaticClass(), false));
    return true;
}
#endif

#endif
