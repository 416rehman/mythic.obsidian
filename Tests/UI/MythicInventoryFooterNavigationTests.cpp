// Copyright Stellar Games. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Player/MythicPlayerController.h"
#include "Itemization/Inventory/InventorySlotDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ViewModels/InventoryVM.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Itemization/MythicTags_Inventory.h"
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
    Page->MoveButton = NewObject<UMythicBoundActionButton>(Page, ButtonClass);
    UTileView *Bag = NewObject<UTileView>(Page);
    UListView *Equipment = NewObject<UListView>(Page);
    UButton *PreviousDestination = NewObject<UButton>(Page);
    Bag->SetNavigationRuleBase(EUINavigation::Down, EUINavigationRule::Stop);
    Equipment->SetNavigationRuleExplicit(EUINavigation::Down, PreviousDestination);
    Bag->SetNavigationRuleExplicit(EUINavigation::Left, Equipment);

    Page->ConnectInventoryFooter(Bag);
    TestTrue(TEXT("the bag boundary reaches Move"),
             Bag->Navigation->Down.Rule == EUINavigationRule::Explicit
                 && Bag->Navigation->Down.Widget.Get() == Page->MoveButton);
    TestTrue(TEXT("worn items keep their own route to the category strip"),
             Equipment->Navigation->Down.Widget.Get() == PreviousDestination);
    TestTrue(TEXT("Up from Move returns to the bag"),
             Page->MoveButton->Navigation->Up.Widget.Get() == Bag);
    TestTrue(TEXT("the existing horizontal equipment crossing is preserved"),
             Bag->Navigation->Left.Widget.Get() == Equipment);

    // Reconnecting a borrowed tree must not replace its original HUD rules with our temporary rules.
    Page->ConnectInventoryFooter(Bag);
    Page->RestoreInventoryFooterNavigation();
    TestTrue(TEXT("returning the bag restores its original boundary rule"),
             Bag->Navigation->Down.Rule == EUINavigationRule::Stop
                 && !Bag->Navigation->Down.Widget.IsValid());
    TestTrue(TEXT("returning equipment restores its original explicit destination"),
             Equipment->Navigation->Down.Rule == EUINavigationRule::Explicit
                 && Equipment->Navigation->Down.Widget.Get() == PreviousDestination);
    TestTrue(TEXT("a closed page keeps no footer route into the returned inventory"),
             Page->BorrowedFooterDownRules.IsEmpty()
                 && Page->MoveButton->Navigation->Up.Rule == EUINavigationRule::Escape
                 && !Page->MoveButton->Navigation->Up.Widget.IsValid());

    // A reopened page also works with no equipment strip and a previously unconfigured bag.
    UTileView *NextBag = NewObject<UTileView>(Page);
    Page->ConnectInventoryFooter(NextBag);
    TestTrue(TEXT("a bag-only layout reaches the same footer"),
             NextBag->Navigation->Down.Widget.Get() == Page->MoveButton
                 && Page->MoveButton->Navigation->Up.Widget.Get() == NextBag);
    Page->RestoreInventoryFooterNavigation();
    TestTrue(TEXT("an originally unconfigured bag returns to default navigation"),
             NextBag->Navigation->Down.Rule == EUINavigationRule::Escape
                 && !NextBag->Navigation->Down.Widget.IsValid());
    AddInfo(TEXT("This checks the live widget navigation lifecycle; physical keyboard/controller boundary delivery requires PIE."));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGroupLabelsTest, "Mythic.Arch.UI.InventoryGroups",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicGroupLabelsTest::RunTest(const FString &) {
    const auto *Source = LoadObject<UInventoryProfile>(nullptr,
        TEXT("/Game/Mythic/Itemization/Profiles/Player/DA_InvProfile_Player.DA_InvProfile_Player"));
    if (!TestNotNull(TEXT("player profile"), Source)) return false;
    auto *Inventory = NewObject<UMythicInventoryComponent>();
    auto *Profile = DuplicateObject<UInventoryProfile>(Source, Inventory);
    Inventory->InventoryProfile = Profile;
    FMythicInventorySlotEntry::VisitProfile(*Profile, [Inventory](const auto &Entry) {
        Inventory->GetAllSlotsMutable().Add(Entry);
    });
    auto *View = NewObject<UInventoryVM>();
    View->InitializeFromInventoryComponent(Inventory);
    if (!TestTrue(TEXT("the bag and the loadout both have categories"),
            !View->InventoryTabs.IsEmpty() && !View->EquipmentTabs.IsEmpty())) return false;

    const auto CheckNames = [this, Profile](const auto &Tabs) {
        int32 Previous = MIN_int32;
        for (const auto &Tab : Tabs) {
            const auto &Group = Profile->SlotGroups.FindChecked(Tab->GetGroupTag());
            TestTrue(TEXT("authored group order"), Group.DisplayOrder >= Previous);
            Previous = Group.DisplayOrder;
            const FText Name = Tab->GetTabName();
            TestFalse(TEXT("every category has a name"), Name.IsEmptyOrWhitespace());
            TestFalse(TEXT("a category never prints the gameplay tag"), Name.ToString() == Tab->GetGroupTag().ToString());
            if (!Group.GroupName.IsEmptyOrWhitespace()) {
                TestTrue(TEXT("preserve the authored name"), Name.IdenticalTo(Group.GroupName));
            }
        }
    };
    CheckNames(View->InventoryTabs);
    CheckNames(View->EquipmentTabs);

    if (!TestTrue(TEXT("separate compartments"), View->InventoryTabs.Num() > 1)) return false;
    auto *First = View->InventoryTabs[0].Get();
    auto *Goods = View->InventoryTabs.Last().Get();
    View->OpenBackpack();
    TestTrue(TEXT("an empty pack opens on its first group"), View->SelectionVM->GetSelectedTabVM() == First);
    if (!TestFalse(TEXT("the groups have room for a purchase"), Goods->Slots.IsEmpty() || First->Slots.IsEmpty())) return false;
    auto *Coin = First->Slots[0].Get();
    Coin->SetItemType(ITEMIZATION_TYPE_CURRENCY);
    Coin->SetQuantity(3);
    View->TotalCurrency = Coin->GetQuantity();
    View->OpenBackpack();
    TestTrue(TEXT("a purse alone leaves the initial category in place"), View->SelectionVM->GetSelectedTabVM() == First);
    TestTrue(TEXT("a single stack has its amount in the purse"), View->PocketQuantity(*Coin).IsEmpty());
    ++View->TotalCurrency;
    TestEqual(TEXT("a split stack has its own transferable quantity"), View->PocketQuantity(*Coin).ToString(), Coin->GetQuantityText().ToString());
    auto *Stack = Goods->Slots.Last().Get();
    Stack->SetQuantity(View->TotalCurrency);
    TestFalse(TEXT("a purchase with the same quantity keeps its label"), View->PocketQuantity(*Stack).IsEmpty());
    TestTrue(TEXT("a purchase leaves the open pack in place"), View->SelectionVM->GetSelectedTabVM() == First);
    View->OpenBackpack();
    TestTrue(TEXT("reopening finds the first purchase and its pocket"),
        View->SelectionVM->GetSelectedTabVM() == Goods && View->SelectionVM->GetSelectedSlotVM() == Stack);
    Stack->SetQuantity(0);
    Coin->SetItemType({});
    Coin->SetQuantity(1);
    View->OpenBackpack();
    TestTrue(TEXT("a sold stack no longer claims the opening view"), View->SelectionVM->GetSelectedTabVM() == First);
    View->RememberCategory();
    View->SelectionVM->SetSelectedTabVM(Goods);
    View->OpenBackpack();
    TestTrue(TEXT("an intentionally empty section stays selected"), View->SelectionVM->GetSelectedTabVM() == Goods);

    const FGameplayTag Key = Goods->GetGroupTag();
    for (auto &Pair : Profile->SlotGroups) {
        Pair.Value.GroupName = INVTEXT(" ");
        Pair.Value.DisplayOrder = 0;
    }
    View->InitializeFromInventoryComponent(Inventory);
    TestTrue(TEXT("selection survives a change of label and order"),
        View->SelectionVM->GetSelectedTabVM() && View->SelectionVM->GetSelectedTabVM()->GetGroupTag() == Key);
    CheckNames(View->InventoryTabs);
    CheckNames(View->EquipmentTabs);

    TSet<FString> Names;
    const auto CheckDistinct = [this, &Names](const auto &Tabs) {
        int32 Last = INDEX_NONE;
        for (const auto &Tab : Tabs) {
            if (!TestFalse(TEXT("a category owns slots"), Tab->Slots.IsEmpty())) continue;
            const int32 Start = Tab->Slots[0]->GetAbsoluteIndex();
            TestTrue(TEXT("tied groups keep slot order"), Start > Last);
            Last = Start;
            Names.Add(Tab->GetTabName().ToString());
        }
    };
    CheckDistinct(View->InventoryTabs);
    CheckDistinct(View->EquipmentTabs);
    TestEqual(TEXT("each fallback identifies a different group"),
              Names.Num(), View->InventoryTabs.Num() + View->EquipmentTabs.Num());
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
