#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Player/MythicPlayerState.h"
#include "Progression/Runes/MythicRuneComponent.h"
#include "Progression/Runes/MythicRuneDefinition.h"
#include "UI/Menu/MythicLoadoutPage.h"
#include "UI/Menu/MythicRunePickerCellWidget.h"
#include "UI/Menu/MythicRunePickerWidget.h"
#include "UI/Menu/MythicRuneSocketWidget.h"
#include "Components/TileView.h"

namespace {

const TCHAR *RunePickerBlueprintPath = TEXT("/Game/Mythic/UI/Menu/WBP_RunePicker.WBP_RunePicker_C");

// The picker draws replicated state, so the honest fixture is the owner that replicates it: a player state with
// its rune component and ability system, spawned into a standalone world. No player controller exists here, which
// is exactly the case a spectator or a late-joining client puts the widget in.
struct FMythicRunePickerFixture {
    ~FMythicRunePickerFixture() { DestroyOwnedAbilityTestWorld(GameInstance); }

    UGameInstance *GameInstance = nullptr;
    AMythicPlayerState *PlayerState = nullptr;
    UMythicRuneComponent *Runes = nullptr;
    UMythicCombatComponent *ASC = nullptr;
};

bool BuildPickerFixture(FAutomationTestBase &Test, FMythicRunePickerFixture &Out) {
    if (!Test.TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }
    Out.GameInstance = NewObject<UGameInstance>(GEngine);
    Out.GameInstance->InitializeStandalone();
    UWorld *World = Out.GameInstance->GetWorld();
    if (!Test.TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }
    Out.PlayerState = World->SpawnActor<AMythicPlayerState>();
    if (!Test.TestNotNull(TEXT("the player state spawned"), Out.PlayerState)) {
        return false;
    }
    Out.Runes = Out.PlayerState->GetRuneComponent();
    Out.ASC = Out.PlayerState->GetCombatComponent();
    if (!Test.TestNotNull(TEXT("the player state owns a rune component"), Out.Runes)
        || !Test.TestNotNull(TEXT("the player state owns an ability system"), Out.ASC)) {
        return false;
    }
    if (!Out.Runes->IsRegistered()) {
        Out.Runes->RegisterComponent();
    }
    if (!Out.ASC->IsRegistered()) {
        Out.ASC->RegisterComponent();
    }
    Out.ASC->SetAvatar(Out.PlayerState);
    return true;
}

UMythicRunePickerWidget *MakePicker(FAutomationTestBase &Test, UGameInstance *GameInstance, FString &OutClassName) {
    UClass *PickerClass = LoadClass<UMythicRunePickerWidget>(nullptr, RunePickerBlueprintPath);
    if (!Test.TestNotNull(TEXT("the authored picker loads"), PickerClass)) return nullptr;
    OutClassName = PickerClass->GetName();

    UMythicRunePickerWidget *Picker = NewObject<UMythicRunePickerWidget>(GameInstance, PickerClass);
    if (!Test.TestNotNull(TEXT("a picker can be constructed"), Picker)) {
        return nullptr;
    }

    Picker->Initialize();
    return Picker;
}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRunePickerFocusTest,
    "Mythic.UI.RunePicker.Focus",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRunePickerFocusTest::RunTest(const FString &Parameters) {
    FMythicRunePickerFixture Fixture;
    const bool bReady = BuildPickerFixture(*this, Fixture);
    if (!bReady) {
        return false;
    }

    FString PickerClassName;
    UMythicRunePickerWidget *Picker = MakePicker(*this, Fixture.GameInstance, PickerClassName);
    if (!Picker) {
        return false;
    }
    Picker->SetRuneSource(Fixture.Runes);

    const int32 CellCount = Picker->GetCellCount();
    AddInfo(FString::Printf(TEXT("picker: %s, cells: %d"), *PickerClassName, CellCount));
    auto *Grid = Cast<UTileView>(Picker->GetWidgetFromName(TEXT("RuneList")));
    if (!TestNotNull(TEXT("the picker uses a virtual tile grid"), Grid)
        || !TestTrue(TEXT("the library contains actual runes"), CellCount > 1)) return false;
    // TakeWidget supplies the list's selection model without a viewport or any generated entries.
    const auto List = Grid->TakeWidget();
    Picker->OpenForSlot(0, nullptr);
    TestFalse(TEXT("a picker without an owning controller cannot attach to a player layer"), Picker->IsOnLayer());
    TestFalse(TEXT("an unattached picker cannot capture menu input"), Picker->IsActivated());
    Picker->ActivateWidget();

    // One rune earned, the rest locked: the first-unlocked rule has exactly one right answer. It must also carry
    // an ability, so the equip below is refused only for a reason this test is about.
    const UMythicRuneDefinition *Earned = nullptr;
    for (int32 i = 0; i < CellCount && !Earned; ++i) {
        const UMythicRuneDefinition *Rune = Picker->GetCellRune(i);
        if (Rune && Rune->RequiredTag.IsValid() && Rune->HasPayload()) {
            UMythicTagComponent::Add(*Fixture.ASC, FGameplayTagContainer(Rune->RequiredTag));
            Earned = Rune;
        }
    }
    if (!TestNotNull(TEXT("a rune with a deed and an ability exists to earn"), Earned)) {
        return false;
    }
    // Re-targeting sorts; a change of state alone never moves a cell.
    Picker->SelectSocket(0);

    const int32 FirstRuneCell = 0;
    int32 LockedCells = 0;
    int32 UnlockedCells = 0;
    for (int32 i = 0; i < CellCount; ++i) {
        TestNull(TEXT("offscreen models do not create widgets"), Picker->GetCellWidget(i));
        TestNotNull(TEXT("every result represents a rune"), Picker->GetCellRune(i));
        const bool bUnlocked = Picker->IsCellUnlocked(i);
        (bUnlocked ? UnlockedCells : LockedCells)++;
        const auto *Model = Cast<UMythicRuneListItem>(Grid->GetItemAt(i));
        TestTrue(TEXT("both locked and earned runes can be inspected"), Model && Model->Rune == Picker->GetCellRune(i));
    }
    TestEqual(TEXT("exactly one rune reads as earned"), UnlockedCells, 1);
    TestEqual(TEXT("removal adds no artificial choices"), UnlockedCells + LockedCells, CellCount);
    TestTrue(TEXT("the earned rune sorts ahead of the locked ones"), Picker->GetCellRune(FirstRuneCell) == Earned);

    TestEqual(TEXT("no rune is lost to virtualization"), Grid->GetNumItems(), CellCount);
    TestEqual(TEXT("the picker opens at the earned rune"), Picker->OpeningCell(), FirstRuneCell);
    TestTrue(TEXT("the grid owns focus before its entries materialize"), Picker->GetDesiredFocusTarget() == Grid);
    const auto *Selected = Grid->GetSelectedItem<UMythicRuneListItem>();
    TestTrue(TEXT("selection carries a rune identity"), Selected && Selected->Rune == Earned);

    // Worn-here wins over first-earned, and the redraw that reports it must not move the cell under focus.
    Fixture.Runes->ServerEquipRune(0, const_cast<UMythicRuneDefinition *>(Earned));
    if (!TestTrue(TEXT("the earned rune is worn in socket one"), Fixture.Runes->GetRuneInSlot(0) == Earned)) {
        return false;
    }
    TestTrue(TEXT("the worn rune keeps its cell"), Picker->GetCellRune(FirstRuneCell) == Earned);

    const auto &Worn = Earned->Name;
    TestTrue(TEXT("no extra hint on the current power"), UMythicLoadoutPage::DescribePlacement(0, 0, Worn).IsEmpty());
    TestTrue(TEXT("an exchange names the displaced power"),
        UMythicLoadoutPage::DescribePlacement(1, 0, Worn).ToString().Contains(Worn.ToString()));
    TestFalse(TEXT("moving from a filled position signals the change"),
        UMythicLoadoutPage::DescribePlacement(1, 0, FText()).IsEmpty());
    TestTrue(TEXT("fitting a new power into a free position needs no hint"),
        UMythicLoadoutPage::DescribePlacement(INDEX_NONE, 0, FText()).IsEmpty());
    TestTrue(TEXT("a replacement identifies the worn rune"),
        UMythicLoadoutPage::DescribePlacement(INDEX_NONE, 0, Worn).ToString().Contains(Worn.ToString()));
    TestTrue(TEXT("the worn cell reads as worn here"), Picker->GetCellWorn(FirstRuneCell) == EMythicRuneWorn::Here);
    TestEqual(TEXT("focus starts at the worn rune"), Picker->OpeningCell(), FirstRuneCell);
    TestTrue(TEXT("selection survives the replicated change"), Grid->GetSelectedItem() == Selected);

    Picker->ActivateCell(FirstRuneCell);
    TestNull(TEXT("activating the worn rune removes it"), Fixture.Runes->GetRuneInSlot(0));
    Picker->Close();
    TestFalse(TEXT("closing takes the picker off its layer"), Picker->IsOnLayer());
    TestFalse(TEXT("closing deactivates the picker"), Picker->IsActivated());

    // A second close must be a no-op, never a second removal.
    Picker->Close();
    TestFalse(TEXT("a repeated close stays off the layer"), Picker->IsOnLayer());
    return true;
}

#endif
