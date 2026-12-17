
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/Combat/MythicCombatPresentationProjection.h"
#include "GAS/Combat/MythicEntityCombatPresentationComponent.h"
#include "GameFramework/Character.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/MythicInteractionComponent.h"
#include "Itemization/Inventory/InventorySlotDefinition.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationView.h"
#include "Itemization/Loot/MythicWorldItem.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicPlayerController.h"
#include "Tests/Itemization/MythicCurrencyWalletTestTypes.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWorldItemPickupTest,
    "Mythic.Itemization.WorldItemPickup",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldItemPickupTest::RunTest(const FString &Parameters) {
    TestTrue(TEXT("a large stack (e.g. 999 gold / mats) auto-picks up"), AMythicWorldItem::ShouldAutoPickup(999));
    TestTrue(TEXT("a small stack (max 2) auto-picks up"), AMythicWorldItem::ShouldAutoPickup(2));
    TestFalse(TEXT("a unique / non-stacking item (max 1) does NOT auto-pick up — prompted pickup only"), AMythicWorldItem::ShouldAutoPickup(1));
    TestFalse(TEXT("an unset stack size (0) does NOT auto-pick up (defensive: never hoover unknowns)"), AMythicWorldItem::ShouldAutoPickup(0));
    TestFalse(TEXT("a negative/garbage stack size does NOT auto-pick up (defensive)"), AMythicWorldItem::ShouldAutoPickup(-5));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWorldItemPickupAuthorityRangeTest,
    "Mythic.Itemization.WorldItemPickup.AuthorityRange",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldItemPickupAuthorityRangeTest::RunTest(const FString &) {
    if (!TestNotNull(TEXT("engine exists"), GEngine)) {
        return false;
    }
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    UWorld *World = Game->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    if (!World->AreActorsInitialized()) {
        World->InitializeActorsForPlay(FURL());
    }

    AMythicPlayerController *Controller = World->SpawnActor<AMythicPlayerController>();
    ACharacter *Pawn = World->SpawnActor<ACharacter>();
    AMythicWorldItem *Drop = World->SpawnActor<AMythicWorldItem>();
    if (!TestNotNull(TEXT("authority controller spawned"), Controller)
        || !TestNotNull(TEXT("player pawn spawned"), Pawn)
        || !TestNotNull(TEXT("world drop spawned"), Drop)) {
        return false;
    }
    const UAbilitySystemComponent *DropAbilitySystem =
        FMythicCombatPresentationProjectionRules::ResolveAbilitySystem(Drop);
    TestNull(TEXT("a world drop has no ability system"), DropAbilitySystem);

    Controller->Possess(Pawn);
    if (!TestTrue(TEXT("controller possesses the pawn on authority"),
                  Controller->HasAuthority() && Controller->GetPawn().Get() == Pawn)) {
        return false;
    }

    UMythicInventoryComponent *Inventory = Controller->GetInventoryComponent();
    if (!TestNotNull(TEXT("controller owns its player inventory"), Inventory)) {
        return false;
    }
    Inventory->GetAllSlotsMutable().SetNum(1);
    Inventory->GetAllSlotsMutable()[0].SlotDefinition = NewObject<UInventorySlotDefinition>(Inventory);
    UItemDefinition *Definition = NewObject<UItemDefinition>(Game);
    Definition->StackSizeMax = 1;
    UMythicItemInstance *Item = NewObject<UMythicItemInstance>(Drop);
    Item->SetOwner(Drop);
    Item->InitializeFixtureForTests(Definition, 1, 1);
    Drop->SetItemInstance(Item);
    const auto DropSubject = Drop->FindComponentByClass<UMythicEntityPresentationComponent>()->GetPresentationInstance();
    const FMythicEntityPresentationView DropView(World, DropSubject);
    if (!TestTrue(TEXT("the public item resolves to the drop"), DropView.GetOwner() == Drop)) return false;
    const auto Read = FMythicCombatPresentationProjectionRules::BuildAuthorityRequest(
        DropView, Pawn, Controller->GetAbilitySystemComponent(), {});
    TestEqual(TEXT("focusing a world drop has no combat level"), Read.SubjectCombatLevel, 0);
    TestFalse(TEXT("a public item has no combat assessment"), Read.AssessmentInputs.bAssessmentPermitted);

    const UMythicInteractionComponent *Interaction =
        Controller->FindComponentByClass<UMythicInteractionComponent>();
    const double Reach = (Interaction
        ? Interaction : GetDefault<UMythicInteractionComponent>())->InteractionRange;
    const FVector PlayerLocation = Pawn->GetActorLocation();
    Drop->SetActorLocation(PlayerLocation + FVector(Reach + 100.0, 0.0, 0.0));
    TArray<FMythicContextActionOffer> Offers;
    Drop->GatherContextActions_Implementation(Controller, DropSubject, Offers);
    TestTrue(TEXT("a distant drop grants neither world-item action"), Offers.IsEmpty());
    Inventory->PickupItem(Drop);
    if (!TestTrue(TEXT("a distant pickup keeps the drop and its original item"),
                  IsValid(Drop) && Drop->ItemInstance == Item && Item->GetOwningActor() == Drop)
        || !TestNull(TEXT("a distant pickup leaves the inventory empty"), Inventory->GetItem(0))) {
        return false;
    }

    Drop->SetActorLocation(PlayerLocation + FVector(Reach * 0.5, 0.0, 0.0));
    TestTrue(TEXT("pickup preview recognizes a compatible empty slot"), Inventory->HasRoomForPickup(Item));
    Drop->GatherContextActions_Implementation(Controller, DropSubject, Offers);
    if (TestEqual(TEXT("a reachable drop grants pickup and dismantle"), Offers.Num(), 2)) {
        const UMythicContextActionDefinition *Pickup = Offers[0].Definition;
        const UMythicContextActionDefinition *Dismantle = Offers[1].Definition;
        TestEqual(TEXT("pickup uses tap"), Pickup->HoldDurationSeconds, 0.0f);
        TestEqual(TEXT("dismantle requires a one-second authority hold"), Dismantle->HoldDurationSeconds, 1.0f);
        TestTrue(TEXT("both actions share the Interact mapping"), Pickup->CommonUIInputActionTag.IsValid()
            && Pickup->CommonUIInputActionTag == Dismantle->CommonUIInputActionTag);
        FGameplayTag Failure;
        TestFalse(TEXT("a stale dismantle offer cannot execute"), Drop->CanExecuteContextAction_Implementation(
            Controller, DropSubject, Dismantle->ActionTag, Offers[1].SourceRevision - 1, Failure));
    }
    Inventory->PickupItem(Drop);
    TestTrue(TEXT("an in-range pickup transfers the exact item to the player inventory"),
             Inventory->GetItem(0) == Item && Item->GetOwningActor() == Controller);
    TestTrue(TEXT("a complete pickup removes the world actor"), !IsValid(Drop));

    AMythicWorldItem *Overflow = World->SpawnActor<AMythicWorldItem>();
    if (!TestNotNull(TEXT("the next world drop spawned"), Overflow)) {
        return false;
    }
    UMythicItemInstance *OverflowItem = NewObject<UMythicItemInstance>(Overflow);
    OverflowItem->SetOwner(Overflow);
    OverflowItem->InitializeFixtureForTests(Definition, 1, 1);
    Overflow->SetItemInstance(OverflowItem);
    const auto OverflowSubject = Overflow->FindComponentByClass<UMythicEntityPresentationComponent>()->GetPresentationInstance();
    TestFalse(TEXT("pickup preview recognizes exhausted capacity"), Inventory->HasRoomForPickup(OverflowItem));
    Definition->StackSizeMax = 2;
    TestTrue(TEXT("pickup preview recognizes room in a compatible stack"), Inventory->HasRoomForPickup(OverflowItem));
    Definition->StackSizeMax = 1;
    Overflow->SetActorLocation(PlayerLocation + FVector(Reach * 0.5, 0.0, 0.0));
    const TStrongObjectPtr<UMythicCurrencyWalletNoticeListener> Notices(
        NewObject<UMythicCurrencyWalletNoticeListener>(Game));
    Notices->Bind(Controller);
    Offers.Reset();
    Overflow->GatherContextActions_Implementation(Controller, OverflowSubject, Offers);
    if (TestEqual(TEXT("authority exposes both actions before the local capacity preview"), Offers.Num(), 2)) {
        FGameplayTag Failure;
        TestTrue(TEXT("world item identifies blocked pickup"),
                 Overflow->IsPickupBlockedByCapacity(Controller, Offers[0].Definition->ActionTag));
        TestFalse(TEXT("capacity does not block dismantle"),
                  Overflow->IsPickupBlockedByCapacity(Controller, Offers[1].Definition->ActionTag));
        TestFalse(TEXT("context pickup rejects a full inventory"), Overflow->ExecuteContextAction_Implementation(
            Controller, OverflowSubject, Offers[0].Definition->ActionTag, Offers[0].SourceRevision, Failure));
        TestEqual(TEXT("context pickup reports inventory full"), Failure, CONTEXT_ACTION_REASON_INVENTORY_FULL.GetTag());
        TestEqual(TEXT("context pickup leaves rejection feedback to its caller"), Notices->NoticeCount, 0);
    }
    Inventory->PickupItem(Overflow);
    TestTrue(TEXT("the owning player receives the inventory-full warning"),
             Notices->NoticeCount == 1 && Notices->LastNotice.Kind == EMythicNoticeKind::Warning
             && Notices->LastNotice.StackKey == FName(TEXT("Inventory.Full")));
    TestTrue(TEXT("a full inventory leaves the uncollected item in the world"),
             IsValid(Overflow) && Overflow->ItemInstance == OverflowItem
             && Inventory->GetItem(0) == Item);

    UMythicLootManagerSubsystem *Loot = NewObject<UMythicLootManagerSubsystem>(Game);
    Overflow->SetActorLocation(PlayerLocation + FVector(Reach + 100.0, 0.0, 0.0));
    TestFalse(TEXT("dismantling rejects an out-of-range world item"), Loot->DestroyWorldItem(Overflow, Controller));
    if (TestTrue(TEXT("dismantling also requires server-side reach"), IsValid(Overflow))) {
        Overflow->SetActorLocation(PlayerLocation + FVector(Reach * 0.5, 0.0, 0.0));
        TestTrue(TEXT("dismantling reports successful destruction"), Loot->DestroyWorldItem(Overflow, Controller));
        TestTrue(TEXT("the authority dismantles the in-range world item"), !IsValid(Overflow));
    }
    return true;
}
#endif
