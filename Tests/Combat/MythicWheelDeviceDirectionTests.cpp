#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "UI/Controls/MythicGameplayWheel.h"
#include "UI/MythicUIKit.h"
#include "UI/Controls/MythicQuickUseHudCell.h"
#include "Components/HorizontalBox.h"
#include "Components/RichTextBlock.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/Fragments/Actionable/ConsumableEffectFragment.h"
#include "Itemization/Inventory/InventorySlotDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicPlayerController.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Components/SizeBox.h"
#include "CommonTextBlock.h"
#include "UObject/StrongObjectPtr.h"

struct FMythicGameplayWheelDirectionTestAccess {
    static UMythicGameplayWheel* Create() {
        const auto *Kit = UMythicUIKit::Get();
        if (!Kit || !Kit->GameplayWheelClass) return nullptr;
        auto *Wheel = NewObject<UMythicGameplayWheel>(GetTransientPackage(), Kit->GameplayWheelClass);
        if (!Wheel->Initialize() || !Wheel->BindChoices()) return nullptr;
        Wheel->Entries.SetNum(Wheel->Cells.Num() + 1);
        for (int32 Index=0;Index<Wheel->Entries.Num();++Index) {
            Wheel->Entries[Index].Name=FText::FromString(FString::Printf(TEXT("Healing %d"),Index));
            Wheel->Entries[Index].Description=FText::FromString(FString::Printf(TEXT("Description %d"),Index));
            Wheel->Entries[Index].Quantity=Index+1;
        }
        Wheel->bOpen=true;
        Wheel->RefreshPage();
        return Wheel;
    }
    static void VerifyBatches(UMythicGameplayWheel &Wheel, UMythicQuickUseComponent &Quick,
                              FAutomationTestBase &Test) {
        Wheel.QuickUse = &Quick;
        Wheel.Entries = Quick.GetEntries(true);
        Wheel.RefreshPage();
        Test.TestEqual(TEXT("Thirteen pages cover a hundred rolled batches"), Wheel.PageCount(), 13);
        for (int32 Index = 0; Index < Wheel.Entries.Num(); ++Index) {
            if (Index && Index % Wheel.Cells.Num() == 0) Wheel.ChangePage(1);
            Wheel.Step(1);
            Test.TestEqual(TEXT("A direction resolves to the right batch"), Wheel.ItemIndex(Wheel.Selected), Index);
            const auto &Entry = Wheel.Entries[Index];
            if (!Test.TestEqual(TEXT("Each draught retains its roll"), Entry.Key.Rolls.Num(), 1)) return;
            Test.TestTrue(TEXT("The preview names its real magnitude"), Wheel.PreviewEffect->GetText().ToString().Contains(
                FText::AsNumber(Entry.Key.Rolls[0].Magnitude).ToString()));
        }
        Wheel.SelectDirection(FVector2D(0., 1.), true);
        Test.TestEqual(TEXT("The first missing direction on the last page clears the item"), Wheel.Selected, INDEX_NONE);
        Test.TestFalse(TEXT("Empty directions promise no action"), Wheel.Offer->IsVisible());
        Wheel.CloseWithoutCommit();
    }

    static void VerifyPaging(UMythicGameplayWheel &Wheel, FAutomationTestBase &Test) {
        for (const bool bPad : {false, true}) {
            const auto Default = Wheel.PageKeys(bPad);
            Test.TestTrue(TEXT("Each device can turn the page"), Default.Previous.IsValid() && Default.Next.IsValid());
            Wheel.OpeningKey = Default.Next;
            const auto Alternate = Wheel.PageKeys(bPad);
            Test.TestFalse(TEXT("A held key has one job"), Wheel.HandlePageKey(Default.Next));
            Test.TestTrue(TEXT("Alternative keys use the same device"),
                Alternate.Next.IsGamepadKey() == bPad && Alternate.Previous.IsGamepadKey() == bPad);
            Test.TestTrue(TEXT("The advertised next key works"), Wheel.HandlePageKey(Alternate.Next));
            Test.TestEqual(TEXT("Forward"), Wheel.Page, 1);
            Test.TestTrue(TEXT("The advertised previous key works"), Wheel.HandlePageKey(Alternate.Previous));
            Test.TestEqual(TEXT("Back"), Wheel.Page, 0);
            Wheel.OpeningKey = {};
        }
    }

    static void VerifyRest(UMythicGameplayWheel &Wheel, FAutomationTestBase &Test) {
        Wheel.Entries.Reset();
        Wheel.FirstWakeHour = 17;
        Wheel.RefreshPage();
        Test.TestEqual(TEXT("No blank page before rest"), Wheel.HealingPages(), 0);
        Test.TestEqual(TEXT("Only three leaves of eight hours"), Wheel.PageCount(), 3);
        TSet<int32> Times;
        for (int32 Page = 0; Page < Wheel.PageCount(); ++Page) {
            Test.TestEqual(TEXT("A page never selects on arrival"), Wheel.Selected, INDEX_NONE);
            for (int32 Sector = 0; Sector < Wheel.Cells.Num(); ++Sector) {
                Wheel.HandlePageKey(EKeys::Right);
                const int32 Hour = Wheel.SleepHour(Wheel.Selected);
                Times.Add(Hour);
                Test.TestTrue(TEXT("The wake time matches its mark"), Wheel.Detail->GetText().EqualTo(Wheel.WakeTime(Hour)));
            }
            Wheel.HandlePageKey(EKeys::PageDown);
        }
        Test.TestEqual(TEXT("All hours available once, even across midnight"), Times.Num(), 24);
        Test.TestEqual(TEXT("Cycles back to evening"), Wheel.SleepHour(0), 17);
        Wheel.bGetUp = true;
        Wheel.RefreshPage();
        Test.TestEqual(TEXT("Getting up has no empty pages"), Wheel.PageCount(), 1);
        Test.TestTrue(TEXT("North wakes now"), Wheel.CanChoose(0));
        Test.TestFalse(TEXT("The next hour cannot wake by mistake"), Wheel.CanChoose(1));
    }

    static bool VerifySignals(UMythicGameplayWheel &Wheel, FAutomationTestBase &Test) {
        Wheel.Opener = EMythicControl::Ping;
        Wheel.Entries.Reset();
        Wheel.RefreshPage();
        Test.TestFalse(TEXT("No paging on a single page"), Wheel.PageRow->IsVisible());
        Wheel.HandlePageKey(EKeys::Right);
        Test.TestFalse(TEXT("Unclear aim cannot send"), Wheel.CanChoose(Wheel.Selected));
        Wheel.Aim = FVector::ZeroVector;
        Wheel.Highlight(INDEX_NONE);
        const auto *Kit = UMythicUIKit::Get();
        for (int32 Index = 0; Index < Wheel.Cells.Num(); ++Index) {
            Wheel.HandlePageKey(EKeys::Right);
            Test.TestEqual(TEXT("Arrows visit all eight marks clockwise"), Wheel.Selected, Index);
            Test.TestTrue(TEXT("Each signal is available"), Wheel.CanChoose(Index));
            const auto *Signal = Kit->Signals.Find(static_cast<EMythicPingIntent>(Index));
            Test.TestTrue(TEXT("Same name and painted mark as on arrival"),
                          Signal && Signal->Symbol.GetResourceObject() && Wheel.Detail->GetText().EqualTo(Signal->Command));
        }
        Wheel.HandlePageKey(EKeys::Right);
        Test.TestEqual(TEXT("Past the final mark returns north"), Wheel.Selected, 0);
        Wheel.SelectDirection(FVector2D::ZeroVector, false);
        Test.TestEqual(TEXT("Neutral cancels"), Wheel.Selected, INDEX_NONE);
        Wheel.CloseWithoutCommit();
        Test.TestFalse(TEXT("No aim survives a cancelled press"), Wheel.Aim.IsSet());
        return true;
    }

    static void VerifySteering(UMythicGameplayWheel &Wheel, FAutomationTestBase &Test) {
        const FVector2D East(1., 0.);
        Wheel.SelectDirection(East, true);
        Wheel.DeviceChanged(ECommonInputType::MouseAndKeyboard);
        Wheel.SelectDirection(FVector2D(0., 170.), false);
        Test.TestFalse(TEXT("A held axis cannot take steering back"), Wheel.WantsStick(East));
        Test.TestFalse(TEXT("Thumb returning toward rest"), Wheel.WantsStick(East * .56));
        Test.TestFalse(TEXT("Thumb centred"), Wheel.WantsStick(FVector2D::ZeroVector));
        Test.TestFalse(TEXT("Small drift"), Wheel.WantsStick(East * .05));
        Test.TestEqual(TEXT("Pointer still selects south"), Wheel.Selected, 4);
        Test.TestTrue(TEXT("Another push takes over"), Wheel.WantsStick(East));
        Wheel.DeviceChanged(ECommonInputType::Gamepad);
        Wheel.SelectDirection(East, true);
        Test.TestEqual(TEXT("New thumb movement selects east"), Wheel.Selected, 2);
    }

    static void Prime(UMythicGameplayWheel* Wheel,FVector2D Raw,FVector2D Filtered) {
        Wheel->Stick=Raw; Wheel->SelectDirection(Filtered,true);
    }
    static void Device(UMythicGameplayWheel* Wheel) { Wheel->DeviceChanged(ECommonInputType::MouseAndKeyboard); }
    static void Direction(UMythicGameplayWheel* Wheel,FVector2D Value) { Wheel->SelectDirection(Value,true); }
    static void Page(UMythicGameplayWheel* Wheel,int32 Delta) { Wheel->ChangePage(Delta); }
    static int32 Selection(const UMythicGameplayWheel* Wheel) { return Wheel->Selected; }
    static int32 CurrentPage(const UMythicGameplayWheel* Wheel) { return Wheel->Page; }
    static FVector2D Raw(const UMythicGameplayWheel* Wheel) { return Wheel->Stick; }
    static FVector2D Gate(const UMythicGameplayWheel* Wheel) { return Wheel->PageDirection; }
    static bool PreviewVisible(const UMythicGameplayWheel* Wheel) { return Wheel->ItemPreview->GetVisibility()!=ESlateVisibility::Collapsed; }
    static FString Description(const UMythicGameplayWheel* Wheel) { return Wheel->PreviewDescription->GetText().ToString(); }
    static void DepleteSelected(UMythicGameplayWheel* Wheel) { Wheel->Entries[Wheel->ItemIndex(Wheel->Selected)].Quantity=0; Wheel->Highlight(Wheel->Selected); }
    static void Pointer(UMythicGameplayWheel* Wheel,FVector2D Value) { Wheel->SelectDirection(Value,false); }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWheelBatches,
    "Mythic.Controls.WheelRolledDraughts",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicWheelBatches::RunTest(const FString &) {
    auto *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto *Owner = Game->GetWorld()->SpawnActor<AMythicPlayerController>();
    auto *Factory = Game->GetSubsystem<UMythicItemFactorySubsystem>();
    auto *Potion = LoadObject<UItemDefinition>(nullptr, TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/HealingPotion/HealingPotion.HealingPotion"));
    if (!TestTrue(TEXT("A real player, item factory and published recipe"), Owner && Factory && Potion)) return false;
    auto *Quick = Owner->FindComponentByClass<UMythicQuickUseComponent>();
    const auto Carried = Owner->GetInventoryView();
    if (!TestTrue(TEXT("The character owns a usable pack"), Quick && !Carried.IsEmpty() && Carried[0])) return false;
    auto *Pack = Carried[0];
    const int32 FirstSlot = Pack->GetNumSlots();
    const int32 Batches = 100;
    Pack->AddSlot(NewObject<UInventorySlotDefinition>(Pack), Batches);
    if (!TestEqual(TEXT("One carried slot per batch"), Pack->GetNumSlots(), FirstSlot + Batches)) return false;
    for (int32 Index = 0; Index < Batches; ++Index) {
        FMythicCreateItemRequest Request;
        Request.ItemDefinition = Potion;
        Request.Quantity = 1;
        Request.ItemLevel = 1;
        Request.OwningActor = Owner;
        const auto Created = Factory->CreateItemReady(Request);
        if (!TestTrue(TEXT("Draught created"), Created.IsSuccess())) return false;
        auto *Item = Created.Item.Get();
        auto *Effect = const_cast<UConsumableEffectFragment *>(Item->GetFragment<UConsumableEffectFragment>());
        if (!TestTrue(TEXT("Each mixture is cooked before the character receives it"),
            Effect && Effect->SetRolledMagnitude(GAS_SETBYCALLER_GENERIC, 100.f + Index)
            && Pack->SetItemInSlot(FirstSlot + Index, Item))) return false;
    }
    Quick->RefreshInventories();
    if (!TestEqual(TEXT("Different batches stay distinct"), Quick->GetEntries(true).Num(), Batches)) return false;
    using Access = FMythicGameplayWheelDirectionTestAccess;
    TStrongObjectPtr<UMythicGameplayWheel> Wheel(Access::Create());
    if (!TestNotNull(TEXT("Shipped wheel bound"), Wheel.Get())) return false;
    Access::VerifyBatches(*Wheel, *Quick, *this);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWheelRest,
    "Mythic.Controls.WheelRest",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicWheelRest::RunTest(const FString &) {
    using Access = FMythicGameplayWheelDirectionTestAccess;
    TStrongObjectPtr<UMythicGameplayWheel> Wheel(Access::Create());
    if (!TestNotNull(TEXT("The HUD's wheel has one choice per direction"), Wheel.Get())) return false;
    Access::VerifyPaging(*Wheel, *this);
    Access::VerifyRest(*Wheel, *this);
    for (int32 Quantity : {0, 9, 100, 999, 1000, 129999, 999999999, MAX_int32}) {
        const FString Label = UMythicQuickUseHudCell::StockLabel(Quantity).ToString();
        TestTrue(TEXT("Stock fits the mark without scaling the font"), !Label.IsEmpty() && Label.Len() <= 4);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWheelSignals,
    "Mythic.Controls.WheelSignals",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicWheelSignals::RunTest(const FString &) {
    using Access = FMythicGameplayWheelDirectionTestAccess;
    TStrongObjectPtr<UMythicGameplayWheel> Wheel(Access::Create());
    if (!TestNotNull(TEXT("The HUD's wheel has one choice per direction"), Wheel.Get())) return false;
    return Access::VerifySignals(*Wheel, *this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWheelPageKeysTest,
    "Mythic.Controls.WheelPageKeys",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicWheelPageKeysTest::RunTest(const FString&) {
    using Access=FMythicGameplayWheelDirectionTestAccess;
    TStrongObjectPtr<UMythicGameplayWheel> Wheel(Access::Create());
    if (!TestNotNull(TEXT("The HUD's wheel has one choice per direction"), Wheel.Get())) return false;
    TestTrue(TEXT("page down is a wheel key"),Wheel->HandlePageKey(EKeys::PageDown));
    TestEqual(TEXT("page down turns the page"),Access::CurrentPage(Wheel.Get()),1);
    TestTrue(TEXT("left shoulder is a wheel key"),Wheel->HandlePageKey(EKeys::Gamepad_LeftShoulder));
    TestEqual(TEXT("left shoulder turns back"),Access::CurrentPage(Wheel.Get()),0);
    TestFalse(TEXT("other keys reach the controls"),Wheel->HandlePageKey(EKeys::Tab));
    Wheel->CloseWithoutCommit();
    TestFalse(TEXT("a closed wheel pages nothing"),Wheel->HandlePageKey(EKeys::PageDown));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWheelDeviceDirection,
    "Mythic.Controls.WheelDeviceRequiresFreshDirection",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicWheelDeviceDirection::RunTest(const FString&) {
    using Access=FMythicGameplayWheelDirectionTestAccess;
    TStrongObjectPtr<UMythicGameplayWheel> Wheel(Access::Create());
    if (!TestNotNull(TEXT("The HUD's wheel has one choice per direction"), Wheel.Get())) return false;
    // A diagonal is intentional: dropping one axis would create a different valid sector.
    const FVector2D Raw(.65,-.65),Filtered(.5,-.5);
    Access::Prime(Wheel.Get(),Raw,Filtered);
    TestTrue(TEXT("initial deliberate stick selects a sector"),Access::Selection(Wheel.Get())!=INDEX_NONE);
    Access::Device(Wheel.Get());
    TestEqual(TEXT("device change clears current highlight"),Access::Selection(Wheel.Get()),INDEX_NONE);
    TestTrue(TEXT("modal-owned raw axes both survive device transition"),Access::Raw(Wheel.Get()).Equals(Raw));
    TestTrue(TEXT("fresh-input gate captures the filtered prior direction"),Access::Gate(Wheel.Get()).Equals(Filtered));
    Access::Direction(Wheel.Get(),Filtered);
    TestEqual(TEXT("unchanged held stick cannot select after device transition"),Access::Selection(Wheel.Get()),INDEX_NONE);
    Access::Direction(Wheel.Get(),Filtered+FVector2D(.03,0));
    TestEqual(TEXT("small analog noise cannot rearm selection"),Access::Selection(Wheel.Get()),INDEX_NONE);
    Access::Direction(Wheel.Get(),FVector2D(-.5,-.5));
    TestTrue(TEXT("deliberate changed direction rearms selection"),Access::Selection(Wheel.Get())!=INDEX_NONE);
    Access::Device(Wheel.Get());
    Access::Direction(Wheel.Get(),FVector2D::ZeroVector);
    TestEqual(TEXT("neutral never selects an item"),Access::Selection(Wheel.Get()),INDEX_NONE);
    Access::Direction(Wheel.Get(),FVector2D(-.5,-.5));
    TestTrue(TEXT("neutral then a fresh deflection may select the same sector"),Access::Selection(Wheel.Get())!=INDEX_NONE);
    const FVector2D PageHeld(-.5,-.5);
    Access::Page(Wheel.Get(),1);
    TestEqual(TEXT("new page clears previous highlight"),Access::Selection(Wheel.Get()),INDEX_NONE);
    Access::Direction(Wheel.Get(),PageHeld);
    TestEqual(TEXT("same held direction cannot select a new page occupant"),Access::Selection(Wheel.Get()),INDEX_NONE);
    Access::Device(Wheel.Get());
    Access::Direction(Wheel.Get(),PageHeld);
    TestEqual(TEXT("device transition cannot bypass existing page freshness"),Access::Selection(Wheel.Get()),INDEX_NONE);
    Access::Page(Wheel.Get(), -1);
    Access::VerifySteering(*Wheel, *this);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWheelItemPreview,
    "Mythic.Controls.HealingWheelItemPreview",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicWheelItemPreview::RunTest(const FString&) {
    using Access=FMythicGameplayWheelDirectionTestAccess;
    TStrongObjectPtr<UMythicGameplayWheel> Wheel(Access::Create());
    if (!TestNotNull(TEXT("The HUD's wheel has one choice per direction"), Wheel.Get())) return false;
    Access::Pointer(Wheel.Get(),{0,-120});
    TestTrue(TEXT("pointer sector shows selected item"),Access::PreviewVisible(Wheel.Get()));
    TestEqual(TEXT("preview uses authored entry description"),Access::Description(Wheel.Get()),FString(TEXT("Description 0")));
    Access::Direction(Wheel.Get(),{1,0});
    TestEqual(TEXT("controller sector updates same preview"),Access::Description(Wheel.Get()),FString(TEXT("Description 2")));
    Access::DepleteSelected(Wheel.Get());
    TestFalse(TEXT("depleted item cannot leave a stale preview"),Access::PreviewVisible(Wheel.Get()));
    Access::Pointer(Wheel.Get(),{0,-120});
    Access::Direction(Wheel.Get(),FVector2D::ZeroVector);
    TestFalse(TEXT("neutral clears item preview"),Access::PreviewVisible(Wheel.Get()));
    Access::Pointer(Wheel.Get(),{0,-120}); Access::Page(Wheel.Get(),1);
    TestFalse(TEXT("page change clears old occupant"),Access::PreviewVisible(Wheel.Get()));
    Access::Pointer(Wheel.Get(),{0,-120});
    TestEqual(TEXT("second page displays its own identity"),Access::Description(Wheel.Get()),FString(TEXT("Description 8")));
    Access::Device(Wheel.Get()); TestFalse(TEXT("device change clears old selection"),Access::PreviewVisible(Wheel.Get()));
    Access::Pointer(Wheel.Get(),{0,-120}); Wheel->CloseWithoutCommit();
    TestFalse(TEXT("closing releases the preview"),Access::PreviewVisible(Wheel.Get()));
    TestTrue(TEXT("closed description is cleared"),Access::Description(Wheel.Get()).IsEmpty());
    return true;
}
#endif
