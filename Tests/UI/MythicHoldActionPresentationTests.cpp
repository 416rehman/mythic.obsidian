#include "Misc/AutomationTest.h"

#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "CommonActionWidget.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/OverlaySlot.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIKit.h"
#include "UI/Widgets/MythicCombatUtilityOverlay.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundAttenuation.h"
#include "Components/TextBlock.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "UI/Nameplate/MythicNameplateRules.h"

namespace {
const TCHAR *GenericActionButtonClassPath =
    TEXT("/Game/Mythic/UI/Globals/styles/Buttons/WBPMythic_GenericActionButton.WBPMythic_GenericActionButton_C");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPromptPlacement, "Mythic.Arch.UI.Interactions.Placement",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPromptPlacement::RunTest(const FString &) {
    FMythicNameplateActionRailProjection Rail;
    TestEqual(TEXT("No prompt leaves no gap"), Rail.PromptRows(), 0);
    Rail.bInspectAvailable = true;
    TestEqual(TEXT("Inspect alone fits one line"), Rail.PromptRows(), 1);
    Rail.Actions.AddDefaulted();
    TestEqual(TEXT("Inspect and an action have separate lines"), Rail.PromptRows(), 2);
    Rail.Actions.AddDefaulted();
    TestTrue(TEXT("Two gestures on the same binding stay together"), Rail.ShowsSecondVerb());
    TestEqual(TEXT("Two actions leave Inspect to its shortcut"), Rail.PromptRows(), 2);

    for (const float Scale : {0.75f, 1.0f, 1.5f}) {
        const FBox2D View(FVector2D(24, 24), FVector2D(1285, 838));
        const FVector2D Size = FVector2D(300, 156) * Scale;
        const FVector2D Stall(650, 437);
        const FVector2D Site = FMythicNameplateRules::PromptCenter(Stall, Size, View, 12 * Scale, true);
        TestEqual(TEXT("A counter owns its action"), Site.X, Stall.X);
        TestEqual(TEXT("The action begins below the awning"), Site.Y - Size.Y * .5, Stall.Y);
        const FBox2D Body(FVector2D(622, 405), FVector2D(791, 799));
        const FVector2D Clear = FMythicNameplateRules::PromptCenter(Stall, Size, View, 12 * Scale, true, Body);
        TestTrue(TEXT("Both verbs clear the player's head"), Clear.Y + Size.Y * .5 <= Body.Min.Y);
        TestTrue(TEXT("The lifted prompt remains on screen"), View.IsInsideOrOn(Clear - Size * .5));
        const FBox2D Standing(FVector2D(614, 225), FVector2D(754, 632));
        const FVector2D Small = FVector2D(146, 38) * Scale;
        const FVector2D AtFeet(685, 577);
        const auto Chest = FMythicNameplateRules::PromptCenter(AtFeet, Small, View, 12 * Scale, true, Standing);
        TestTrue(TEXT("A low chest stays near the feet even with a stall behind the player"),
            Chest.X == AtFeet.X && Chest.Y - Small.Y * .5 >= Standing.Max.Y);
        for (const double X : {Standing.Min.X, Standing.Max.X}) {
            const auto Edge = FMythicNameplateRules::PromptCenter({X, 433}, Small, View, 12 * Scale, true, Standing);
            TestTrue(TEXT("Whichever shoulder covers a site, use the closer side"),
                X == Standing.Min.X ? Edge.X + Small.X * .5 <= X : Edge.X - Small.X * .5 >= X);
        }
        const FBox2D Close(FVector2D(622, 90), Body.Max);
        const FVector2D Side = FMythicNameplateRules::PromptCenter(Stall, Size, View, 12 * Scale, true, Close);
        TestTrue(TEXT("Use the open side if there is no headroom"), Side.X + Size.X * .5 <= Close.Min.X);
        const FBox2D Away(FVector2D(990, 186), FVector2D(1200, 765));
        TestEqual(TEXT("The stall owns its prompt again outside the silhouette"),
            FMythicNameplateRules::PromptCenter(Stall, Size, View, 12 * Scale, true, Away), Site);
        for (const FVector2D Anchor : {FVector2D(650, 437), FVector2D(1203, 34), FVector2D(62, 821)}) {
            const auto Center = FMythicNameplateRules::PromptCenter(Anchor, Size, View, 72 * Scale);
            const FBox2D Prompt(Center - Size * 0.5, Center + Size * 0.5);
            TestTrue(TEXT("Both lines stay inside the view"), View.IsInsideOrOn(Prompt.Min) && View.IsInsideOrOn(Prompt.Max));
            TestFalse(TEXT("The subject stays visible"), Prompt.IsInside(Anchor));
            if (Anchor.Y >= View.Min.Y + Size.Y) {
                TestTrue(TEXT("A person owns the name above their head"),
                    Prompt.Min.X <= Anchor.X && Prompt.Max.X >= Anchor.X && Prompt.Max.Y == Anchor.Y);
            } else {
                TestTrue(TEXT("A high subject near the right edge uses the open side"), Prompt.Max.X < Anchor.X);
            }
        }
    }
    const FBox2D Narrow(FVector2D::ZeroVector, FVector2D(400, 720));
    const FVector2D Above = FMythicNameplateRules::PromptCenter(FVector2D(200, 400), FVector2D(300, 150), Narrow, 72);
    TestTrue(TEXT("A narrow view stacks the prompt above the anchor"), Above.Y + 75 <= 400 && Above.X == 200);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSharedHoldActionPresentationTest,
    "Mythic.UI.CommonUI.HoldActionPresentation",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicSharedHoldActionPresentationTest::RunTest(
    const FString & /*Parameters*/) {
    UClass *ButtonClass = LoadClass<UObject>(nullptr,
                                             GenericActionButtonClassPath);
    if (!TestNotNull(TEXT("the shared CommonUI action button loads"),
                     ButtonClass)) {
        return false;
    }
    TestTrue(TEXT("the shared action button uses Mythic's hold-capable native contract"),
             ButtonClass->IsChildOf(UMythicBoundActionButton::StaticClass()));

    const UMythicBoundActionButton *ButtonDefaults =
        ButtonClass->GetDefaultObject<UMythicBoundActionButton>();
    if (TestNotNull(TEXT("the shared action button has defaults"),
                    ButtonDefaults)) {
        TestTrue(TEXT("represented hold mappings drive pointer and Blueprint hold state"),
                 ButtonDefaults->IsRepresentedHoldLinked());
    }

    const UWidgetBlueprintGeneratedClass *WidgetClass = Cast<UWidgetBlueprintGeneratedClass>(ButtonClass);
    const UWidgetTree *WidgetTree = WidgetClass ? WidgetClass->GetWidgetTreeArchetype() : nullptr;
    const UCommonActionWidget *Glyph =
        WidgetTree ? Cast<UCommonActionWidget>(WidgetTree->FindWidget(TEXT("Glyph"))) : nullptr;
    TestNotNull(TEXT("the shared action button uses the stock CommonUI glyph"), Glyph);

    UWidgetTree *Tree = NewObject<UWidgetTree>();
    UHorizontalBox *Row = Tree->ConstructWidget<UHorizontalBox>();
    Tree->RootWidget = Row;
    UCommonActionWidget *InputGlyph = Tree->ConstructWidget<UCommonActionWidget>(
        UCommonActionWidget::StaticClass(), TEXT("TestGlyph"));
    UTextBlock *Label = Tree->ConstructWidget<UTextBlock>();
    Row->AddChild(InputGlyph);
    Row->AddChild(Label);
    FMythicHoldIndicator Indicator;
    Indicator.Attach(*Tree, *InputGlyph, *Label, true);
    const auto &Style = FMythicUIStyle::Get();
    auto *Rim = Cast<UMaterialInstanceDynamic>(InputGlyph->ProgressMaterialBrush.GetResourceObject());
    if (!TestNotNull(TEXT("CommonUI carries the kit material behind the binding"), Rim)) return false;
    TestTrue(TEXT("tap and hold draw the same material in the persistent icon rim"),
        InputGlyph->IconRimBrush.GetResourceObject() == Rim &&
        InputGlyph->IconRimBrush.DrawAs == ESlateBrushDrawType::Image &&
        InputGlyph->ProgressMaterialBrush.DrawAs == ESlateBrushDrawType::NoDrawType);
    const auto Progress = [&] { return Rim->K2_GetScalarParameterValue(Style.HoldProgressParameter); };
    const auto Track = [&] { return Rim->K2_GetScalarParameterValue(Style.HoldTrackParameter); };

    TestNull(TEXT("no text caption beside the verb"), Tree->FindWidget(TEXT("TestGlyphHoldCaption")));
    TestNull(TEXT("no bar across the text"), Tree->FindWidget(TEXT("TestGlyphHoldProgress")));
    UTextBlock *Reason = Cast<UTextBlock>(Tree->FindWidget(TEXT("TestGlyphFailureReason")));
    if (!TestNotNull(TEXT("failure reason"), Reason)) return false;

    const UHorizontalBoxSlot *GlyphSlot = Cast<UHorizontalBoxSlot>(InputGlyph->Slot);
    const UHorizontalBoxSlot *LabelSlot = Cast<UHorizontalBoxSlot>(Label->Slot);
    const UOverlaySlot *PromptSlot = Cast<UOverlaySlot>(Row->Slot);
    if (!TestNotNull(TEXT("the glyph has a horizontal box slot"), GlyphSlot)
        || !TestNotNull(TEXT("the verb has a horizontal box slot"), LabelSlot)
        || !TestNotNull(TEXT("the prompt content has an overlay slot"), PromptSlot)) {
        return false;
    }
    TestEqual(TEXT("glyph is vertically centered"), GlyphSlot->GetVerticalAlignment(), VAlign_Center);
    TestEqual(TEXT("verb shares the glyph alignment"), LabelSlot->GetVerticalAlignment(), GlyphSlot->GetVerticalAlignment());
    TestTrue(TEXT("glyph and verb have room between them"), GlyphSlot->GetPadding().Right > 0.0f);
    TestTrue(TEXT("prompt content stays inset from its backing"),
             PromptSlot->GetPadding().Left > 0.0f && PromptSlot->GetPadding().Top > 0.0f);
    TestEqual(TEXT("tap has only the inner rim"), Track(), 0.f);
    Indicator.SetProgress(0.5f);
    TestEqual(TEXT("tap never fills the outer track"), Progress(), 0.f);
    Indicator.SetRequiresHold(true);
    TestEqual(TEXT("the second rim appears before contact"), Track(), 1.f);
    Indicator.SetProgress(0.5f);
    TestEqual(TEXT("the arc follows actual progress"), Progress(), 0.5f);
    Indicator.SetRequiresHold(true);
    TestEqual(TEXT("refresh preserves the gesture"), Progress(), 0.5f);
    Indicator.SetVisible(false);
    TestEqual(TEXT("loss of target cancels the arc"), Progress(), 0.f);
    Indicator.SetVisible(true);
    Indicator.SetProgress(1.f);
    TestEqual(TEXT("completed ring closes"), Progress(), 1.f);
    Indicator.SetRequiresHold(false);
    TestEqual(TEXT("recycled tap loses the outer track"), Track(), 0.f);
    TestEqual(TEXT("no carried progress"), Progress(), 0.f);

    Indicator.SetFailureText(FText::FromString(TEXT("Inventory is full")));
    Indicator.SetFailurePresentation(1.0f, 0.0f, 1.0f);
    TestEqual(TEXT("a refusal replaces its row"), Row->GetRenderOpacity(), 0.f);
    TestEqual(TEXT("rejection shows the reason"), Reason->GetVisibility(), ESlateVisibility::HitTestInvisible);
    TestEqual(TEXT("the prompt presents the actual reason"), Reason->GetText().ToString(), FString(TEXT("Inventory is full")));
    Indicator.SetFailurePresentation(0.0f, 0.0f, 0.0f);
    TestEqual(TEXT("the glyph and verb return together"), Row->GetRenderOpacity(), 1.f);
    TestEqual(TEXT("expired feedback is hidden"), Reason->GetVisibility(), ESlateVisibility::Collapsed);

    UWidgetTree *RailTree = NewObject<UWidgetTree>();
    UHorizontalBox *RailRow = RailTree->ConstructWidget<UHorizontalBox>();
    RailTree->RootWidget = RailRow;
    UCommonActionWidget *PrimaryGlyph = RailTree->ConstructWidget<UCommonActionWidget>();
    UTextBlock *PrimaryLabel = RailTree->ConstructWidget<UTextBlock>();
    UCommonActionWidget *SecondaryGlyph = RailTree->ConstructWidget<UCommonActionWidget>();
    UTextBlock *SecondaryLabel = RailTree->ConstructWidget<UTextBlock>();
    RailRow->AddChild(PrimaryGlyph);
    RailRow->AddChild(PrimaryLabel);
    RailRow->AddChild(SecondaryGlyph);
    RailRow->AddChild(SecondaryLabel);

    FMythicHoldIndicator PrimaryIndicator;
    FMythicHoldIndicator SecondaryIndicator;
    PrimaryIndicator.Attach(*RailTree, *PrimaryGlyph, *PrimaryLabel);
    SecondaryIndicator.Attach(*RailTree, *SecondaryGlyph, *SecondaryLabel);
    TestEqual(TEXT("a world rail keeps one child per action"), RailRow->GetChildrenCount(), 2);
    const UPanelWidget *PrimaryRow = PrimaryGlyph->GetParent();
    const UPanelWidget *SecondaryRow = SecondaryGlyph->GetParent();
    TestTrue(TEXT("the rail preserves tap and hold order"), PrimaryRow && SecondaryRow
             && RailRow->GetChildAt(0) == PrimaryRow->GetParent()
             && RailRow->GetChildAt(1) == SecondaryRow->GetParent());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSignalTest, "Mythic.UI.Signals",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSignalTest::RunTest(const FString &) {
    const auto *Kit = UMythicUIKit::Get();
    if (!TestNotNull(TEXT("the player has an interface kit"), Kit)) return false;
    TestTrue(TEXT("a distant call keeps its direction and volume"), Kit->Audio.SignalDirection
        && Kit->Audio.SignalDirection->Attenuation.bSpatialize && !Kit->Audio.SignalDirection->Attenuation.bAttenuate);
    TArray<const FSlateBrush *> Marks;
    TSet<const USoundBase *> Cues;
    const auto *Intents = StaticEnum<EMythicPingIntent>();
    for (int32 Index = 0; Index < Intents->NumEnums() - 1; ++Index) {
        const auto Intent = static_cast<EMythicPingIntent>(Intents->GetValueByIndex(Index));
        const auto *Art = Kit->Signals.Find(Intent);
        if (!TestNotNull(Intents->GetNameStringByIndex(Index), Art)) return false;
        TestTrue(TEXT("a command with a painting"), !Art->Command.IsEmpty() && Art->Symbol.GetResourceObject());
        const FBox2f Region = Art->Symbol.GetUVRegion();
        for (const auto *Other : Marks) {
            TestTrue(TEXT("every mark reads without colour"), Other->GetResourceObject() != Art->Symbol.GetResourceObject()
                || Other->GetUVRegion() != Region);
        }
        Marks.Add(&Art->Symbol);
        TestTrue(TEXT("a distinct audible cue"), Art->Sound && Art->Sound->GetDuration() > 0.f && !Cues.Contains(Art->Sound.Get()));
        Cues.Add(Art->Sound.Get());
    }
    for (const FVector2D Half : {FVector2D(413., 319.), FVector2D(1720., 720.)}) {
        const FVector2D Centre = Half + FVector2D(78., 113.);
        const FBox2D Screen(Centre - Half, Centre + Half);
        for (const auto &Offset : {FVector2D::ZeroVector, Half, Half * -2.}) {
            TArray<FBox2D> Taken;
            for (const auto *Mark : Marks) {
                const FVector2D Size = FVector2D(Mark->GetImageSize()) + FVector2D(110., 58.);
                const auto Spot = FMythicSignalPlacement::Fit(Offset, false, Centre, Half, Size, Taken);
                const FBox2D Box(Spot.Centre - Size * .5, Spot.Centre + Size * .5);
                TestTrue(TEXT("a signal remains inside its local view"), Screen.IsInsideOrOn(Box.Min) && Screen.IsInsideOrOn(Box.Max));
                TestEqual(TEXT("only edge marks have a bearing"), Spot.Direction.IsNearlyZero(), Offset.IsNearlyZero());
                for (const auto &Occupied : Taken) TestFalse(TEXT("neighbouring signals stay separate"), Occupied.Intersect(Box));
                Taken.Add(Box);
            }
        }
        const auto Behind = FMythicSignalPlacement::Fit({}, true, Centre, Half, FVector2D(140., 96.), {});
        TestTrue(TEXT("directly behind has an unambiguous bearing"), Behind.Direction.Y > 0. && Behind.Centre.Y > Centre.Y);
    }
    return true;
}
