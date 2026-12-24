#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Itemization/Inventory/Fragments/Actionable/ConsumableEffectFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicPlayerController.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicInventoryRestoreTest, "Mythic.Itemization.Inventory.Restore",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicInventoryRestoreTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    AMythicPlayerController *Player = World->SpawnActor<AMythicPlayerController>();
    UMythicItemFactorySubsystem *Factory = Game->GetSubsystem<UMythicItemFactorySubsystem>();
    UItemDefinition *Apple = LoadObject<UItemDefinition>(nullptr,
        TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/Apple.Apple"));
    if (!TestNotNull(TEXT("player"), Player) || !TestNotNull(TEXT("item factory"), Factory) || !TestNotNull(TEXT("authored Apple"), Apple)) {
        return false;
    }

    UMythicInventoryComponent *PlayerInventory = Player->GetInventoryView()[0];
    UInventoryProfile *Profile = NewObject<UInventoryProfile>(PlayerInventory);
    FInventoryProfileEntry Entry;
    Entry.SlotDefinition = NewObject<UInventorySlotDefinition>(Profile);
    Entry.Count = 2;
    FInventorySlotGroup Group;
    Group.Slots.Add(Entry);
    Profile->SlotGroups.Add(FGameplayTag::RequestGameplayTag(TEXT("Inventory.Group.Inv.Equipment")), Group);
    PlayerInventory->InventoryProfile = Profile;
    PlayerInventory->InitializeSlots();

    TestTrue(TEXT("the player inventory replicates"), PlayerInventory->GetIsReplicated());
    FMythicCreateItemRequest Request;
    Request.ItemDefinition = Apple;
    Request.OwningActor = Player;
    const FMythicCreateItemResult Created = Factory->CreateItemReady(Request);
    if (!TestTrue(TEXT("factory creates a real Apple"), Created.IsSuccess())) {
        return false;
    }
    UMythicItemInstance *Item = Created.Item.Get();
    const UConsumableEffectFragment *Fragment = Item->GetFragment<UConsumableEffectFragment>();
    if (!TestNotNull(TEXT("the Apple has its real replicated consumable fragment"), Fragment)
        || !TestTrue(TEXT("the player inventory holds the exact factory item"), PlayerInventory->SetItemInSlot(0, Item))) {
        return false;
    }
    TestFalse(TEXT("the item no longer uses actor-wide replication"), Player->IsReplicatedSubObjectRegistered(Item));
    TestTrue(TEXT("the initial player slot registers the item"), Player->IsActorComponentReplicatedSubObjectRegistered(PlayerInventory, Item));
    TestTrue(TEXT("the initial player slot registers the fragment"), Player->IsActorComponentReplicatedSubObjectRegistered(PlayerInventory, Fragment));

    const FGuid OriginalGuid = Item->GetItemInstanceGuid();
    FSerializedInventoryData Snapshot;
    const FMythicInventoryRestoreContext ResidentContext{FGuid::NewGuid(), TEXT("resident/test-ownership")};
    if (!TestTrue(TEXT("the saved inventory captures the item and its empty neighbor"),
                  FSerializedInventoryData::Serialize(PlayerInventory, Snapshot, ResidentContext))
        || !TestEqual(TEXT("both carried slots are represented"), Snapshot.Slots.Num(), Entry.Count)) {
        return false;
    }

    const auto Additional = Factory->CreateItemReady(Request);
    auto *Displaced = Additional.Item.Get();
    if (!TestTrue(TEXT("another physical item occupies the formerly empty slot"),
                  Additional.IsSuccess() && PlayerInventory->SetItemInSlot(1, Displaced))) {
        return false;
    }
    auto Duplicate = Snapshot;
    Duplicate.Slots[1] = Duplicate.Slots[0];
    AddExpectedError(TEXT("Inventory restore rejected the staged layout"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("two payloads cannot mint the same physical item"),
              FSerializedInventoryData::Deserialize(PlayerInventory, Duplicate, ResidentContext, Player));
    TestTrue(TEXT("failed staging keeps both live owners and fragment registration"),
             PlayerInventory->GetItem(0) == Item && PlayerInventory->GetItem(1) == Displaced
             && Player->IsActorComponentReplicatedSubObjectRegistered(PlayerInventory, Item)
             && Player->IsActorComponentReplicatedSubObjectRegistered(PlayerInventory, Fragment)
             && Player->IsActorComponentReplicatedSubObjectRegistered(PlayerInventory, Displaced));

    auto Unmapped = Snapshot;
    Unmapped.Slots[0].SlotDefinition = FSoftObjectPath(Apple);
    AddExpectedError(TEXT("no destination for occupied slot"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("a changed profile cannot silently discard a saved item"),
              FSerializedInventoryData::Deserialize(PlayerInventory, Unmapped, ResidentContext, Player));
    TestTrue(TEXT("the original loadout survives a rejected remap"),
             PlayerInventory->GetItem(0) == Item && PlayerInventory->GetItem(1) == Displaced);

    if (!TestTrue(TEXT("restore replaces occupied slots and clears saved empties together"),
                  FSerializedInventoryData::Deserialize(PlayerInventory, Snapshot, ResidentContext, Player))) {
        return false;
    }
    TestNull(TEXT("restore clears the item added after the checkpoint"), PlayerInventory->GetItem(1));
    TestFalse(TEXT("both displaced objects and the original fragment retire"),
              IsValid(Item) || IsValid(Displaced) || IsValid(Fragment));
    TestFalse(TEXT("no retired object remains on the component's replication list"),
              Player->IsActorComponentReplicatedSubObjectRegistered(PlayerInventory, Item)
              || Player->IsActorComponentReplicatedSubObjectRegistered(PlayerInventory, Fragment)
              || Player->IsActorComponentReplicatedSubObjectRegistered(PlayerInventory, Displaced));

    auto *Restored = PlayerInventory->GetItem(0);
    if (!TestNotNull(TEXT("restored Apple"), Restored)) {
        return false;
    }
    TestEqual(TEXT("restore preserves the physical identity"), Restored->GetItemInstanceGuid(), OriginalGuid);
    const auto *RestoredFragment = Restored->GetFragment<UConsumableEffectFragment>();
    TestTrue(TEXT("only the replacement and its fragment replicate from the live slot"),
             RestoredFragment && Restored->GetInventoryComponent() == PlayerInventory && Restored->GetSlot() == 0
             && Player->IsActorComponentReplicatedSubObjectRegistered(PlayerInventory, Restored)
             && Player->IsActorComponentReplicatedSubObjectRegistered(PlayerInventory, RestoredFragment));
    return true;
}

#endif
