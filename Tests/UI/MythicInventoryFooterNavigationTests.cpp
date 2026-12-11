// Copyright Stellar Games. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Player/MythicPlayerController.h"
#include "Itemization/Inventory/InventorySlotDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ViewModels/InventoryVM.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "MVVMSubsystem.h"
#include "UI/Inventory/MythicItemDetailsWidget.h"
#include "View/MVVMView.h"
#include "Misc/AutomationTest.h"
#include "Components/Button.h"
#include "Components/ListView.h"
#include "Components/TileView.h"
#include "UI/Menu/MythicCharacterPageWidget.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicBoundActionButton.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicInventoryFooterNavigationTest,
    "Mythic.UI.Inventory.FooterNavigation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicInventoryFooterNavigationTest::RunTest(const FString &Parameters) {
    UClass *ButtonClass = FMythicUIStyle::Get().ActionButtonClass.LoadSynchronous();
    if (!TestTrue(TEXT("the real footer button class is available and concrete"),
                  ButtonClass && ButtonClass->IsChildOf(UMythicBoundActionButton::StaticClass())
                      && !ButtonClass->HasAnyClassFlags(CLASS_Abstract))) {
        return false;
    }
    UMythicCharacterPageWidget *Page = NewObject<UMythicCharacterPageWidget>();
    Page->CustomizeButton = NewObject<UMythicBoundActionButton>(Page, ButtonClass);
    UTileView *Bag = NewObject<UTileView>(Page);
    UListView *Equipment = NewObject<UListView>(Page);
    UButton *PreviousDestination = NewObject<UButton>(Page);
    Bag->SetNavigationRuleBase(EUINavigation::Down, EUINavigationRule::Stop);
    Equipment->SetNavigationRuleExplicit(EUINavigation::Down, PreviousDestination);
    Bag->SetNavigationRuleExplicit(EUINavigation::Left, Equipment);

    Page->ConnectInventoryFooter(Bag, Equipment);
    TestTrue(TEXT("the bag boundary reaches Customize"),
             Bag->Navigation->Down.Rule == EUINavigationRule::Explicit
                 && Bag->Navigation->Down.Widget.Get() == Page->CustomizeButton);
    TestTrue(TEXT("the final equipment boundary reaches Customize"),
             Equipment->Navigation->Down.Widget.Get() == Page->CustomizeButton);
    TestTrue(TEXT("Up from Customize returns to the bag"),
             Page->CustomizeButton->Navigation->Up.Widget.Get() == Bag);
    TestTrue(TEXT("the existing horizontal equipment crossing is preserved"),
             Bag->Navigation->Left.Widget.Get() == Equipment);

    // Reconnecting a borrowed tree must not replace its original HUD rules with our temporary rules.
    Page->ConnectInventoryFooter(Bag, Equipment);
    Page->RestoreInventoryFooterNavigation();
    TestTrue(TEXT("returning the bag restores its original boundary rule"),
             Bag->Navigation->Down.Rule == EUINavigationRule::Stop
                 && !Bag->Navigation->Down.Widget.IsValid());
    TestTrue(TEXT("returning equipment restores its original explicit destination"),
             Equipment->Navigation->Down.Rule == EUINavigationRule::Explicit
                 && Equipment->Navigation->Down.Widget.Get() == PreviousDestination);
    TestTrue(TEXT("a closed page keeps no footer route into the returned inventory"),
             Page->BorrowedFooterDownRules.IsEmpty()
                 && Page->CustomizeButton->Navigation->Up.Rule == EUINavigationRule::Escape
                 && !Page->CustomizeButton->Navigation->Up.Widget.IsValid());

    // A reopened page also works with no equipment strip and a previously unconfigured bag.
    UTileView *NextBag = NewObject<UTileView>(Page);
    Page->ConnectInventoryFooter(NextBag, nullptr);
    TestTrue(TEXT("a bag-only layout reaches the same footer"),
             NextBag->Navigation->Down.Widget.Get() == Page->CustomizeButton
                 && Page->CustomizeButton->Navigation->Up.Widget.Get() == NextBag);
    Page->RestoreInventoryFooterNavigation();
    TestTrue(TEXT("an originally unconfigured bag returns to default navigation"),
             NextBag->Navigation->Down.Rule == EUINavigationRule::Escape
                 && !NextBag->Navigation->Down.Widget.IsValid());
    AddInfo(TEXT("This checks the live widget navigation lifecycle; physical keyboard/controller boundary delivery requires PIE."));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicInventoryDetailsSourceTest,
    "Mythic.UI.Inventory.ClearDetailsSource",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicInventoryDetailsSourceTest::RunTest(const FString &Parameters) {
    UClass *Class = LoadClass<UMythicItemDetailsWidget>(nullptr, TEXT("/Game/Mythic/UI/Inventory/ItemDetails/WBP_ItemDetails.WBP_ItemDetails_C"));
    if (!TestNotNull(TEXT("authored item details widget class"), Class)) {
        return false;
    }
    UGameInstance *Instance = NewObject<UGameInstance>(GEngine);
    Instance->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Instance); };
    AMythicPlayerController *Controller = Instance->GetWorld()->SpawnActor<AMythicPlayerController>();
    if (!TestNotNull(TEXT("card owner"), Controller)) {
        return false;
    }
    Instance->GetWorld()->AddController(Controller);
    Controller->SetPlayer(NewObject<ULocalPlayer>(GEngine));
    UMythicItemDetailsWidget *Card = CreateWidget<UMythicItemDetailsWidget>(Controller, Class);
    if (!TestNotNull(TEXT("constructed details card"), Card)) {
        return false;
    }
    const TSharedRef<SWidget> SlateCard = Card->TakeWidget();
    UMVVMView *View = UMVVMSubsystem::GetViewFromUserWidget(Card);
    if (!TestNotNull(TEXT("authored MVVM view"), View)) {
        return false;
    }
    const FName SlotSource(TEXT("ItemSlotVM"));
    UMythicInventoryComponent *Inventory = NewObject<UMythicInventoryComponent>(Controller);
    UMythicItemInstance *Item = NewObject<UMythicItemInstance>(Controller);
    Item->SetOwner(Controller);
    if (!TestTrue(TEXT("inventory owner accepted the replicated item"), Item->GetOwningActor() == Controller)) {
        return false;
    }
    Item->InitializeFixtureForTests(NewObject<UItemDefinition>(Controller), 1, 1);
    FMythicInventorySlotEntry &Entry = Inventory->GetAllSlotsMutable().AddDefaulted_GetRef();
    Entry.SlottedItemInstance = Item;
    Entry.SlotDefinition = NewObject<UInventorySlotDefinition>(Inventory);
    UInventoryVM *InventoryVM = NewObject<UInventoryVM>(Instance);
    InventoryVM->InitializeFromInventoryComponent(Inventory);
    UItemSlotVM *Slot = InventoryVM->FindSlotByItemGuid(Item->GetItemInstanceGuid());
    if (!TestNotNull(TEXT("occupied slot viewmodel"), Slot)) {
        return false;
    }
    UMythicCharacterPageWidget *Page = NewObject<UMythicCharacterPageWidget>(Instance);
    Page->DetailsCard = Card;
    Page->HoveredDetailsSlot = Slot;
    Page->ShowDetailsFor(Slot);
    TestTrue(TEXT("hovering an occupied slot binds its item details"), View->GetViewModel(SlotSource).GetObject() == Slot);
    Page->ShowDetailsFor(nullptr);
    TestNull(TEXT("dismissing the inventory card releases its slot"), View->GetViewModel(SlotSource).GetObject());
    TestTrue(TEXT("dismissed card is hidden"), Card->GetVisibility() == ESlateVisibility::Collapsed);
    return true;
}

#endif
