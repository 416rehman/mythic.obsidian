#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/LocalPlayer.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Storage/MythicStorageComponent.h"
#include "Rewards/LootReward.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Tests/Itemization/MythicStorageStudy.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#if WITH_EDITOR
#include "Engine/Level.h"
#include "MassEntitySubsystem.h"
#include "Misc/DataValidation.h"
#include "Replication/MythicNpcReplication.h"
#include "World/Entity/MythicEntityPresentationView.h"
#include "World/Props/MythicPropCellTransformer.h"
#endif

namespace {
int32 CountStacks(const UMythicInventoryComponent &Inventory) {
    return Inventory.GetAllSlots().FilterByPredicate([](const auto &Slot) { return Slot.SlottedItemInstance != nullptr; }).Num();
}

constexpr const TCHAR *ApplePath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/Apple.Apple");
constexpr const TCHAR *WoodPath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Wood.Wood");
constexpr const TCHAR *StonePath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Stone.Stone");

/** Puts down a chest that belongs to a faction. */
bool PlaceChest(FStorageStudy &Study, TArray<TObjectPtr<UMythicLootTable>> Tables, float RestockSeconds) {
    auto *Chest = NewObject<UMythicStorageComponent>();
    Chest->Ownership = {EMythicPropertyOf::Faction, FGameplayTag::RequestGameplayTag(TEXT("Faction.AzrianRepublic"))};
    Chest->Stock.Tables = MoveTemp(Tables);
    Chest->Stock.RestockSeconds = RestockSeconds;
    return Study.Place(*Chest, TEXT("DA_Identity_Chest"), 3);
}

void CheckTransfers(FStorageStudy &Study) {
    auto &Test = Study.Test;
    if (!PlaceChest(Study, {}, 0.f)) return;
    auto *Player = Study.Join();
    Player->SetAsLocalPlayerController();
    auto *Bag = Player->GetInventoryView()[0];
    auto *Events = Study.World->GetSubsystem<UMythicActionEventSubsystem>();
    auto *Factory = Study.Game->GetSubsystem<UMythicItemFactorySubsystem>();
    auto *Stock = Study.Living->GetStorage()->Open(Study.Id);
    if (!Test.TestNotNull(TEXT("the chest opens"), Stock)) return;
    int32 Filled = 0;
    for (const TCHAR *Path : {ApplePath, WoodPath, StonePath}) {
        FMythicCreateItemRequest Request;
        Request.ItemDefinition = FStorageStudy::LoadItem(Path);
        Request.OwningActor = Stock->GetOwner();
        const auto Created = Factory->CreateItemReady(Request);
        if (!Test.TestTrue(Path, Created.IsSuccess() && Stock->SetItemInSlot(Filled++, Created.Item.Get()))) return;
    }

    auto CountThefts = [Events] {
        TSet<FGuid> Incidents;
        for (const auto &Event : Events->GetPendingEvents()) {
            if (Event.WorldEvent.EventTag == TAG_LIVINGWORLD_ACTION_THEFT_STEAL) Incidents.Add(Event.WorldEvent.IncidentId);
        }
        return Incidents.Num();
    };
    auto Answer = [Player](int64 Request) {
        FMythicInventoryActionReceipt Receipt;
        Player->ConsumeReceivedInventoryActionReceipt(Request, Receipt);
        return Receipt;
    };
    using EResult = EMythicInventoryActionResult;

    Test.TestTrue(TEXT("a closed chest gives nothing"),
        Answer(Player->SubmitInventoryTransfer(Stock->LocateItem(0), nullptr)).Result == EResult::UnauthorizedInventory
        && Answer(Player->SubmitInventoryTakeAll(Stock)).Result == EResult::UnauthorizedInventory
        && CountStacks(*Stock) == 3 && CountStacks(*Bag) == 0);
    Test.TestEqual(TEXT("refused requests are not thefts"), CountThefts(), 0);

    if (!Test.TestTrue(TEXT("a player in reach opens it"), Player->OpenContainer(*Stock))) return;
    auto Receipt = Answer(Player->SubmitInventoryTransfer(Stock->LocateItem(0), nullptr));
    Test.TestTrue(TEXT("one stack moves into the bag"), Receipt.WasSuccessful() && Receipt.QuantityProcessed > 0
        && CountStacks(*Stock) == 2 && CountStacks(*Bag) == 1);
    Test.TestEqual(TEXT("taking from an owned chest is one theft"), CountThefts(), 1);
    const auto *Theft = Events->GetPendingEvents().FindByPredicate([](const auto &Event) {
        return Event.WorldEvent.EventTag == TAG_LIVINGWORLD_ACTION_THEFT_STEAL;
    });
    FMythicFactionMoralProfile Owner;
    if (!Test.TestTrue(TEXT("a theft from a known faction"), Theft && Study.Living->GetFactionDatabase()->GetFactionMoralProfile(
            Theft->WorldEvent.SecondaryFaction, Owner))) return;
    Test.TestTrue(TEXT("the world remembers which chest was robbed"), Theft->WorldEvent.VictimEntityId == Study.Id);
    const auto &Site = *Study.Living->GetSites()->Find(Study.Id);
    Test.TestTrue(TEXT("witnesses look at a point the chest does not hide"), Theft->IncidentLocation.Equals(Site.Anchor));
    Test.TestTrue(TEXT("the owner's people condemn it enough to report it"),
        FMythicMoralSignature::EvaluateActionSeverity(Theft->WorldEvent.MoralVector, Owner.Ideology,
            Owner.DisapproveThreshold, Owner.CondemnThreshold, Owner.HostileThreshold) >= EMythicMoralSeverity::Condemn);

    const auto *Taken = Bag->GetItem(0);
    Test.TestTrue(TEXT("what was taken remembers whose it was"), Taken && Taken->GetStolenFrom() == FGameplayTag::RequestGameplayTag(TEXT("Faction.AzrianRepublic")));

    Test.TestTrue(TEXT("the stack goes back into the chest"),
        Answer(Player->SubmitInventoryTransfer(Bag->LocateItem(0), Stock)).WasSuccessful()
        && CountStacks(*Stock) == 3 && CountStacks(*Bag) == 0);
    Test.TestFalse(TEXT("giving it back clears the mark"), Stock->GetAllSlots().ContainsByPredicate([](const auto &Slot) {
        return Slot.SlottedItemInstance && Slot.SlottedItemInstance->GetStolenFrom().IsValid();
    }));
    Test.TestEqual(TEXT("storing is not a theft"), CountThefts(), 1);

    Test.TestTrue(TEXT("take all moves what fits and says there is no room for the rest"),
        Answer(Player->SubmitInventoryTakeAll(Stock)).Result == EResult::InventoryFull
        && CountStacks(*Stock) == 1 && CountStacks(*Bag) == 2);
    Test.TestEqual(TEXT("whatever is taken in one visit is one theft"), CountThefts(), 1);

    const int32 Left = Stock->GetAllSlots().IndexOfByPredicate([](const auto &Slot) { return Slot.SlottedItemInstance != nullptr; });
    Receipt = Answer(Player->SubmitInventoryTransfer(Stock->LocateItem(Left), nullptr));
    Test.TestTrue(TEXT("a full bag takes nothing"), Receipt.Result == EResult::InventoryFull && Receipt.QuantityProcessed == 0
        && CountStacks(*Stock) == 1);
    Test.TestEqual(TEXT("a take that moved nothing is not a theft"), CountThefts(), 1);

    Player->GetPawn()->SetActorLocation(Site.Pose.GetLocation() + FVector(5000., 0., 0.));
    Test.TestTrue(TEXT("walking away closes the chest"), !Player->GetOpenContainer() && Study.Living->GetStorage()->CountOpen() == 0
        && CountStacks(*Bag) == 2 && !Study.Record()->Contents.IsEmpty());
}

void CheckRecords(FStorageStudy &Study) {
    auto &Test = Study.Test;
    auto *Table = NewObject<UMythicLootTable>();
    Table->DropChance = 1.f;
    Table->Entries.AddDefaulted_GetRef().Item = FStorageStudy::LoadItem(ApplePath);
    Table->Entries[0].OverrideDropChance = 1.f;
    constexpr float RestockSeconds = 600.f;
    if (!PlaceChest(Study, {Table}, RestockSeconds)) return;
    auto &Storage = *Study.Living->GetStorage();
    auto &Clock = *Study.World->GetSubsystem<UMythicClockSubsystem>();
    auto *First = Study.Join();
    auto *Second = Study.Join();
    Test.TestNull(TEXT("a chest nobody opened has no record"), Study.Record());

    auto *Chest = Study.Open(*First);
    if (!Test.TestTrue(TEXT("the first visitor finds the rolled goods"), Chest && CountStacks(*Chest) == 1)) return;
    const FGuid Apple = Chest->GetAllSlots()[0].SlottedItemInstance->GetItemInstanceGuid();
    Test.TestTrue(TEXT("a second visitor looks into the same goods"), Study.Open(*Second) == Chest);
    First->CloseContainer();
    Test.TestTrue(TEXT("one visitor leaving changes nothing for the other"), Second->GetOpenContainer() == Chest && Storage.CountOpen() == 1);
    First->ServerCloseContainer(First->GetContainerVisit().Number);
    Second->ServerCloseContainer(Second->GetContainerVisit().Number - 1);
    Test.TestTrue(TEXT("a late request to close an earlier visit is ignored"), Second->GetOpenContainer() == Chest);
    Second->CloseContainer();
    Test.TestTrue(TEXT("nothing stays live once everybody left"), Storage.CountOpen() == 0 && Study.Record()
        && !Study.Record()->Contents.IsEmpty() && Study.Record()->RestockTime == 0.);

    Chest = Study.Open(*First);
    if (!Test.TestTrue(TEXT("the same item is still inside"), Chest && CountStacks(*Chest) == 1
        && Chest->GetAllSlots()[0].SlottedItemInstance->GetItemInstanceGuid() == Apple)) return;

    // Save with the chest open, take the item, then return to the save.
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Study.Living->SaveLivingWorld(Writer);
    int32 Moved = 0;
    auto *Bag = First->GetInventoryView()[0];
    Chest->TryTransferPlayerItemToAnySlot(Chest->LocateItem(0), Bag, Moved);
    First->CloseContainer();
    const double Emptied = Clock.GetWorldTime();
    Test.TestTrue(TEXT("an emptied chest keeps no goods and expects more"), Moved == 1 && Study.Record()->Contents.IsEmpty()
        && FMath::IsNearlyEqual(Study.Record()->RestockTime, Emptied + RestockSeconds, 1.));
    Chest = Study.Open(*First);
    Test.TestTrue(TEXT("it is still empty right away"), Chest && Chest->IsEmpty());
    First->CloseContainer();
    Test.TestTrue(TEXT("looking again does not postpone the goods"),
        FMath::IsNearlyEqual(Study.Record()->RestockTime, Emptied + RestockSeconds, 1.));
    Clock.Restore(Emptied + RestockSeconds + 1.);
    Chest = Study.Open(*First);
    Test.TestTrue(TEXT("new goods arrive on time"), Chest && CountStacks(*Chest) == 1
        && Chest->GetAllSlots()[0].SlottedItemInstance->GetItemInstanceGuid() != Apple);

    FMemoryReader Reader(Bytes);
    Study.Living->LoadLivingWorld(Reader);
    Test.TestTrue(TEXT("loading a save closes the chest"), !Reader.IsError() && !First->GetOpenContainer() && Storage.CountOpen() == 0);
    Chest = Study.Open(*First);
    Test.TestTrue(TEXT("the saved item is back"), Chest && CountStacks(*Chest) == 1
        && Chest->GetAllSlots()[0].SlottedItemInstance->GetItemInstanceGuid() == Apple);

    Study.Living->GetSites()->Remove(Study.Id);
    Test.TestTrue(TEXT("an unloaded chest closes and keeps its goods"), !First->GetOpenContainer() && Storage.CountOpen() == 0
        && !Study.Record()->Contents.IsEmpty() && !Storage.Open(Study.Id));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStorageTransferTest, "Mythic.Itemization.Storage.Transfer",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStorageTransferTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckTransfers));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStorageRecordTest, "Mythic.Itemization.Storage.Records",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStorageRecordTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckRecords));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStorageDeliveryTest, "Mythic.Itemization.Storage.Delivery",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStorageDeliveryTest::RunTest(const FString &) {
    FMythicStockRules Rules;
    Rules.RestockSeconds = 60.f;
    TestEqual(TEXT("a container without tables expects nothing"), Rules.GetNextDelivery(100., 0., true), 0.);
    Rules.Tables.Add(NewObject<UMythicLootTable>());
    TestEqual(TEXT("an emptied container waits the full time"), Rules.GetNextDelivery(100., 0., true), 160.);
    TestEqual(TEXT("a delivery already under way keeps its time"), Rules.GetNextDelivery(130., 160., true), 160.);
    TestEqual(TEXT("it also keeps its time while nobody supplies goods, as when a stall's keeper is off duty"),
        FMythicStockRules().GetNextDelivery(130., 160., true), 160.);
    TestEqual(TEXT("goods left inside hold the next delivery back"), Rules.GetNextDelivery(130., 160., false), 0.);
    Rules.bOnlyWhenEmpty = false;
    TestEqual(TEXT("a container that is topped up does not wait to be empty"), Rules.GetNextDelivery(100., 0., false), 160.);
    Rules.RestockSeconds = 0.f;
    TestEqual(TEXT("a one-time container stays as it was left"), Rules.GetNextDelivery(100., 0., true), 0.);
    return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStorageBakeTest, "Mythic.Itemization.Storage.Placed",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicStorageBakeTest::RunTest(const FString &) {
    UClass *ChestClass = LoadClass<AActor>(nullptr, TEXT("/Game/Mythic/World/Containers/BP_StorageChest.BP_StorageChest_C"));
    if (!TestNotNull(TEXT("the authored chest"), ChestClass)) return false;
    TArray<FText> Problems;
    UMythicPropCellTransformer::FindProblems(*ChestClass->GetDefaultObject<AActor>(), Problems);
    for (const FText &Problem : Problems) AddError(Problem.ToString());

    FStorageStudy Study(*this);
    if (!Study.Start()) return false;
    auto *Level = Study.World->PersistentLevel.Get();
    constexpr int32 Copies = 50;
    constexpr double Spacing = 1000.;
    constexpr float EditedReach = 600.f;
    TMap<FMythicEntityId, FTransform> Places;
    for (int32 Index = 0; Index < Copies; ++Index) {
        auto *Chest = Study.World->SpawnActor<AActor>(ChestClass, FTransform(FRotator(0., Index, 0.), FVector(Index * Spacing, 0., 0.)));
        auto *Storage = Chest ? Chest->FindComponentByClass<UMythicStorageComponent>() : nullptr;
        if (!TestNotNull(TEXT("a placed chest"), Storage)) return false;
        if (Index == 1) Storage->Reach = EditedReach;
        const auto Spot = Storage->MakeSpot(*Chest);
        Places.Add(UMythicWorldSites::MakeId(Spot.Id), Spot.Pose);
        TestTrue(TEXT("players aim above the lid"),
            Spot.Anchor.Z > Chest->GetComponentsBoundingBox().Max.Z);
        // A streaming cell converts its actors before they join the world.
        Chest->UnregisterAllComponents();
    }
    TestEqual(TEXT("every copy has its own identity"), Places.Num(), Copies);

    GetMutableDefault<UMythicPropCellTransformer>()->Transform(Level);
    TestFalse(TEXT("no chest stays an actor"), Level->Actors.ContainsByPredicate([ChestClass](const AActor *Actor) { return Actor && Actor->IsA(ChestClass); }));
    const auto *Cell = Cast<UMythicSiteCell>(Level->GetAssetUserDataOfClass(UMythicSiteCell::StaticClass()));
    if (!TestNotNull(TEXT("the chests became rows"), Cell)) return false;
    TestEqual(TEXT("equal chests share settings and an edited one keeps its own"), Cell->Sources.Num(), 2);

    auto &Sites = *Study.Living->GetSites();
    FWorldDelegates::LevelAddedToWorld.Broadcast(Level, Study.World);
    int32 Found = 0;
    for (const auto &[Id, Pose] : Places) {
        const auto *Site = Sites.Find(Id);
        Found += Site && Site->Pose.Equals(Pose) && Site->Provider == Study.Living->GetStorage();
    }
    TestEqual(TEXT("the server finds every chest where it was placed"), Found, Copies);

    const auto First = Places.CreateConstIterator().Key();
    auto &Manager = Study.World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    if (!TestTrue(TEXT("a chest is shown to players nearby"), Sites.Show(Manager, First))) return false;
    const auto *Row = Study.World->GetSubsystem<UMythicNpcReplicationSubsystem>()->Find(Sites.FindView(First));
    if (!TestNotNull(TEXT("the row players receive"), Row)) return false;
    TestTrue(TEXT("players can focus a chest whose mesh belongs to the prop"),
        FMythicEntityPresentationView(Study.World, Row->Frame.Instance).IsVisible());
    FWorldDelegates::PreLevelRemovedFromWorld.Broadcast(Level, Study.World);
    TestTrue(TEXT("an unloaded cell takes its chests along"), Sites.IsEmpty());

    auto *Unfinished = NewObject<UMythicStorageComponent>();
    Unfinished->Stock.Tables.Add(nullptr);
    FDataValidationContext Context;
    TestTrue(TEXT("a chest without settings is refused"), Unfinished->IsDataValid(Context) == EDataValidationResult::Invalid);
    TArray<FText> Warnings, Errors;
    Context.SplitIssues(Warnings, Errors);
    for (const TCHAR *Setting : {TEXT("Identity"), TEXT("Open Action"), TEXT("Slots"), TEXT("Tables")}) {
        TestTrue(FString::Printf(TEXT("the message names %s"), Setting),
            Errors.ContainsByPredicate([Setting](const FText &Error) { return Error.ToString().Contains(Setting); }));
    }
    return true;
}
#endif

#endif
