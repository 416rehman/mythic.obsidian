
#include "Misc/AutomationTest.h"
#include "Itemization/Storage/MythicContainerStock.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/Inventory/InventoryProfile.h"
#include "Itemization/Inventory/InventorySlotDefinition.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Storage/MythicStorageContainer.h"
#include "Misc/ScopeExit.h"
#include "Rewards/LootReward.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicContainerStockTest,
    "Mythic.Itemization.ContainerStock",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

namespace {
    MythicContainerStock::FStockEntry MakeStockEntry(float Override, int32 Min = 1, int32 Max = 1, bool bStackable = false) {
        MythicContainerStock::FStockEntry E;
        E.OverrideDropChance = Override;
        E.StackMin = Min;
        E.StackMax = Max;
        E.bStackable = bStackable;
        return E;
    }
}

bool FMythicContainerStockTest::RunTest(const FString &Parameters) {
    TArray<MythicContainerStock::FStockRoll> Rolls;

    {
        FRandomStream S(1);
        MythicContainerStock::RollStock({}, 1.0f, 10, 1.0f, S, Rolls);
        TestEqual(TEXT("no entries -> no rolls"), Rolls.Num(), 0);

        TArray<MythicContainerStock::FStockEntry> One = {MakeStockEntry(1.0f)};
        MythicContainerStock::RollStock(One, 1.0f, 0, 1.0f, S, Rolls);
        TestEqual(TEXT("MaxItems 0 -> no rolls"), Rolls.Num(), 0);

        MythicContainerStock::RollStock(One, 0.0f, 10, 1.0f, S, Rolls);
        TestEqual(TEXT("table DropChance 0 never procs"), Rolls.Num(), 0);
    }

    {
        TArray<MythicContainerStock::FStockEntry> Entries;
        for (int32 i = 0; i < 6; ++i) {
            Entries.Add(MakeStockEntry(1.0f));
        }

        for (int32 Seed = 1; Seed <= 50; ++Seed) {
            FRandomStream S(Seed);
            MythicContainerStock::RollStock(Entries, 1.0f, 3, 1.0f, S, Rolls);

            TestTrue(TEXT("certain table always yields at least one roll"), Rolls.Num() >= 1);
            TestTrue(TEXT("never exceeds MaxItems"), Rolls.Num() <= 3);

            TSet<int32> Seen;
            for (const MythicContainerStock::FStockRoll &R : Rolls) {
                TestTrue(TEXT("entry index in range"), Entries.IsValidIndex(R.EntryIndex));
                TestFalse(TEXT("no entry is picked twice in one pass"), Seen.Contains(R.EntryIndex));
                Seen.Add(R.EntryIndex);
                TestEqual(TEXT("non-stackable entry yields exactly 1"), R.Quantity, 1);
            }
        }
    }

    {
        const TArray<MythicContainerStock::FStockEntry> Shelf = {
            MakeStockEntry(.9f), MakeStockEntry(1.f), MakeStockEntry(.5f), MakeStockEntry(1.f)};
        for (int32 Seed = 1; Seed <= 50; ++Seed) {
            FRandomStream Stream(Seed);
            MythicContainerStock::RollStock(Shelf, 1.f, 3, .5f, Stream, Rolls);
            TestTrue(TEXT("Both staples survive every draw within the shelf limit"),
                Rolls.Num() >= 2 && Rolls.Num() <= 3 && Rolls[0].EntryIndex == 1 && Rolls[1].EntryIndex == 3);
        }
    }

    {
        TArray<MythicContainerStock::FStockEntry> Two = {MakeStockEntry(1.0f), MakeStockEntry(1.0f)};
        for (int32 Seed = 1; Seed <= 25; ++Seed) {
            FRandomStream S(Seed);
            MythicContainerStock::RollStock(Two, 1.0f, 99, 1.0f, S, Rolls);
            TestTrue(TEXT("cannot roll more lines than there are winners"), Rolls.Num() <= 2);
        }
    }

    {
        TArray<MythicContainerStock::FStockEntry> Mixed = {MakeStockEntry(0.0001f), MakeStockEntry(1.0f)};
        int32 OverriddenSeen = 0;
        int32 DefaultSeen = 0;
        for (int32 Seed = 1; Seed <= 200; ++Seed) {
            FRandomStream S(Seed);
            MythicContainerStock::RollStock(Mixed, 1.0f, 5, 1.0f, S, Rolls);
            for (const MythicContainerStock::FStockRoll &R : Rolls) {
                (R.EntryIndex == 0 ? OverriddenSeen : DefaultSeen)++;
            }
        }
        TestTrue(TEXT("a tiny override is respected instead of falling back to DefaultChance 1.0"),
                 OverriddenSeen * 10 < DefaultSeen);

        TArray<MythicContainerStock::FStockEntry> Forced = {MakeStockEntry(1.0f)};
        FRandomStream S(7);
        MythicContainerStock::RollStock(Forced, 1.0f, 5, 0.0f, S, Rolls);
        TestEqual(TEXT("a certain override survives DefaultChance 0"), Rolls.Num(), 1);
    }

    {
        TArray<MythicContainerStock::FStockEntry> Stacked = {MakeStockEntry(1.0f, 3, 7, true)};
        for (int32 Seed = 1; Seed <= 40; ++Seed) {
            FRandomStream S(Seed);
            MythicContainerStock::RollStock(Stacked, 1.0f, 1, 1.0f, S, Rolls);
            TestEqual(TEXT("stackable entry rolled"), Rolls.Num(), 1);
            TestTrue(TEXT("quantity within the authored range"), Rolls[0].Quantity >= 3 && Rolls[0].Quantity <= 7);
        }

        TArray<MythicContainerStock::FStockEntry> Inverted = {MakeStockEntry(1.0f, 9, 2, true)};
        FRandomStream S(3);
        MythicContainerStock::RollStock(Inverted, 1.0f, 1, 1.0f, S, Rolls);
        TestEqual(TEXT("inverted range still rolls"), Rolls.Num(), 1);
        TestTrue(TEXT("inverted range clamps into [2,9]"), Rolls[0].Quantity >= 2 && Rolls[0].Quantity <= 9);

        TArray<MythicContainerStock::FStockEntry> Zeroed = {MakeStockEntry(1.0f, 0, 0, true)};
        FRandomStream S2(4);
        MythicContainerStock::RollStock(Zeroed, 1.0f, 1, 1.0f, S2, Rolls);
        TestEqual(TEXT("zero range still yields one item"), Rolls[0].Quantity, 1);
    }

    {
        TArray<MythicContainerStock::FStockEntry> Entries = {
            MakeStockEntry(0.0f, 1, 4, true), MakeStockEntry(0.0f), MakeStockEntry(0.0f), MakeStockEntry(0.0f)
        };
        TArray<MythicContainerStock::FStockRoll> A, B;
        FRandomStream S1(12345);
        FRandomStream S2(12345);
        MythicContainerStock::RollStock(Entries, 0.8f, 3, 0.5f, S1, A);
        MythicContainerStock::RollStock(Entries, 0.8f, 3, 0.5f, S2, B);
        TestEqual(TEXT("same seed -> same roll count"), A.Num(), B.Num());
        for (int32 i = 0; i < A.Num(); ++i) {
            TestEqual(TEXT("same seed -> same entry"), A[i].EntryIndex, B[i].EntryIndex);
            TestEqual(TEXT("same seed -> same quantity"), A[i].Quantity, B[i].Quantity);
        }
    }

    {
        TArray<MythicContainerStock::FStockEntry> One = {MakeStockEntry(1.0f)};
        FRandomStream S(11);
        MythicContainerStock::RollStock(One, 1.0f, 1, 1.0f, S, Rolls);
        TestEqual(TEXT("first pass yields one"), Rolls.Num(), 1);
        MythicContainerStock::RollStock(One, 0.0f, 1, 1.0f, S, Rolls);
        TestEqual(TEXT("a failed pass clears the previous result"), Rolls.Num(), 0);
    }

    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicContainerStockPrewarmTest, "Mythic.Itemization.ContainerInitialStockPrewarm",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicContainerStockPrewarmTest::RunTest(const FString&) {
    UGameInstance* Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld* World = Game->GetWorld();
    auto* Items = Game->GetSubsystem<UItemizationSubsystem>();
    if (!TestNotNull(TEXT("The world has itemization"), Items)
        || !TestFalse(TEXT("Initial item loads are pending"), Items->AreItemCreationClosuresPrewarmed())) return false;

    World->InitializeActorsForPlay(FURL());
    auto SpawnChest = [&]() {
        auto* Chest = World->SpawnActorDeferred<AMythicStorageContainer>(AMythicStorageContainer::StaticClass(), FTransform::Identity);
        if (Chest) {
            Chest->StockTables.Add(NewObject<UMythicLootTable>(Chest));
            Chest->FinishSpawning(FTransform::Identity);
            if (!Chest->HasActorBegunPlay()) Chest->DispatchBeginPlay();
        }
        return Chest;
    };
    auto* Active = SpawnChest();
    auto* Unloaded = SpawnChest();
    if (!TestNotNull(TEXT("Live chest spawned"), Active) || !TestNotNull(TEXT("Streaming chest spawned"), Unloaded)) return false;

    auto& Ready = Items->OnItemCreationClosuresPrewarmed();
    TestTrue(TEXT("Both chests await the item closure"), Ready.IsBoundToObject(Active) && Ready.IsBoundToObject(Unloaded));
    Unloaded->Destroy();
    TestFalse(TEXT("EndPlay cancels a chest's pending stock"), Unloaded->InitialStockReady.IsValid());
    Ready.Broadcast(true, 0);
    TestFalse(TEXT("The live chest releases its stock callback during the broadcast"), Active->InitialStockReady.IsValid());
    TestFalse(TEXT("A second completion has no listener on the stocked chest"), Ready.IsBoundToObject(Active));

    {
        UGameInstance* RestoreGame = NewObject<UGameInstance>(GEngine);
        RestoreGame->InitializeStandalone();
        ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(RestoreGame); };
        UWorld* RestoreWorld = RestoreGame->GetWorld();
        auto* RestoreItems = RestoreGame->GetSubsystem<UItemizationSubsystem>();
        auto* Profile = NewObject<UInventoryProfile>(RestoreGame);
        auto* SlotDef = NewObject<UInventorySlotDefinition>(Profile);
        FInventoryProfileEntry Entry;
        Entry.SlotDefinition = SlotDef;
        Entry.Count = 2;
        FInventorySlotGroup Group;
        Group.SlotDomain = EMythicInventorySlotDomain::Carried;
        Group.bAppliesEquipmentEffects = false;
        Group.Slots.Add(Entry);
        Profile->SlotGroups.Add(FGameplayTag::RequestGameplayTag(TEXT("Inventory.Group.Inv.Equipment")), Group);

        auto* Def = NewObject<UItemDefinition>(RestoreGame);
        Def->ItemType = FGameplayTag::RequestGameplayTag(TEXT("Itemization.Type.Equipment.Gear.Head"));
        Def->StackSizeMax = 10;

        auto* Source = RestoreWorld->SpawnActor<AMythicStorageContainer>();
        if (!TestNotNull(TEXT("Source container spawned"), Source)
            || !TestNotNull(TEXT("Restore world has itemization"), RestoreItems)) return false;
        Source->GetContainerInventory()->InventoryProfile = Profile;
        Source->GetContainerInventory()->InitializeSlots();
        auto* Item = NewObject<UMythicItemInstance>(Source);
        Item->SetOwner(Source);
        Item->InitializeFixtureForTests(Def, 3, 1);
        const FGuid SavedGuid = Item->GetItemInstanceGuid();
        if (!TestTrue(TEXT("Source container accepts fixture item"),
            Source->GetContainerInventory()->SetItemInSlot(0, Item))) return false;
        TArray<uint8> Payload;
        Source->SerializeCustomData(Payload);
        if (!TestTrue(TEXT("Serialized container payload is non-empty"), Payload.Num() > 0)) return false;

        auto* Restored = RestoreWorld->SpawnActorDeferred<AMythicStorageContainer>(AMythicStorageContainer::StaticClass(), FTransform::Identity);
        if (!TestNotNull(TEXT("Deferred restore container spawned"), Restored)) return false;
        Restored->StockTables.Add(NewObject<UMythicLootTable>(Restored));
        Restored->GetContainerInventory()->InventoryProfile = Profile;
        Restored->FinishSpawning(FTransform::Identity);
        TestFalse(TEXT("Container has not begun play before World::BeginPlay"), Restored->HasActorBegunPlay());
        TestTrue(TEXT("Container inventory slots are empty prior to BeginPlay"),
            Restored->GetContainerInventory()->GetAllSlots().IsEmpty());

        Restored->DeserializeCustomData(Payload);
        TestEqual(TEXT("Pre-BeginPlay restore initializes container slots"),
            Restored->GetContainerInventory()->GetAllSlots().Num(), 2);
        auto* RestoredItem = Restored->GetContainerInventory()->GetItem(0);
        if (!TestNotNull(TEXT("Pre-BeginPlay restore populates slot 0 item"), RestoredItem)) return false;
        TestTrue(TEXT("Restored item keeps definition, stack count, and GUID"),
            RestoredItem->GetItemDefinition() == Def && RestoredItem->GetStacks() == 3
            && RestoredItem->GetItemInstanceGuid() == SavedGuid);

        RestoreWorld->InitializeActorsForPlay(FURL());
        if (!Restored->HasActorBegunPlay()) Restored->DispatchBeginPlay();
        TestTrue(TEXT("Container keeps restored item after BeginPlay"),
            Restored->GetContainerInventory()->GetItem(0) == RestoredItem);
        TestFalse(TEXT("Restored container suppresses initial stock prewarm listener"),
            RestoreItems->OnItemCreationClosuresPrewarmed().IsBoundToObject(Restored)
            || Restored->InitialStockReady.IsValid());
    }
    return true;
}
#endif
