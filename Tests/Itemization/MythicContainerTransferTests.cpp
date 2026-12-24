#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/BoxComponent.h"
#include "GameFramework/Pawn.h"
#include "Itemization/Inventory/InventoryProfile.h"
#include "Itemization/Inventory/InventorySlotDefinition.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Storage/MythicStorageContainer.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicPlayerController.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/Ownership/MythicOwnership.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicContainerTransferTest, "Mythic.Itemization.ContainerTransfer",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicContainerTransferTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("an authoritative world"), World && World->SetGameMode(FURL()))) return false;
    World->InitializeActorsForPlay(FURL());

    auto *Events = World->GetSubsystem<UMythicActionEventSubsystem>();
    const auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Factory = Game->GetSubsystem<UMythicItemFactorySubsystem>();
    auto *Player = World->SpawnActor<AMythicPlayerController>();
    auto *Pawn = World->SpawnActor<APawn>();
    auto *Chest = World->SpawnActor<AMythicStorageContainer>();
    if (!TestTrue(TEXT("a running Living World, a player and a chest"),
                  Events && Living && Living->IsSystemActive() && Factory && Player && Pawn && Chest)) return false;
    auto *Body = NewObject<USceneComponent>(Pawn);
    Pawn->SetRootComponent(Body);
    Body->RegisterComponent();
    Player->SetAsLocalPlayerController();
    Player->Possess(Pawn);
    auto *ChestBox = NewObject<UBoxComponent>(Chest);
    ChestBox->SetBoxExtent(FVector(40.));
    ChestBox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    ChestBox->SetWorldLocation(Chest->GetActorLocation() + FVector::UpVector * 40.);
    ChestBox->RegisterComponent();
    auto *Ownership = NewObject<UMythicOwnershipComponent>(Chest);
    Ownership->RegisterComponent();
    Ownership->Ownership.OwnerFactionTag = FGameplayTag::RequestGameplayTag(TEXT("Faction.AzrianRepublic"));

    UMythicInventoryComponent *Stock = Chest->GetContainerInventory();
    UMythicInventoryComponent *Bag = Player->GetInventoryView()[0];
    for (UMythicInventoryComponent *Inventory : {Stock, Bag}) {
        auto *Profile = NewObject<UInventoryProfile>(Inventory);
        FInventoryProfileEntry Entry;
        Entry.SlotDefinition = NewObject<UInventorySlotDefinition>(Profile);
        Entry.Count = Inventory == Stock ? 3 : 2;
        FInventorySlotGroup Group;
        Group.Slots.Add(Entry);
        Profile->SlotGroups.Add(FGameplayTag::RequestGameplayTag(TEXT("Inventory.Group.Inv.Equipment")), Group);
        Inventory->InventoryProfile = Profile;
        Inventory->InitializeSlots();
    }
    int32 Filled = 0;
    for (const TCHAR *Path : {TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/Apple.Apple"),
             TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Wood.Wood"),
             TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Stone.Stone")}) {
        FMythicCreateItemRequest Request;
        Request.ItemDefinition = LoadObject<UItemDefinition>(nullptr, Path);
        Request.OwningActor = Chest;
        const auto Created = Factory->CreateItemReady(Request);
        if (!TestTrue(Path, Created.IsSuccess() && Stock->SetItemInSlot(Filled++, Created.Item.Get()))) return false;
    }

    auto CountStacks = [](const UMythicInventoryComponent &Inventory) {
        return Inventory.GetAllSlots().FilterByPredicate([](const auto &Slot) { return Slot.SlottedItemInstance != nullptr; }).Num();
    };
    auto CountThefts = [Events] {
        TSet<FGuid> Incidents;
        for (const auto &Event : Events->GetPendingEvents()) {
            if (Event.WorldEvent.EventTag == TAG_LIVINGWORLD_ACTION_THEFT_STEAL) Incidents.Add(Event.IncidentId);
        }
        return Incidents.Num();
    };
    auto Answer = [Player](int64 Request) {
        FMythicInventoryActionReceipt Receipt;
        Player->ConsumeReceivedInventoryActionReceipt(Request, Receipt);
        return Receipt;
    };
    using EResult = EMythicInventoryActionResult;

    TestTrue(TEXT("a closed chest gives nothing"),
        Answer(Player->SubmitInventoryTransfer(Stock->LocateItem(0), nullptr)).Result == EResult::UnauthorizedInventory
        && Answer(Player->SubmitInventoryTakeAll(Stock)).Result == EResult::UnauthorizedInventory
        && CountStacks(*Stock) == 3 && CountStacks(*Bag) == 0);
    TestEqual(TEXT("refused requests are not thefts"), CountThefts(), 0);

    IMythicInteractable::Execute_OnPrimaryInteract(Chest, Pawn);
    auto Receipt = Answer(Player->SubmitInventoryTransfer(Stock->LocateItem(0), nullptr));
    TestTrue(TEXT("one stack moves into the bag"), Receipt.WasSuccessful() && Receipt.QuantityProcessed > 0
        && CountStacks(*Stock) == 2 && CountStacks(*Bag) == 1);
    TestEqual(TEXT("taking from an owned chest is one theft"), CountThefts(), 1);
    const auto *Theft = Events->GetPendingEvents().FindByPredicate([](const auto &Event) {
        return Event.WorldEvent.EventTag == TAG_LIVINGWORLD_ACTION_THEFT_STEAL;
    });
    FMythicFactionMoralProfile Owner;
    if (!TestTrue(TEXT("a theft from a known faction"), Theft && Living->GetFactionDatabase()->GetFactionMoralProfile(
            Theft->WorldEvent.SecondaryFaction, Owner))) return false;
    TestTrue(TEXT("witnesses look at the middle of the chest, not at the ground under it"),
        Theft->IncidentLocation.Equals(ChestBox->GetComponentLocation()));
    TestTrue(TEXT("the owner's people condemn it enough to report it"),
        FMythicMoralSignature::EvaluateActionSeverity(Theft->WorldEvent.MoralVector, Owner.Ideology,
            Owner.DisapproveThreshold, Owner.CondemnThreshold, Owner.HostileThreshold) >= EMythicMoralSeverity::Condemn);

    TestTrue(TEXT("the stack goes back into the chest"),
        Answer(Player->SubmitInventoryTransfer(Bag->LocateItem(0), Stock)).WasSuccessful()
        && CountStacks(*Stock) == 3 && CountStacks(*Bag) == 0);
    TestEqual(TEXT("storing is not a theft"), CountThefts(), 1);

    TestTrue(TEXT("take all moves what fits and says there is no room for the rest"),
        Answer(Player->SubmitInventoryTakeAll(Stock)).Result == EResult::InventoryFull
        && CountStacks(*Stock) == 1 && CountStacks(*Bag) == 2);
    TestEqual(TEXT("take all is one theft, however many stacks it moves"), CountThefts(), 2);

    const int32 Left = Stock->GetAllSlots().IndexOfByPredicate([](const auto &Slot) { return Slot.SlottedItemInstance != nullptr; });
    Receipt = Answer(Player->SubmitInventoryTransfer(Stock->LocateItem(Left), nullptr));
    TestTrue(TEXT("a full bag takes nothing"), Receipt.Result == EResult::InventoryFull && Receipt.QuantityProcessed == 0
        && CountStacks(*Stock) == 1);
    TestEqual(TEXT("a take that moved nothing is not a theft"), CountThefts(), 2);

    Pawn->SetActorLocation(Chest->GetActorLocation() + FVector(5000., 0., 0.));
    TestTrue(TEXT("a player who walked away cannot reach the chest"),
        Answer(Player->SubmitInventoryTransfer(Bag->LocateItem(0), Stock)).Result == EResult::UnauthorizedInventory
        && CountStacks(*Bag) == 2);
    return true;
}

#endif
