// Copyright Stellar Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicPlayerController.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicInventoryClientMovePreflightTest,
    "Mythic.Itemization.Inventory.Actions.ClientPresentationPreflight",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicInventoryClientMovePreflightTest::RunTest(const FString &Parameters) {
    if (!TestNotNull(TEXT("engine exists"), GEngine)) return false;
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    if (!TestNotNull(TEXT("isolated fixture world exists"), World)) return false;
    AMythicPlayerController *Owner = World->SpawnActor<AMythicPlayerController>();
    AMythicPlayerController *OtherOwner = World->SpawnActor<AMythicPlayerController>();
    if (!TestNotNull(TEXT("source owner exists"), Owner)
        || !TestNotNull(TEXT("destination owner exists"), OtherOwner)) return false;
    if (!TestTrue(TEXT("item fixture owner has authority and supports registered subobjects"),
            Owner->HasAuthority() && Owner->IsUsingRegisteredSubObjectList())
        || !TestTrue(TEXT("destination fixture owner has authority and supports registered subobjects"),
            OtherOwner->HasAuthority() && OtherOwner->IsUsingRegisteredSubObjectList())) return false;
    UMythicInventoryComponent *Inventory = NewObject<UMythicInventoryComponent>(Owner);
    UMythicInventoryComponent *OtherInventory = NewObject<UMythicInventoryComponent>(OtherOwner);

    const FGameplayTag Head = FGameplayTag::RequestGameplayTag(
        TEXT("Itemization.Type.Equipment.Gear.Head"));
    const FGameplayTag Legs = FGameplayTag::RequestGameplayTag(
        TEXT("Itemization.Type.Equipment.Gear.Legs"));
    UItemDefinition *Definition = NewObject<UItemDefinition>(Game);
    Definition->ItemType = Head;
    Definition->Rarity = EItemRarity::Common;
    Definition->StackSizeMax = 1;
    UMythicItemInstance *Item = NewObject<UMythicItemInstance>(Owner);
    Item->SetOwner(Owner);
    if (!TestTrue(TEXT("source item accepted its registered owner"), Item->GetOwningActor() == Owner)) return false;
    Item->InitializeFixtureForTests(Definition, 1, 1);
    UMythicItemInstance *Occupant = NewObject<UMythicItemInstance>(Owner);
    Occupant->SetOwner(Owner);
    if (!TestTrue(TEXT("destination item accepted its registered owner"), Occupant->GetOwningActor() == Owner)) return false;
    Occupant->InitializeFixtureForTests(Definition, 1, 1);

    // Seed a replicated-looking snapshot while the isolated actors still hold authority.
    // Role changes below model a client replica; they do not claim a network transport test.
    TArray<FMythicInventorySlotEntry> &Slots = Inventory->GetAllSlotsMutable();
    Slots.SetNum(2);
    Slots[0].SlotDomain = EMythicInventorySlotDomain::Equipment;
    Slots[0].SlottedItemInstance = Item;
    Item->SetInventory(Inventory, 0);
    UInventorySlotDefinition *DestinationDefinition = NewObject<UInventorySlotDefinition>(Game);
    DestinationDefinition->WhitelistedItemTypes.AddTag(Head);
    Slots[1].SlotDefinition = DestinationDefinition;
    OtherInventory->GetAllSlotsMutable().SetNum(1);

    FMythicInventorySourceLocator Source;
    Source.Inventory = Inventory;
    Source.SlotIndex = 0;
    Source.ExpectedItemGuid = Item->GetItemInstanceGuid();
    Source.ExpectedQuantity = 1;
    FMythicInventoryTargetLocator Target;
    Target.Inventory = Inventory;
    Target.SlotIndex = 1;
    const auto Validate = [&]() { return Inventory->ValidatePlayerMoveItem(Source, Target); };
    const auto Unchanged = [&]() {
        TestTrue(TEXT("preflight/rejection preserves the source pointer"), Slots[0].SlottedItemInstance == Item);
        TestTrue(TEXT("preflight/rejection preserves source membership"), Item->GetInventoryComponent() == Inventory && Item->GetSlot() == 0);
        TestEqual(TEXT("preflight/rejection preserves source identity"), Item->GetItemInstanceGuid(), Source.ExpectedItemGuid);
        TestEqual(TEXT("preflight/rejection preserves source quantity"), Item->GetStacks(), 1);
    };

    TestEqual(TEXT("authority accepts the valid unequip destination"), Validate(), EMythicInventoryActionResult::Succeeded);
    Owner->SetRole(ROLE_AutonomousProxy);
    TestFalse(TEXT("the preflight fixture is a nonauthority replica"), Owner->HasAuthority());
    TestEqual(TEXT("client can present the same valid unequip destination"), Validate(), EMythicInventoryActionResult::Succeeded);
    Unchanged();

    int32 Moved = 77;
    TestEqual(TEXT("client preflight does not authorize a native mutation"),
        Inventory->TryPlayerMoveItem(Source, Target, Moved), EMythicInventoryActionResult::InvalidRequest);
    TestEqual(TEXT("rejected client mutation moves nothing"), Moved, 0);
    TestNull(TEXT("rejected client mutation leaves destination empty"), Slots[1].SlottedItemInstance.Get());
    Unchanged();

    Source.ExpectedItemGuid = FGuid::NewGuid();
    TestEqual(TEXT("client rejects a stale source GUID"), Validate(), EMythicInventoryActionResult::StaleSource);
    Source.ExpectedItemGuid = Item->GetItemInstanceGuid();
    Source.ExpectedQuantity = 2;
    TestEqual(TEXT("client rejects a stale source quantity"), Validate(), EMythicInventoryActionResult::StaleSource);
    Source.ExpectedQuantity = 1;
    Slots[0].bCanPlayerTake = false;
    TestEqual(TEXT("client preserves protected source policy"), Validate(), EMythicInventoryActionResult::SourceProtected);
    Slots[0].bCanPlayerTake = true;
    Slots[1].bCanPlayerPut = false;
    TestEqual(TEXT("client preserves protected destination policy"), Validate(), EMythicInventoryActionResult::TargetProtected);
    Slots[1].bCanPlayerPut = true;
    DestinationDefinition->WhitelistedItemTypes.Reset();
    DestinationDefinition->WhitelistedItemTypes.AddTag(Legs);
    TestEqual(TEXT("client rejects a helmet in a legs-only destination"), Validate(), EMythicInventoryActionResult::IncompatibleTarget);
    DestinationDefinition->WhitelistedItemTypes.Reset();
    DestinationDefinition->WhitelistedItemTypes.AddTag(Head);

    Slots[1].SlottedItemInstance = Occupant;
    Occupant->SetInventory(Inventory, 1);
    TestEqual(TEXT("client detects a destination filled since selection"), Validate(), EMythicInventoryActionResult::StaleTarget);
    Target.bExpectEmpty = false;
    Target.ExpectedOccupantGuid = Occupant->GetItemInstanceGuid();
    Target.ExpectedOccupantQuantity = 1;
    TestEqual(TEXT("client accepts an identity-checked compatible swap"), Validate(), EMythicInventoryActionResult::Succeeded);
    Target.ExpectedOccupantGuid = FGuid::NewGuid();
    TestEqual(TEXT("client rejects a replaced destination occupant"), Validate(), EMythicInventoryActionResult::StaleTarget);
    Target.ExpectedOccupantGuid = Occupant->GetItemInstanceGuid();
    Target.ExpectedOccupantQuantity = 2;
    TestEqual(TEXT("client rejects a changed destination quantity"), Validate(), EMythicInventoryActionResult::StaleTarget);
    Target.ExpectedOccupantQuantity = 1;
    TestTrue(TEXT("swap preflight never swaps the occupant"), Slots[1].SlottedItemInstance == Occupant && Occupant->GetSlot() == 1);
    Unchanged();

    // Exercise the destination guard independently of the source guard.
    Owner->SetRole(ROLE_Authority);
    OtherOwner->SetRole(ROLE_AutonomousProxy);
    FMythicInventoryTargetLocator OtherTarget;
    OtherTarget.Inventory = OtherInventory;
    OtherTarget.SlotIndex = 0;
    TestEqual(TEXT("read-only preflight can inspect a replicated destination"),
        Inventory->ValidatePlayerMoveItem(Source, OtherTarget), EMythicInventoryActionResult::Succeeded);
    Moved = 77;
    TestEqual(TEXT("native mutation still requires authority over its destination"),
        Inventory->TryPlayerMoveItem(Source, OtherTarget, Moved), EMythicInventoryActionResult::InvalidRequest);
    TestEqual(TEXT("rejected destination authority moves nothing"), Moved, 0);
    TestNull(TEXT("nonauthority destination remains empty"), OtherInventory->GetItem(0));
    Unchanged();
    OtherOwner->SetRole(ROLE_Authority);
    TestEqual(TEXT("authority policy still accepts the original compatible swap"), Validate(), EMythicInventoryActionResult::Succeeded);
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
