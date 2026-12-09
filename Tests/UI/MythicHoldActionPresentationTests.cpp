#include "Misc/AutomationTest.h"

#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "CommonActionWidget.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/OverlaySlot.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Widgets/MythicHoldIndicator.h"

namespace {
const TCHAR *GenericActionButtonClassPath =
    TEXT("/Game/Mythic/UI/Globals/styles/Buttons/WBPMythic_GenericActionButton.WBPMythic_GenericActionButton_C");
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
    TestEqual(TEXT("the unused CommonUI progress brush draws nothing behind the key glyph"),
              InputGlyph->ProgressMaterialBrush.DrawAs.GetValue(), ESlateBrushDrawType::NoDrawType);

    UProgressBar *Fill = Cast<UProgressBar>(Tree->FindWidget(TEXT("TestGlyphHoldProgress")));
    UTextBlock *Caption = Cast<UTextBlock>(Tree->FindWidget(TEXT("TestGlyphHoldCaption")));
    UTextBlock *Reason = Cast<UTextBlock>(Tree->FindWidget(TEXT("TestGlyphFailureReason")));
    if (!TestNotNull(TEXT("action background fill"), Fill)
        || !TestNotNull(TEXT("hold caption"), Caption)
        || !TestNotNull(TEXT("failure reason"), Reason)) {
        return false;
    }

    TestTrue(TEXT("the backing wraps both the glyph and the verb"), Row->GetParent() == Fill->GetParent());
    const UHorizontalBoxSlot *GlyphSlot = Cast<UHorizontalBoxSlot>(InputGlyph->Slot);
    const UHorizontalBoxSlot *LabelSlot = Cast<UHorizontalBoxSlot>(Label->Slot);
    const UHorizontalBoxSlot *CaptionSlot = Cast<UHorizontalBoxSlot>(Caption->Slot);
    const UOverlaySlot *PromptSlot = Cast<UOverlaySlot>(Row->Slot);
    if (!TestNotNull(TEXT("the glyph has a horizontal box slot"), GlyphSlot)
        || !TestNotNull(TEXT("the verb has a horizontal box slot"), LabelSlot)
        || !TestNotNull(TEXT("the hold caption has a horizontal box slot"), CaptionSlot)
        || !TestNotNull(TEXT("the prompt content has an overlay slot"), PromptSlot)) {
        return false;
    }
    TestEqual(TEXT("glyph is vertically centered"), GlyphSlot->GetVerticalAlignment(), VAlign_Center);
    TestEqual(TEXT("verb shares the glyph alignment"), LabelSlot->GetVerticalAlignment(), GlyphSlot->GetVerticalAlignment());
    TestEqual(TEXT("hold caption shares the verb alignment"), CaptionSlot->GetVerticalAlignment(), LabelSlot->GetVerticalAlignment());
    TestTrue(TEXT("glyph and verb have room between them"), GlyphSlot->GetPadding().Right > 0.0f);
    TestTrue(TEXT("prompt content stays inset from its backing"),
             PromptSlot->GetPadding().Left > 0.0f && PromptSlot->GetPadding().Top > 0.0f);
    TestEqual(TEXT("tap hides the caption"), Caption->GetVisibility(), ESlateVisibility::Collapsed);
    Indicator.SetProgress(0.5f);
    TestEqual(TEXT("tap leaves the background unfilled"), Fill->GetPercent(), 0.0f);
    Indicator.SetRequiresHold(true);
    TestEqual(TEXT("hold is visibly labeled before pressing"), Caption->GetVisibility(), ESlateVisibility::HitTestInvisible);
    Indicator.SetProgress(0.5f);
    TestEqual(TEXT("hold fills the backing"), Fill->GetPercent(), 0.5f);
    Indicator.SetRequiresHold(true);
    TestEqual(TEXT("reapplying the hold state preserves progress"), Fill->GetPercent(), 0.5f);
    Indicator.SetProgress(0.0f);
    TestEqual(TEXT("cancellation resets the fill"), Fill->GetPercent(), 0.0f);

    Indicator.SetFailureText(FText::FromString(TEXT("Inventory is full")));
    Indicator.SetFailurePresentation(1.0f, 0.0f, 1.0f);
    TestEqual(TEXT("rejection shows the reason"), Reason->GetVisibility(), ESlateVisibility::HitTestInvisible);
    TestEqual(TEXT("the prompt presents the actual reason"), Reason->GetText().ToString(), FString(TEXT("Inventory is full")));
    Indicator.SetFailurePresentation(0.0f, 0.0f, 0.0f);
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
