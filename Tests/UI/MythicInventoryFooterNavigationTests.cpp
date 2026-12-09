// Copyright Stellar Games. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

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

#endif
