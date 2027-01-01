// Copyright Stellar Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "CommonInputBaseTypes.h"
#include "CommonInputSettings.h"
#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Components/SizeBox.h"
#include "Materials/MaterialInterface.h"
#include "Engine/Texture2D.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UI/HUD/MythicSaveMark.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicConfirmPromptWidget.h"
#include "UI/Widgets/MythicPlayerStatusWidget.h"
#include "UI/Widgets/MythicRuneHudCellWidget.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWardMarkTest, "Mythic.Arch.UI.WardBreak",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWardMarkTest::RunTest(const FString &) {
    FMythicWardBreak Mark;
    Mark.Observe(0.f);
    TestFalse(TEXT("No hit on possession or removing gear"), Mark.IsBroken());
    Mark.Announce();
    Mark.Observe(0.f);
    TestTrue(TEXT("Amount arrived first"), Mark.IsBroken());
    Mark.Observe(0.f);
    TestTrue(TEXT("Another reading keeps the fracture"), Mark.IsBroken());
    Mark.Observe(.1f);
    TestFalse(TEXT("A refill repairs the mark"), Mark.IsBroken());
    Mark.Observe(0.f);
    TestFalse(TEXT("A spent event cannot fire again"), Mark.IsBroken());
    Mark.Announce();
    Mark.Observe(.4f);
    TestFalse(TEXT("No early empty reading when the RPC wins the race"), Mark.IsBroken());
    Mark.Observe(0.f);
    TestTrue(TEXT("Delayed resource sample catches up"), Mark.IsBroken());
    Mark = {};
    Mark.Observe(0.f);
    TestFalse(TEXT("No break after the hold ends"), Mark.IsBroken());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicVitalMotionTest, "Mythic.Arch.UI.VitalMotion",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicVitalMotionTest::RunTest(const FString &) {
    FMythicVitalBar Bar;
    Bar.Target = .26f;
    constexpr float Frame = 1.f / 30.f;
    TestTrue(TEXT("Mark is in flight"), Bar.StepStrain(true, Frame, false));
    const float First = Bar.Strain;
    TestTrue(TEXT("No jump to exhausted"), First > 0.f && First < 1.f);
    TestTrue(TEXT("Recovery can interrupt"), Bar.StepStrain(false, Frame, false));
    TestTrue(TEXT("Reversal starts from the current pose"), Bar.Strain > 0.f && Bar.Strain < First);
    TestFalse(TEXT("Reduced motion settles now"), Bar.StepStrain(true, 0.f, true));
    TestEqual(TEXT("The full warning shape remains visible"), Bar.Strain, 1.f);
    for (int32 I = 0; I < 30; ++I) {
        if (!Bar.StepStrain(false, Frame, false)) break;
    }
    TestEqual(TEXT("No residual bend after recovery"), Bar.Strain, 0.f);
    TestFalse(TEXT("No idle work"), Bar.StepStrain(false, Frame, false));
    TestEqual(TEXT("The mark never changes resource level"), Bar.Target, .26f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicVitalReadingTest, "Mythic.Arch.UI.VitalReading",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicVitalReadingTest::RunTest(const FString &) {
    FMythicVitalBar Bar;
    TestTrue(TEXT("First sample"), Bar.UpdateReading(100.f, 100.f));
    TestTrue(TEXT("Still full with new gear"), Bar.UpdateReading(120.f, 120.f));
    TestEqual(TEXT("Current"), Bar.PresentedValue, 120);
    TestEqual(TEXT("Maximum"), Bar.PresentedMaximum, 120);
    TestTrue(TEXT("At critical life"), Bar.UpdateReading(.1f, 120.f));
    TestEqual(TEXT("A survivor never reads zero"), Bar.PresentedValue, 1);
    TestFalse(TEXT("No repeated formatting"), Bar.UpdateReading(.25f, 120.f));
    TestTrue(TEXT("A real zero"), Bar.UpdateReading(0.f, 120.f));
    TestEqual(TEXT("Empty"), Bar.PresentedValue, 0);
    TestTrue(TEXT("Change the spoken warning at the same value"), Bar.UpdateReading(0.f, 120.f, true));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRuneWindowTest, "Mythic.Arch.UI.RuneClock",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneWindowTest::RunTest(const FString &) {
    FMythicRuneBadgeEntry Badge;
    Badge.State = EMythicRuneHudState::Active;
    Badge.SetWindow(50., 54., -54.);
    TestTrue(TEXT("A window ending at local zero is timed"), Badge.bTimed);
    TestEqual(TEXT("Timed effect drained before join"), Badge.ProgressAt(.5), 0.f);
    Badge.State = EMythicRuneHudState::Cooldown;
    TestEqual(TEXT("The same cooldown is full"), Badge.ProgressAt(.5), 1.f);
    Badge.SetWindow(50., 54., -56.);
    TestEqual(TEXT("Past local end"), Badge.ProgressAt(0.), 1.f);
    Badge.SetWindow(50., 54., -49.);
    TestEqual(TEXT("Cooldown filling"), Badge.ProgressAt(2.), .25f);
    Badge.State = EMythicRuneHudState::Active;
    TestEqual(TEXT("Effect draining"), Badge.ProgressAt(2.), .75f);
    Badge.SetWindow(50., 0., -49.);
    TestFalse(TEXT("Untimed effect can rest"), Badge.bTimed);
    TestEqual(TEXT("Untimed effect stays full"), Badge.ProgressAt(200.), 1.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRescuePaintTest, "Mythic.Arch.UI.RescueMark",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicRescuePaintTest::RunTest(const FString &) {
    const auto *Type = Cast<UWidgetBlueprintGeneratedClass>(LoadClass<UMythicPlayerStatusWidget>(nullptr,
        TEXT("/Game/Mythic/UI/HUD/WBP_PlayerStatus.WBP_PlayerStatus_C")));
    const auto *Tree = Type ? Type->GetWidgetTreeArchetype() : nullptr;
    const auto *Mark = Tree ? Cast<UImage>(Tree->FindWidget(TEXT("DownMark"))) : nullptr;
    if (!TestNotNull(TEXT("The downed player has a life mark"), Mark)) return false;
    const auto Size = Mark->GetBrush().GetImageSize();
    TestTrue(TEXT("A round drop lives beside both rows"), Size.X == Size.Y && Size.X > 0.f
        && Mark->GetParent() == Tree->FindWidget(TEXT("RescueRow")));
    auto *Ink = Cast<UMaterialInterface>(Mark->GetBrush().GetResourceObject());
    if (!TestNotNull(TEXT("Life uses a material"), Ink)) return false;
    const auto &Style = FMythicUIStyle::Get();
    float Value = 0.f;
    for (FName Name : {FName(TEXT("Percent")), FName(TEXT("HitFlash")), FName(TEXT("QuietFlashes")),
            Style.HoldProgressParameter, Style.ClothMotionParameter}) {
        TestTrue(Name.ToString(), Ink->GetScalarParameterValue(FMaterialParameterInfo(Name), Value));
    }
    TestTrue(TEXT("A call, help and seconds have separate readings"),
        Tree->FindWidget(TEXT("HelpButton")) && Tree->FindWidget(TEXT("HelpWord"))
        && Tree->FindWidget(TEXT("RescueTime")) && !Tree->FindWidget(TEXT("HelpProgress")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFieldIndicatorsTest, "Mythic.Arch.UI.FieldIndicators",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicFieldIndicatorsTest::RunTest(const FString &) {
    FMythicAbilityTestWorld Fixture;
    if (!Fixture.Start(*this)) return false;
    auto *Manager = Fixture.GameInstance->GetSubsystem<UMythicUIManagerSubsystem>();
    auto *Saves = Fixture.GameInstance->GetSubsystem<UMythicSaveGameSubsystem>();
    if (!TestNotNull(TEXT("Private interface"), Manager) || !TestNotNull(TEXT("Private save events"), Saves)) return false;

    // A real save can finish between ticks, so the test controls both notifications.
    const auto& Style = FMythicUIStyle::Get();
    const float Step = FMath::Min(Style.RevealSeconds, Style.RetireSeconds) / FMath::Max(1, Style.MinimumFadeSteps);
    if (!TestTrue(TEXT("The authored fades have a visible duration"), Step > 0.f)) return false;
    uint64 Frame = GFrameCounter;
    const auto Advance = [Manager, Step, &Frame](float Delta) {
        FTSTicker::RemoveTicker(Manager->TransitionTick);
        Manager->TransitionTick.Reset();
        const int32 Frames = FMath::Max(1, FMath::CeilToInt(Delta / Step));
        for (int32 Index = 0; Index < Frames; ++Index) {
            if (!Manager->StepTransitions(Delta / Frames, ++Frame)) break;
        }
    };
    UClass *SaveType = LoadClass<UMythicSaveMark>(nullptr,
        TEXT("/Game/Mythic/UI/Widgets/LoadingIndicator/WBP_MythicIndicator.WBP_MythicIndicator_C"));
    if (!TestNotNull(TEXT("The quill owns its events"), SaveType)) return false;
    auto *Mark = CreateWidget<UMythicSaveMark>(Fixture.GameInstance, SaveType);
    if (!TestNotNull(TEXT("A game can construct the indicator"), Mark)) return false;
    [[maybe_unused]] const auto DrawMark = Mark->TakeWidget();
    if (!TestNotNull(TEXT("The nib belongs to the Widget Blueprint"), Cast<UImage>(Mark->GetWidgetFromName(TEXT("Nib"))))) return false;
    Advance(1.f);
    const float Delay = FMythicUIStyle::Get().RevealSeconds;
    const FString Slot(TEXT("Transient"));
    Saves->OnSaveGameActionStarted.Broadcast(Slot);
    Manager->AdvanceTransitions(Delay * 2.f);
    TestEqual(TEXT("A long frame before the save began cannot reveal the mark"), Mark->GetRenderOpacity(), 0.f);
    Advance(Delay * .5f);
    TestEqual(TEXT("No flash on a short save"), Mark->GetRenderOpacity(), 0.f);
    Saves->OnSaveGameActionFinished.Broadcast(Slot, true);
    Advance(1.f);
    TestFalse(TEXT("No late reveal"), Mark->IsVisible());
    Saves->OnSaveGameActionStarted.Broadcast(Slot);
    Advance(1.f + Delay);
    TestTrue(TEXT("A longer operation can be seen"), Mark->IsVisible() && Mark->GetRenderOpacity() > 0.f);
    const FString Other(TEXT("SecondCharacter"));
    const FString Silent(TEXT("SilentCharacter"));
    Saves->InFlightCharacterSaves.Add(Other).bBroadcastPresentationEvents = true;
    Saves->InFlightCharacterSaves.Add(Silent);
    Saves->InFlightSaveSlots.Add(Other);
    Saves->InFlightSaveSlots.Add(Silent);
    Saves->OnSaveGameActionStarted.Broadcast(Other);
    Saves->OnSaveGameActionFinished.Broadcast(Slot, false);
    Advance(1.f);
    TestTrue(TEXT("A failed slot cannot hide an active one"), Mark->IsVisible() && Mark->GetRenderOpacity() > 0.f);
    Saves->InFlightCharacterSaves.Remove(Other);
    Saves->InFlightSaveSlots.Remove(Other);
    Saves->OnSaveGameActionFinished.Broadcast(Other, true);
    Advance(1.f);
    TestFalse(TEXT("A private write cannot hold the mark open"), Mark->IsVisible());
    Saves->InFlightCharacterSaves.Remove(Silent);
    Saves->InFlightSaveSlots.Remove(Silent);

    Saves->OnSaveGameActionStarted.Broadcast(Slot);
    Advance(1.f + Delay);
    Saves->OnSaveGameActionFinished.Broadcast(Slot, true);
    Advance(FMythicUIStyle::Get().RetireSeconds * .25f);
    const float MidStroke = Mark->GetRenderOpacity();
    TestTrue(TEXT("A second save arrives during the fade"), MidStroke > 0.f && MidStroke < 1.f);
    Saves->OnSaveGameActionStarted.Broadcast(Slot);
    TestEqual(TEXT("A second write picks up the current stroke"), Mark->GetRenderOpacity(), MidStroke);
    Advance(1.f + Delay);
    Saves->OnSaveGameActionFinished.Broadcast(Slot, false);
    Advance(1.f);
    TestFalse(TEXT("No lingering write after failure"), Mark->IsVisible());

    // A test world has no local input subsystem to load the platform keys.
    FCommonInputBase::GetInputSettings()->LoadData();
    auto *Prompt = CreateWidget<UMythicConfirmPromptWidget>(Fixture.GameInstance,
        GetDefault<UMythicUIStyleSettings>()->ConfirmPromptClass.LoadSynchronous());
    if (!TestNotNull(TEXT("The leave dialog resolves"), Prompt)) return false;
    [[maybe_unused]] const auto Dialog = Prompt->TakeWidget();
    auto *Panel = Cast<USizeBox>(Prompt->GetWidgetFromName(TEXT("PromptWidth")));
    auto *Wash = Cast<USizeBox>(Prompt->GetWidgetFromName(TEXT("MenuWash")));
    if (!TestNotNull(TEXT("Commands have their own transition layer"), Panel)
        || !TestNotNull(TEXT("The shade has its own width"), Wash)) return false;
    const FText Stay = FText::FromString(TEXT("Stay"));
    const FText Saving = FText::FromString(TEXT("Saving"));
    Prompt->ActivateWidget();
    Prompt->AwaitSave(Saving, {}, Stay, {});
    Advance(Delay * .5f);
    TestEqual(TEXT("No visible decision on a fast write"), Panel->GetRenderOpacity(), 0.f);
    Prompt->CommitDeparture();
    Advance(1.f);
    Prompt->ForceLayoutPrepass();
    TestTrue(TEXT("The wash keeps its width when the decision retires"),
        Panel->GetVisibility() == ESlateVisibility::Collapsed && Wash->GetDesiredSize().X >= Panel->GetWidthOverride());
    const auto *Backdrop = Prompt->GetWidgetFromName(TEXT("PlayerBackdrop"));
    TestTrue(TEXT("The world stays covered until travel"), Backdrop && Backdrop->IsVisible()
        && Prompt->GetRootWidget()->IsVisible() && Prompt->GetRootWidget()->GetRenderOpacity() == 1.f);
    Prompt->DeactivateWidget();
    Prompt->ActivateWidget();
    Prompt->AwaitSave(Saving, {}, Stay, {});
    Advance(Delay * .5f);
    TestTrue(TEXT("An invisible choice cannot take a click"),
        Panel->GetVisibility() == ESlateVisibility::HitTestInvisible);
    Advance(1.f);
    TestTrue(TEXT("A slow write offers Stay"), Panel->IsVisible() && Panel->GetRenderOpacity() == 1.f
        && Panel->GetVisibility() == ESlateVisibility::SelfHitTestInvisible && Prompt->GetDeclineText().EqualTo(Stay));
    Prompt->RequestBack();
    TestFalse(TEXT("Stay dismisses a pending departure"), Prompt->IsActivated() || Prompt->IsAsking());
    Prompt->ActivateWidget();
    Prompt->Ask(Stay, {}, Saving, Stay);
    Advance(1.f);
    TestTrue(TEXT("A new question is visible"), Panel->IsVisible() && Panel->GetRenderOpacity() == 1.f);
    Prompt->Ask(Stay, {}, Saving, Stay, FMythicPromptAnswered::CreateLambda([Prompt](EMythicPromptAnswer Answer) {
        if (Answer == EMythicPromptAnswer::Confirmed) Prompt->CommitDeparture();
    }));
    Prompt->Answer(EMythicPromptAnswer::Confirmed);
    Prompt->RequestBack();
    Advance(1.f);
    TestTrue(TEXT("Leaving as a guest never reveals the pause menu"), Prompt->IsActivated() && !Prompt->IsAsking()
        && !Panel->IsVisible() && Prompt->GetRootWidget()->IsVisible()
        && Wash->GetMinDesiredWidth() >= Panel->GetWidthOverride());
    Prompt->DeactivateWidget();
    Prompt->ActivateWidget();
    Prompt->Ask(Stay, {}, Saving, Stay);
    Advance(1.f);
    TestTrue(TEXT("Reusing the prompt restores both choices"), Panel->IsVisible() && Prompt->IsAsking());
    Prompt->RequestBack();
    TestFalse(TEXT("The next prompt can be dismissed"), Prompt->IsActivated());

    UClass *CellType = LoadClass<UMythicRuneHudCellWidget>(nullptr,
        TEXT("/Game/Mythic/UI/HUD/WBP_RuneHudCell.WBP_RuneHudCell_C"));
    if (!TestNotNull(TEXT("A cell for each condition"), CellType)) return false;
    auto *Cell = CreateWidget<UMythicRuneHudCellWidget>(Fixture.GameInstance, CellType);
    if (!TestNotNull(TEXT("A game can construct a cell"), Cell)) return false;
    [[maybe_unused]] const auto DrawCell = Cell->TakeWidget();
    auto *Icon = Cast<UImage>(Cell->GetWidgetFromName(TEXT("Icon")));
    auto *Stone = LoadObject<UTexture2D>(nullptr,
        TEXT("/Game/Mythic/UI/Icons/Stones/T_Stone_MonkeysPaw.T_Stone_MonkeysPaw"));
    if (!TestNotNull(TEXT("A cell owns its icon"), Icon) || !TestNotNull(TEXT("Shipped stone mark"), Stone)) return false;
    FMythicStatusBadgeEntry Status;
    Status.Icon = Stone;
    Cell->SetStatus(Status);
    TestEqual(TEXT("The cell uses the given mark"), Icon->GetBrush().GetResourceObject(), static_cast<UObject *>(Stone));
    Status.Icon.Reset();
    Status.BuildupFraction = .35f;
    Cell->SetStatus(Status);
    Advance(1.f);
    auto *Meter = Cast<UImage>(Cell->GetWidgetFromName(TEXT("Radial")));
    if (!TestNotNull(TEXT("Time and buildup share a meter"), Meter)) return false;
    TestTrue(TEXT("An incomplete buildup can be seen"), Cell->IsVisible() && Meter->IsVisible());
    TestFalse(TEXT("A cancelled reveal cannot restore the previous icon"), Icon->IsVisible());
    TestNull(TEXT("Empty marks release their brushes"), Icon->GetBrush().GetResourceObject());
    Cell->Retire();
    Advance(.01f);
    const float Last = Cell->GetRenderOpacity();
    TestTrue(TEXT("The condition returns on a partial stroke"), Last > 0.f && Last < 1.f);
    Status.bActive = true;
    Cell->SetStatus(Status);
    TestEqual(TEXT("A returning badge continues at the last opacity"), Cell->GetRenderOpacity(), Last);
    Advance(1.f);
    TestTrue(TEXT("The cancelled fade cannot clear the new mark"), Cell->IsVisible() && Cell->GetRenderOpacity() == 1.f);
    TestFalse(TEXT("The active condition no longer shows buildup"), Meter->IsVisible());
    FMythicRuneBadgeEntry Rune;
    Rune.Icon = Stone;
    Rune.State = EMythicRuneHudState::Active;
    Cell->SetEntry(Rune, 1.);
    Advance(1.f);
    TestFalse(TEXT("An indefinite rune has no timer"), Meter->IsVisible());
    Rune.SetWindow(1., 3., 0.);
    Cell->SetEntry(Rune, 2.);
    Advance(1.f);
    TestTrue(TEXT("A live duration draws the sweep"), Meter->IsVisible());
    Cell->UpdateWindow(Rune, 3.);
    Advance(1.f);
    TestFalse(TEXT("The end of the window retires the sweep"), Meter->IsVisible());
    Cell->Retire();
    Advance(1.f);
    TestFalse(TEXT("No empty cell in the layout"), Cell->IsVisible());
    TestTrue(TEXT("No idle transitions"), Manager->Transitions.IsEmpty());
    return true;
}

#endif
