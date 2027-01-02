
#include "Misc/AutomationTest.h"
#include "Player/MythicLookInputModifier.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "CommonActivatableWidgetSwitcher.h"
#include "CommonSessionSubsystem.h"
#include "Misc/NetworkVersion.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/DynamicEntryBox.h"
#include "Components/ListView.h"
#include "Components/TileView.h"
#include "Components/WrapBox.h"
#include "Components/WrapBoxSlot.h"
#include "Components/ScaleBox.h"
#include "Layout/ArrangedChildren.h"
#include "Components/VerticalBox.h"
#include "UI/HUD/MythicHudFeedWidget.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "UI/Widgets/MythicSignalSample.h"
#include "UI/HUD/MythicHudBannerWidget.h"
#include "Rewards/ItemReward.h"
#include "Progression/MythicAchievementDefinition.h"
#include "Progression/MythicUnlockRule.h"
#include "Itemization/Conversion/ConversionRecipe.h"
#include "UI/HUD/MythicHudNotice.h"
#include "UI/HUD/MythicObjectiveTrackerWidget.h"
#include "UI/Widgets/MythicCollectionBar.h"
#include "UI/Widgets/MythicListEntry.h"
#include "Engine/AssetManager.h"
#include "Engine/Texture2D.h"
#include "GameMapsSettings.h"
#include "OnlineSessionSettings.h"
#include "OnlineSubsystemNames.h"
#include "Settings/MythicSessionSettings.h"
#include "System/MythicGameInstance.h"
#include "UI/FrontEnd/MythicPartyScreen.h"
#include "UI/FrontEnd/MythicTitleScreen.h"
#include "World/Death/MythicCorpseConfig.h"
#include "UI/Menu/MythicEscapeMenuWidget.h"
#include "UI/Settings/MythicSettingDefinition.h"
#include "UI/Settings/MythicSettingRowBase.h"
#include "UI/Settings/MythicSettingsScreenBase.h"
#include "CommonActivatableWidget.h"
#include "EnhancedActionKeyMapping.h"
#include "Engine/Blueprint.h"
#include "InputMappingContext.h"
#include "InputCoreTypes.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/UnrealType.h"

#include "GameplayTagsManager.h"
#include "InputAction.h"
#include "Input/MythicControlsSettings.h"
#include "Progression/Runes/MythicRuneComponent.h"
#include "UI/MythicHUDLayout.h"
#include "Animation/WidgetAnimation.h"
#include "Animation/WidgetAnimationBinding.h"
#include "UI/Inventory/MythicAffixRowWidget.h"
#include "UI/Inventory/MythicSocketRowWidget.h"
#include "UI/Inventory/MythicBackpackWidget.h"
#include "UI/Inventory/MythicItemDetailsWidget.h"
#include "UI/Menu/MythicAbilityPickerWidget.h"
#include "UI/Menu/MythicCharacterPageWidget.h"
#include "UI/Menu/MythicAppearanceWidget.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Engine/SkeletalMesh.h"
#include "ReferenceSkeleton.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "Settings/MythicPersistenceSettings.h"
#include "UI/Menu/MythicLoadoutPage.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Itemization/Sockets/MythicTags_Sockets.h"
#include "UI/MythicUIKit.h"
#include "UI/Widgets/MythicSectionHeader.h"
#include "UI/Widgets/MythicBarWidget.h"
#include "UI/Widgets/MythicClothImage.h"
#include "UI/Widgets/MythicButtonFeedback.h"
#include "CommonButtonBase.h"
#include "UI/Widgets/MythicGoldAmount.h"
#include "UI/Widgets/MythicConfirmPromptWidget.h"
#include "UI/Widgets/MythicMenuFrame.h"
#include "CommonActionWidget.h"
#include "Components/TextBlock.h"
#include "Itemization/MythicLootSettings.h"
#include "World/Harvesting/MythicHarvestPromptWidget.h"
#include "UI/Widgets/MythicStallMenuWidget.h"
#include "UI/Widgets/MythicStorageMenuWidget.h"
#include "UI/Widgets/MythicVendorMenuWidget.h"
#include "UI/Widgets/MythicStationMenuWidget.h"
#include "UI/Menu/MythicRuneSocketWidget.h"
#include "CommonTextBlock.h"
#include "Components/SizeBox.h"
#include "Components/StackBox.h"
#include "Components/SizeBoxSlot.h"
#include "Components/Spacer.h"
#include "UI/Widgets/MythicAbilityHudWidget.h"
#include "Components/GridPanel.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/RichTextBlock.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/HorizontalBox.h"
#include "Components/Image.h"
#include "Components/ScrollBox.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialParameterCollection.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "UI/Widgets/MythicWorldClockWidget.h"
#include "UI/Nameplate/MythicNameplateLayer.h"
#include "UI/Nameplate/MythicNameplatePolicy.h"
#include "UI/Nameplate/MythicNameplateVisualStyle.h"
#include "UI/Widgets/MythicCombatUtilityOverlay.h"
#include "UI/Widgets/MythicCompassWidget.h"
#include "UI/Widgets/MythicIllustration.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Menu/MythicMenuShell.h"
#include "UI/Menu/MythicProficiencyPageWidget.h"
#include "UI/Menu/MythicRouteInk.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "UI/Menu/MythicRunePickerWidget.h"
#include "UI/Dialogue/MythicDialoguePanel.h"
#include "PrimaryGameLayout.h"
#include "UI/Nameplate/MythicEntityInspectPage.h"

namespace {
/**
 * The CDO of every Blueprint under /Game/Mythic deriving from T, so authored defaults are what gets checked.
 *
 * Scoped to the project's own content on purpose. Loading every Blueprint in the project drags in plugin and
 * demo assets, and any error they log lands inside this test's window and is reported as this test failing.
 */
template <typename T>
void GatherAuthoredDefaults(TArray<const T *> &Out) {
    FAssetRegistryModule &Module = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
    IAssetRegistry &Registry = Module.Get();

    FARFilter Filter;
    Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
    Filter.PackagePaths.Add(TEXT("/Game/Mythic"));
    Filter.bRecursivePaths = true;
    // Widget blueprints derive from UBlueprint rather than being it, and every asset here is one.
    Filter.bRecursiveClasses = true;

    TArray<FAssetData> Blueprints;
    Registry.GetAssets(Filter, Blueprints);
    for (const FAssetData &Asset : Blueprints) {
        // Ask the registry which native parent this Blueprint has before loading it, so only candidates pay
        // the load.
        const FString ParentPath = Asset.GetTagValueRef<FString>(FBlueprintTags::NativeParentClassPath);
        if (!ParentPath.IsEmpty() && !ParentPath.Contains(T::StaticClass()->GetName())) {
            continue;
        }
        const UBlueprint *BP = Cast<UBlueprint>(Asset.GetAsset());
        if (!BP || !BP->GeneratedClass || !BP->GeneratedClass->IsChildOf(T::StaticClass())) {
            continue;
        }
        if (const T *Defaults = Cast<T>(BP->GeneratedClass->GetDefaultObject())) {
            Out.Add(Defaults);
        }
    }
}

const UWidgetBlueprintGeneratedClass *MenuRoute_WidgetClass(const UObject *Host, FName Name) {
    const auto *Field = FindFProperty<FClassProperty>(Host->GetClass(), Name);
    return Field ? Cast<UWidgetBlueprintGeneratedClass>(Field->GetPropertyValue_InContainer(Host)) : nullptr;
}

bool IsAuthoredBackHandler(const UCommonActivatableWidget *Widget) {
    static const FBoolProperty *BackHandlerProperty =
        FindFProperty<FBoolProperty>(UCommonActivatableWidget::StaticClass(), TEXT("bIsBackHandler"));
    return Widget && BackHandlerProperty
        && BackHandlerProperty->GetPropertyValue_InContainer(Widget);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFadeTest,
    "Mythic.Arch.UI.FadeSteps", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicFadeTest::RunTest(const FString &) {
    const auto &Style = FMythicUIStyle::Get();
    if (!TestTrue(TEXT("A full fade needs intermediate frames"), Style.MinimumFadeSteps > 1
        && Style.RevealSeconds > 0 && Style.RetireSeconds > 0 && Style.ReducedFadeSeconds > 0)) return false;
    using FFade = UMythicUIManagerSubsystem::FTransition;
    for (bool bReveal : {true, false}) {
        const float Span = bReveal ? Style.RevealSeconds : Style.RetireSeconds;
        FFade Full;
        Full.Start = bReveal ? 0.f : 1.f;
        Full.End = 1.f - Full.Start;
        Full.Time(Span, 0.f, false);
        Full.Advance(Span);
        TestTrue(TEXT("A stall cannot finish a new transition"),
            Full.Elapsed > 0.f && FMath::IsNearlyEqual(Full.Elapsed * Style.MinimumFadeSteps, Span));
        FFade Return;
        Return.Start = FMath::Lerp(Full.Start, Full.End, FMath::SmoothStep(0.f, Span, Full.Elapsed));
        Return.End = Full.Start;
        Return.Time(Span, 0.f, false);
        Return.Advance(Span);
        TestTrue(TEXT("A small reversal settles within one step"), Return.Elapsed >= Return.Duration);

        FFade Reduced;
        Reduced.End = 1.f;
        Reduced.Time(Span, Span, true);
        Reduced.Advance(Span + Span);
        TestTrue(TEXT("A stall consumes the entire delay and only one step"),
            FMath::IsNearlyEqual(Reduced.Elapsed, Full.Elapsed));
        TestTrue(TEXT("Reduced motion takes less time"), Reduced.Duration < Full.Duration);
        FFade Dim;
        Dim.End = .5f;
        Dim.Time(Span, 0.f, false);
        TestTrue(TEXT("A half-strength mark takes half the time"), FMath::IsNearlyEqual(Dim.Duration * 2, Span));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRefusalTest,
    "Mythic.Arch.UI.RefusedPress", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicRefusalTest::RunTest(const FString &) {
    const auto &Style = FMythicUIStyle::Get();
    const float Span = Style.RefusalPulseSeconds;
    if (!TestTrue(TEXT("The pulse has time to move"), Span > 0.f)) return false;
    const auto First = FMythicRefusalFrame::At(0.f, true);
    const auto Press = FMythicRefusalFrame::At(Span * .25f, false);
    const auto Read = FMythicRefusalFrame::At(Span + Style.RefusalSeconds * .5f, true);
    const auto Last = FMythicRefusalFrame::At((Span + Style.RefusalSeconds) + Span, true);
    TestTrue(TEXT("Enter without a full brightness frame"), !First.bFinished && First.Text == 0 && First.Pulse == 0);
    TestTrue(TEXT("A blocked action leaves its original label in place"), Press.Nudge > 0 && Press.Pulse > 0 && Press.Text == 0);
    TestTrue(TEXT("A precheck needs no reading delay"), FMythicRefusalFrame::At(Span, false).bFinished);
    TestTrue(TEXT("The explanation settles long enough to read"), Read.Text == 1 && Read.Pulse == 0 && Read.Rise == 0);
    TestTrue(TEXT("The final frame leaves no offset or flash"), Last.bFinished && Last.Nudge == 0 && Last.Text == 0 && Last.Pulse == 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGroupHeadingsTest,
    "Mythic.Arch.UI.GroupHeadings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicGroupHeadingsTest::RunTest(const FString &) {
    TArray<const UMythicSectionHeader *> Headers;
    GatherAuthoredDefaults(Headers);
    if (!TestFalse(TEXT("Sections have authored headers"), Headers.IsEmpty())) return false;
    for (const auto *Header : Headers) {
        const auto *Tree = CastChecked<UWidgetBlueprintGeneratedClass>(Header->GetClass())->GetWidgetTreeArchetype();
        TestFalse(Header->GetName() + TEXT(" leaves focus to the rows"), Header->IsFocusable());
        TestNull(Header->GetName() + TEXT(" has no inactive toggle"), Tree->FindWidget(TEXT("Img_Chevron")));
        TestNull(Header->GetName() + TEXT(" has no rollover for a static caption"), Tree->FindWidget(TEXT("Img_HoverBacking")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHarvestCueTest,
    "Mythic.Arch.UI.HarvestCue", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicHarvestCueTest::RunTest(const FString &) {
    const auto *Screen = Cast<UWidgetBlueprintGeneratedClass>(GetDefault<UMythicLootSettings>()->PromptWidgetClass.LoadSynchronous());
    const auto *Tree = Screen ? Screen->GetWidgetTreeArchetype() : nullptr;
    if (!TestNotNull(TEXT("Harvest uses the configured prompt"), Tree)) return false;

    const auto *Action = Cast<UCommonActionWidget>(Tree->FindWidget(TEXT("PrimaryGlyph")));
    const auto *Tool = Cast<UImage>(Tree->FindWidget(TEXT("ToolIcon")));
    TestNotNull(TEXT("A verb or tool requirement is readable without the icon"), Cast<UTextBlock>(Tree->FindWidget(TEXT("PromptLabel"))));
    TestTrue(TEXT("The live key and required tool share one place in the authored layout"),
        Action && Tool && Action->GetParent() && Action->GetParent() == Tool->GetParent());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicJourneyTest,
    "Mythic.Arch.UI.Journey", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicJourneyTest::RunTest(const FString &) {
    auto CheckList = [this](const UClass *Screen, FName Name) {
        const auto *Widget = Cast<UWidgetBlueprintGeneratedClass>(Screen);
        const auto *Tree = Widget ? Widget->GetWidgetTreeArchetype() : nullptr;
        const auto *List = Tree ? Cast<UListView>(Tree->FindWidget(Name)) : nullptr;
        if (!TestNotNull(Name.ToString(), List)) return;
        const auto Entry = List->GetEntryWidgetClass();
        TestTrue(TEXT("recycled entries show the live identity and selection"),
            Entry && Entry->IsChildOf(UMythicJourneyRow::StaticClass()));
        const auto *Row = Cast<UWidgetBlueprintGeneratedClass>(Entry.Get());
        const auto *RowTree = Row ? Row->GetWidgetTreeArchetype() : nullptr;
        const auto *Identity = RowTree ? Cast<UCommonTextBlock>(RowTree->FindWidget(TEXT("NameText"))) : nullptr;
        TestTrue(TEXT("Names with the same prefix keep their distinguishing suffix in a single line"),
            Identity && !Identity->GetAutoWrapText()
            && Identity->GetTextOverflowPolicy() == ETextOverflowPolicy::MiddleEllipsis);
    };

    TArray<const UMythicTitleScreen *> Titles;
    GatherAuthoredDefaults(Titles);
    if (!TestEqual(TEXT("one title screen"), Titles.Num(), 1)) return false;
    const auto *Title = Titles[0];
    CheckList(Title->GetClass(), TEXT("Records"));
    CheckList(Title->GetClass(), TEXT("GameList"));
    const auto *TitleTree = CastChecked<UWidgetBlueprintGeneratedClass>(Title->GetClass())->GetWidgetTreeArchetype();
    const auto *Directory = TitleTree->FindWidget(TEXT("BrowserPane"));
    const auto *Wash = TitleTree->FindWidget(TEXT("DirectoryWash"));
    const auto *Games = Cast<UListView>(TitleTree->FindWidget(TEXT("GameList")));
    const auto *Tools = TitleTree->FindWidget(TEXT("DirectoryTools"));
    const auto *Query = TitleTree->FindWidget(TEXT("FindGame"));
    const auto *Feedback = TitleTree->FindWidget(TEXT("SearchNote"));
    auto *Journey = Cast<UVerticalBox>(TitleTree->FindWidget(TEXT("Journey")));
    const auto *Column = Cast<UVerticalBox>(Directory);
    const auto *Backdrop = Wash ? Cast<UMythicMenuFrame>(Wash->GetParent()) : nullptr;
    TestTrue(TEXT("The directory stays within reach while its backdrop covers a wide screen"),
        Directory && Backdrop && Backdrop->bExtendBackdrop && !Backdrop->bAnchorLeft
        && Backdrop->GetParent() == TitleTree->RootWidget && Directory->GetParent() == TitleTree->RootWidget
        && Journey && Directory != Journey);
    const auto *HeadingText = Cast<UCommonTextBlock>(TitleTree->FindWidget(TEXT("JourneyTitle")));
    const auto *HeadingFit = HeadingText ? Cast<UScaleBox>(HeadingText->GetParent()) : nullptr;
    const auto *HeadingSlot = HeadingFit ? Cast<UHorizontalBoxSlot>(HeadingFit->Slot) : nullptr;
    TestTrue(TEXT("A translated chapter title stays within its share of the heading, clear of search"),
        HeadingSlot && HeadingSlot->GetSize().SizeRule == ESlateSizeRule::Fill
        && HeadingFit->GetStretch() == EStretch::ScaleToFit && HeadingFit->GetStretchDirection() == EStretchDirection::DownOnly
        && HeadingText->GetWrapTextAt() > 0.f);
    const auto *Band = Cast<UWrapBox>(TitleTree->FindWidget(TEXT("SearchBand")));
    const auto *SearchRoom = Cast<USizeBox>(TitleTree->FindWidget(TEXT("QueryRoom")));
    const auto *QuerySlot = SearchRoom ? Cast<UWrapBoxSlot>(SearchRoom->Slot) : nullptr;
    const auto *Order = TitleTree->FindWidget(TEXT("OrderControls"));
    TestTrue(TEXT("Sort can move to a second line before the search field loses its space"),
        Band && QuerySlot && Order && Query && SearchRoom->GetWidthOverride() > 0.f
        && QuerySlot->GetFillSpanWhenLessThan() >= SearchRoom->GetWidthOverride() && Query->GetParent() == SearchRoom
        && SearchRoom->GetParent() == Band && Order->GetParent() == Band);
    for (const auto *Target : {TEXT("PreviousOrder"), TEXT("CycleOrder"), TEXT("NextOrder")}) {
        const auto *Button = Cast<UCommonButtonBase>(TitleTree->FindWidget(Target));
        TestTrue(TEXT("The sort label and both ends respond to a pointer without three extra tab stops"),
            Button && !Button->GetIsFocusable());
    }
    TestTrue(TEXT("The game query and order stay above the feedback"),
        Column && Tools && Band && Feedback && Band->GetParent() == Tools && Tools->GetParent() == Directory
        && Feedback->GetParent() == Directory && Column->GetChildIndex(Tools) < Column->GetChildIndex(Feedback));
    TestTrue(TEXT("The directory fits whole game rows with separate population and connection readings"),
        Games && Cast<UMythicRowWindow>(Games->GetParent()) && Games->GetParent()->GetParent() == Directory
        && Games->GetEntryWidgetClass() && Games->GetEntryWidgetClass()->IsChildOf(UMythicGameRow::StaticClass()));
    const auto *FullName = Cast<UCommonTextBlock>(TitleTree->FindWidget(TEXT("FullGameName")));
    const auto *Back = TitleTree->FindWidget(TEXT("ReturnBtn"));
    TestTrue(TEXT("A long public name wraps below the fixed commands"),
        Journey && FullName && FullName->GetAutoWrapText() && Back
        && FullName->GetParent() == Journey && Journey->GetChildIndex(FullName) > Journey->GetChildIndex(Back));
    const auto *Reservation = TitleTree->FindWidget(TEXT("Reservation"));
    const auto *CancelVisit = Cast<UMythicJourneyButton>(TitleTree->FindWidget(TEXT("BreakAway")));
    const auto *Light = Cast<UImage>(TitleTree->FindWidget(TEXT("VisitLamp")));
    TestTrue(TEXT("Cancel stays reachable while the directory and its commands are disabled"),
        Journey && Reservation && Reservation->GetParent() == Journey->GetParent() && CancelVisit
        && CancelVisit->GetParent() == Reservation && CancelVisit->GetIsFocusable() && Light
        && Cast<UMaterialInterface>(Light->GetBrush().GetResourceObject()));
    const auto *GameRow = Games ? Cast<UWidgetBlueprintGeneratedClass>(Games->GetEntryWidgetClass().Get()) : nullptr;
    const auto *DirectoryEntryTree = GameRow ? GameRow->GetWidgetTreeArchetype() : nullptr;
    const auto *Facts = DirectoryEntryTree ? Cast<UStackBox>(DirectoryEntryTree->FindWidget(TEXT("TravelFacts"))) : nullptr;
    const auto *People = DirectoryEntryTree ? Cast<USizeBox>(DirectoryEntryTree->FindWidget(TEXT("HeadCount"))) : nullptr;
    const auto *Ping = DirectoryEntryTree ? Cast<USizeBox>(DirectoryEntryTree->FindWidget(TEXT("ConnectionTime"))) : nullptr;
    const auto *Height = DirectoryEntryTree ? Cast<USizeBox>(DirectoryEntryTree->FindWidget(TEXT("RecordHeight"))) : nullptr;
    const auto *Record = Facts ? Facts->GetParent() : nullptr;
    const auto *RowSlot = Record ? Cast<UOverlaySlot>(Record->Slot) : nullptr;
    const auto *Breakpoint = GameRow ? FindFProperty<FFloatProperty>(GameRow, TEXT("SideBySideWidth")) : nullptr;
    TestTrue(TEXT("The row can stack players and ping beside the name without getting taller"),
        Facts && People && Ping && Height && RowSlot && Breakpoint && SearchRoom
        && Facts->GetChildrenCount() == 2 && Facts->GetChildAt(0) == People && Facts->GetChildAt(1) == Ping
        && People->GetHeightOverride() > 0.f && Ping->GetHeightOverride() > 0.f
        && People->GetHeightOverride() + Ping->GetHeightOverride() + RowSlot->GetPadding().GetTotalSpaceAlong<Orient_Vertical>()
            <= Height->GetHeightOverride()
        && Breakpoint->GetPropertyValue_InContainer(GameRow->GetDefaultObject()) > SearchRoom->GetWidthOverride());
    const auto *LockMark = DirectoryEntryTree ? DirectoryEntryTree->FindWidget(TEXT("Restricted")) : nullptr;
    const auto *GuestMark = DirectoryEntryTree ? DirectoryEntryTree->FindWidget(TEXT("PeopleMark")) : nullptr;
    TestTrue(TEXT("A locked game keeps the same reading space as an open game"),
        LockMark && GuestMark && LockMark->GetParent() == GuestMark->GetParent());
    const auto *ReadingLight = DirectoryEntryTree ? Cast<UImage>(DirectoryEntryTree->FindWidget(TEXT("ReadingLight"))) : nullptr;
    TestTrue(TEXT("The chosen host and its readings share one quiet highlight"),
        ReadingLight && Cast<UMaterialInterface>(ReadingLight->GetBrush().GetResourceObject())
        && ReadingLight->GetVisibility() == ESlateVisibility::Collapsed);
    const auto *ClosedDoor = TitleTree->FindWidget(TEXT("ClosedDoor"));
    const auto *VisitCommand = TitleTree->FindWidget(TEXT("Forward"));
    TestTrue(TEXT("An unavailable host replaces the action with a readable reason"),
        ClosedDoor && VisitCommand && ClosedDoor->GetParent() == VisitCommand->GetParent()
        && ClosedDoor->GetVisibility() == ESlateVisibility::Collapsed);
    const auto *JoinSpace = Cast<USpacer>(TitleTree->FindWidget(TEXT("JoinSpace")));
    const auto *CommandType = VisitCommand ? Cast<UWidgetBlueprintGeneratedClass>(VisitCommand->GetClass()) : nullptr;
    const auto *CommandTree = CommandType ? CommandType->GetWidgetTreeArchetype() : nullptr;
    const auto *CommandSize = CommandTree ? Cast<USizeBox>(CommandTree->FindWidget(TEXT("ButtonBox"))) : nullptr;
    TestTrue(TEXT("a reply cannot move Refresh under a held pointer"),
        JoinSpace && CommandSize && VisitCommand && JoinSpace->GetParent() == VisitCommand->GetParent()
        && JoinSpace->GetVisibility() == ESlateVisibility::Collapsed
        && JoinSpace->GetSize().Y == CommandSize->GetMinDesiredHeight() && JoinSpace->GetSize().Y > 0.);
    const auto *RosterWindow = TitleTree->FindWidget(TEXT("RecordWindow"));
    TestTrue(TEXT("Saved characters retain a separate list on the narrow chapter"),
        Journey && RosterWindow && RosterWindow->GetParent() == Journey);
    const auto *Explanations = Cast<UMythicRowWindow>(TitleTree->FindWidget(TEXT("HostExplanations")));
    const auto *Layers = Cast<UOverlay>(TitleTree->FindWidget(TEXT("AccessLayers")));
    TestTrue(TEXT("Host reserves one measured space for access policies"),
        Explanations && Layers && Layers->GetParent() == Explanations && Explanations->GetParent() == Journey);
    for (const TCHAR *Name : {TEXT("PrivateHelp"), TEXT("InviteHelp"), TEXT("FriendsHelp"), TEXT("PublicHelp")}) {
        const auto *Line = Cast<UCommonTextBlock>(TitleTree->FindWidget(Name));
        TestTrue(TEXT("A translated policy fits the shared width"), Line && Line->GetParent() == Layers && Line->GetAutoWrapText());
    }
    const auto *Credits = TitleTree->FindWidget(TEXT("Credits"));
    if (!TestNotNull(TEXT("Credits share the front end's page transition"), Credits)) return false;
    TestEqual(TEXT("Credits don't occupy space on arrival"), Credits->GetVisibility(), ESlateVisibility::Collapsed);
    for (const FName Mark : {FName(TEXT("GameSignature")), FName(TEXT("EngineSignature"))}) {
        const auto *Image = Cast<UImage>(TitleTree->FindWidget(Mark));
        TestTrue(Mark.ToString(), Image && Image->GetBrush().GetResourceObject());
    }
    for (const FName Name : {FName(TEXT("GameStudio")), FName(TEXT("EngineIntroduction")), FName(TEXT("EngineStudio"))}) {
        const auto *Caption = Cast<UTextBlock>(TitleTree->FindWidget(Name));
        TestTrue(Name.ToString() + TEXT(" can be translated"), Caption && Caption->GetText().ShouldGatherForLocalization());
    }
    const auto *Choose = TitleTree->FindWidget(TEXT("ChooseCue"));
    TestTrue(TEXT("The entire hint scales and hides together"),
        Choose && Cast<UScaleBox>(Choose->GetParent()) && Choose->GetParent() == TitleTree->FindWidget(TEXT("ChooseSpace")));
    TestNull(TEXT("No separate Back caption duplicates the command"), TitleTree->FindWidget(TEXT("DismissCue")));
    for (const auto *Name : {TEXT("ReturnBtn"), TEXT("QuitBtn")}) {
        const auto *Button = Cast<UMythicJourneyButton>(TitleTree->FindWidget(Name));
        const auto *Type = Button ? Cast<UWidgetBlueprintGeneratedClass>(Button->GetClass()) : nullptr;
        const auto *Tree = Type ? Type->GetWidgetTreeArchetype() : nullptr;
        TestTrue(FString(Name) + TEXT(" shows its own bound device shortcut"),
                 Tree && Cast<UCommonActionWidget>(Tree->FindWidget(TEXT("Shortcut"))));
    }
    const float PressTime = FMythicUIStyle::Get().PressSeconds;
    TestTrue(TEXT("Button pressure settles before the page finishes opening"),
        PressTime > 0.f && PressTime <= FMythicUIStyle::Get().RevealSeconds);
    const auto *Settings = CastFieldChecked<FClassProperty>(Title->GetClass()->FindPropertyByName(TEXT("SettingsScreen")));
    const auto *SettingsType = Cast<UClass>(Settings->GetObjectPropertyValue_InContainer(Title));
    const auto *Screen = SettingsType ? Cast<UMythicSettingsScreenBase>(SettingsType->GetDefaultObject()) : nullptr;
    const auto *Catalog = Screen ? Screen->GetCatalog() : nullptr;
    if (!TestNotNull(TEXT("title opens the real settings catalogue"), Catalog)) return false;
    for (TFieldIterator<FTextProperty> Field(UMythicSettingsScreenBase::StaticClass(), EFieldIteratorFlags::ExcludeSuper); Field; ++Field) {
        const FText& Copy = *Field->ContainerPtrToValuePtr<FText>(Screen);
        TestTrue(Field->GetName() + TEXT(" can change with the active language"),
            Copy.IsEmpty() || !Copy.IsCultureInvariant());
    }
    const auto *Sheet = Cast<USizeBox>(TitleTree->FindWidget(TEXT("TitleCloth")));
    const auto *Backing = Cast<USizeBox>(TitleTree->FindWidget(TEXT("StandardCloth")));
    const auto *Edge = Cast<UMythicClothImage>(TitleTree->FindWidget(TEXT("WelcomeIndigo")));
    const auto *TitleSleeve = Cast<UMythicMenuFrame>(TitleTree->FindWidget(TEXT("TitleSleeve")));
    const auto *WelcomeSleeve = Edge ? Cast<UMythicMenuFrame>(Edge->GetParent()) : nullptr;
    TestTrue(TEXT("The title and welcome extend to the screen edge without moving the controls"),
        Sheet && Backing && WelcomeSleeve && TitleSleeve
        && WelcomeSleeve->bExtendBackdrop && WelcomeSleeve->bAnchorLeft
        && TitleSleeve->bExtendBackdrop && TitleSleeve->bAnchorLeft
        && WelcomeSleeve->GetParent() == Backing->GetParent() && TitleSleeve->GetParent() == Backing->GetContent()
        && Backing->GetWidthOverride() < Sheet->GetWidthOverride()
        && Cast<UMythicClothImage>(TitleSleeve->GetContent()) && Edge->GetVisibility() == ESlateVisibility::Collapsed);
    const auto *Prints = CastFieldChecked<FMapProperty>(Title->GetClass()->FindPropertyByName(TEXT("CommandPrints")));
    using EPrint = EMythicJourneyCommand;
    const auto &Icons = *Prints->ContainerPtrToValuePtr<TMap<EPrint, TObjectPtr<UMaterialInterface>>>(Title);
    TSet<const UMaterialInterface *> Marks;
    for (EPrint Key : {EPrint::Find, EPrint::Reveal, EPrint::Conceal, EPrint::Code}) {
        if (const auto *Mark = Icons.FindRef(Key).Get()) Marks.Add(Mark);
    }
    TestEqual(TEXT("Looking up a session, showing, hiding and entering codes have distinct signs"), Marks.Num(), 4);
    const auto *Welcome = Cast<UScrollBox>(TitleTree->FindWidget(TEXT("ComfortRows")));
    const auto *Chapter = Cast<USizeBox>(TitleTree->FindWidget(TEXT("ChapterWidth")));
    TestTrue(TEXT("The chapter can change size without resizing the fading cloth"),
        Backing && Chapter && Chapter->GetParent() == Backing->GetParent()
        && Chapter->GetWidthOverride() == Backing->GetWidthOverride());
    TestTrue(TEXT("Long preferences scroll independently of both commands"),
             Welcome && Journey && Welcome->GetParent() == Journey
             && Welcome->GetClipping() == EWidgetClipping::ClipToBounds);
    const auto *Options = CastFieldChecked<FArrayProperty>(Title->GetClass()->FindPropertyByName(TEXT("ComfortOptions")));
    const auto &Keys = *Options->ContainerPtrToValuePtr<TArray<FName>>(Title);
    for (FName Key : {FName(TEXT("UIScale")), FName(TEXT("InterfaceVolume")), FName(TEXT("bReducedInterfaceMotion")),
                      FName(TEXT("bHighContrastInterface")), FName(TEXT("CameraShakeIntensity")),
                      FName(TEXT("bSoundCaptions")), FName(TEXT("SignalPalette"))}) {
        TestTrue(*Key.ToString(), Keys.Contains(Key));
    }
    TSet<FName> Seen;
    for (FName Key : Keys) {
        TestFalse(TEXT("each preference appears once"), Seen.Contains(Key));
        Seen.Add(Key);
        const auto *Def = Catalog->Settings.FindByPredicate([Key](const auto &Field) {
            return Field.Source == EMythicSettingSource::Property && Field.SourceName == Key;
        });
        if (TestNotNull(Key.ToString(), Def)) {
            const auto *Class = Cast<UWidgetBlueprintGeneratedClass>(Screen->GetRowClassFor(Def->Control).Get());
            if (!TestNotNull(TEXT("the first visit shares the full settings control"), Class)) return false;
            const auto *Tree = Class->GetWidgetTreeArchetype();
            TestNotNull(TEXT("The controls fade at the scroll edge"), Cast<UMythicScrollRow>(Tree->RootWidget));
            const auto Part = Def->Control == EMythicSettingControl::Slider ? TEXT("TrackBox")
                : Def->Control == EMythicSettingControl::Toggle ? TEXT("Btn_Switch") : TEXT("Btn_Value");
            TestNotNull(Key.ToString(), Tree->FindWidget(Part));
        }
    }

    TArray<const UMythicEscapeMenuWidget *> Menus;
    GatherAuthoredDefaults(Menus);
    if (!TestEqual(TEXT("one in-game menu"), Menus.Num(), 1)) return false;
    TestTrue(TEXT("preferences agree before and after travel"), Menus[0]->GetSettingsScreenClass().Get() == SettingsType);
    const auto Party = Menus[0]->GetPartyScreenClass();
    if (!TestTrue(TEXT("party page is connected"), Party && Party->IsChildOf(UMythicPartyScreen::StaticClass()))) return false;
    TestTrue(TEXT("party page handles Back"), IsAuthoredBackHandler(Party->GetDefaultObject<UCommonActivatableWidget>()));
    CheckList(Party.Get(), TEXT("Roster"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDeferredBannerTest, "Mythic.Arch.UI.DeferredBanners",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDeferredBannerTest::RunTest(const FString &Parameters) {
    TArray<FMythicHudNotice> Waiting;
    FMythicHudNotice First;
    First.Kind = EMythicNoticeKind::Progression;
    First.bFirstSighting = true;
    TestFalse(TEXT("a page has no collection point"), First.EndsAt(FVector::ZeroVector));
    FMythicHudNotice Work;
    Work.Kind = EMythicNoticeKind::Status;
    Work.bUntilVisit = true;
    FMythicHudNotice Other = Work;
    Other.VisitPoint = FVector::UpVector;

    FMythicHudNoticeRules::QueueBanner(Waiting, First, 2);
    FMythicHudNoticeRules::QueueBanner(Waiting, Work, 2);
    Work.Count = 3;
    FMythicHudNoticeRules::QueueBanner(Waiting, Work, 2);
    TestTrue(TEXT("the latest report from one bench replaces its earlier report even in a full queue"),
        Waiting.Num() == 2 && Waiting[0].bFirstSighting && Waiting[1].Count == Work.Count);
    FMythicHudNoticeRules::QueueBanner(Waiting, Other, 2);
    Waiting.RemoveAll([](const auto &Notice) { return Notice.EndsAt(FVector::ZeroVector); });
    TestTrue(TEXT("visiting one tray leaves the other report intact"),
        Waiting.Num() == 1 && Waiting[0].EndsAt(Other.VisitPoint));
    TestTrue(TEXT("an immediate warning bypasses the waiting banners"),
        FMythicHudNoticeRules::GoesToFeed(EMythicNoticeKind::Warning) &&
        !FMythicHudNoticeRules::GoesToBanner(EMythicNoticeKind::Warning));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTradeNoticeTest, "Mythic.Arch.UI.EarnedSeals",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicTradeNoticeTest::RunTest(const FString &) {
    TArray<const UMythicHudBannerWidget *> Banners;
    GatherAuthoredDefaults(Banners);
    if (!TestEqual(TEXT("Shared announcement"), Banners.Num(), 1)) return false;
    const auto *Tree = CastChecked<UWidgetBlueprintGeneratedClass>(Banners[0]->GetClass())->GetWidgetTreeArchetype();
    const auto *TradeName = Cast<UCommonTextBlock>(Tree->FindWidget(TEXT("Txt_Title")));
    const auto *Detail = Cast<URichTextBlock>(Tree->FindWidget(TEXT("Rich_Detail")));
    const auto *Rank = Tree->FindWidget(TEXT("Rank"));
    const auto *Placement = Rank ? Cast<UHorizontalBoxSlot>(Rank->Slot) : nullptr;
    TestTrue(TEXT("Allow room for the level beside the first line of a long trade name"),
        TradeName && !TradeName->GetAutoWrapText() && TradeName->GetWrapTextAt() > 0.f
        && Detail && Detail->GetWrapTextAt() > TradeName->GetWrapTextAt()
        && Placement && Placement->GetVerticalAlignment() == VAlign_Top);
    const auto *Seal = Cast<UMythicClothImage>(Tree->FindWidget(TEXT("Wax")));
    const auto *Brush = Seal ? Cast<UMaterialInterface>(Seal->GetBrush().GetResourceObject()) : nullptr;
    float Earned = 0;
    TestTrue(TEXT("The tool on the sheet and the impression are independent layers"),
        Tree->FindWidget(TEXT("TradeTool")) && Brush
        && Brush->GetScalarParameterValue(FName(TEXT("Earned")), Earned) && Earned > 0.f);

    TArray<FAssetData> Assets;
    FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get()
        .GetAssetsByPath(TEXT("/Game/Mythic/Proficiencies"), Assets, true);
    TestNotNull(TEXT("Grants borrow the same row as the chapter"), Cast<UMythicGrantLine>(Tree->FindWidget(TEXT("Grant"))));
    const auto *Sparks = Cast<UMythicClothImage>(Tree->FindWidget(TEXT("Sparks")));
    const auto *Light = Sparks ? Cast<UMaterialInterface>(Sparks->GetBrush().GetResourceObject()) : nullptr;
    float Quiet = 0.f;
    TestTrue(TEXT("The burst can suppress flashes"), Light && Light->GetScalarParameterValue(TEXT("QuietFlashes"), Quiet));
    const auto *Effect = FindFProperty<FObjectProperty>(Banners[0]->GetClass(), TEXT("Celebration"));
    TestTrue(TEXT("The owning player has a local effect"), Effect && Effect->GetObjectPropertyValue_InContainer(Banners[0]));

    FMythicAwardQueue Queue;
    FMythicHudNotice Out;
    int32 Tracks = 0;
    for (const auto &Asset : Assets) {
        auto *Trade = Cast<UProficiencyDefinition>(Asset.GetAsset());
        if (!Trade) continue;
        if (!TestTrue(Trade->Name.ToString(), !Trade->Icon.IsNull() && Trade->HasOrderedMilestones())) continue;
        ++Tracks;
        FMythicHudNotice LevelNotice;
        LevelNotice.Kind = EMythicNoticeKind::Celebration;
        LevelNotice.Proficiency = Trade;
        LevelNotice.Award.Count = 1;
        for (int32 Level = 2; Level <= Trade->MaxLevel; ++Level) {
            LevelNotice.Award.Level = Level;
            Queue.Add(LevelNotice);
        }
        for (int32 Level = 2; Level <= Trade->MaxLevel; ++Level) {
            if (!TestTrue(TEXT("Every earned level gets a turn"), Queue.Take(Out) && Out.Award.Level == Level)) return false;
            const FMythicAwardReading Reading(Out);
            TestTrue(Trade->Name.ToString(), Reading.Title.EqualTo(Trade->Name) && !Reading.Rank.IsEmpty()
                && !Reading.Icon.IsNull() && !Reading.Grant.Description.IsEmptyOrWhitespace());
            const int32 Index = Trade->FirstMarkAt(Level);
            if (Trade->GetMilestoneLevel(Index) == Level) {
                TestTrue(TEXT("A milestone retains its own name"), Reading.Detail.EqualTo(Trade->KeyMilestones[Index].Name));
            }
        }
        TestFalse(TEXT("No second reading"), Queue.Take(Out));
    }
    TestTrue(TEXT("Checked the current roster"), Tracks > 0);

    auto *Goods = NewObject<UItemDefinition>();
    auto *Gift = NewObject<UItemReward>();
    Gift->Item = Goods;
    Gift->Quantity = 3;
    FMilestone Step;
    Step.Level = 5;
    Step.Rewards = {Gift, Gift, Gift, Gift, nullptr};
    TArray<FProficiencyAward> Awards;
    Awards.AddDefaulted();
    Awards[0].Level = Step.Level;
    FProficiencyAward::Record(Awards, 0, Step, 0, {true, false});
    FProficiencyAward::Record(Awards, 0, Step, 1, {true, false});
    FProficiencyAward::Record(Awards, 0, Step, 2, {true, true});
    FProficiencyAward::Record(Awards, 0, Step, 3, {false, false});
    FProficiencyAward::Record(Awards, 0, Step, 4, {false, false});
    TestTrue(TEXT("One level, six received, three dropped and no promise of failed grants"),
        Awards.Num() == 3 && Awards[0].Count == 0 && Awards[1].Count == 6 && !Awards[1].bDroppedNearby
        && Awards[2].Count == 3 && Awards[2].bDroppedNearby);

    auto *Craft = NewObject<UProficiencyDefinition>();
    Craft->MaxLevel = Step.Level;
    auto &Last = Craft->KeyMilestones.AddDefaulted_GetRef();
    Last.Level = Step.Level;
    Last.Rewards.Add(Gift);
    FMythicHudNotice Bonus;
    Bonus.Kind = EMythicNoticeKind::Celebration;
    Bonus.Proficiency = Craft;
    Bonus.Award.Level = Step.Level;
    Bonus.Award.Grant = 0;
    Bonus.Award.Count = Gift->Quantity;
    TestTrue(TEXT("A milestone item keeps the same painting as a separate gift"),
        FMythicAwardReading(Bonus).Portrait == FSoftObjectPath(Goods));

    FMythicHudNotice Item;
    Item.Kind = EMythicNoticeKind::Celebration;
    Item.Pickup = Goods;
    Item.Count = 2;
    Queue.Add(Item);
    Queue.Add(Item);
    Item.bDroppedNearby = true;
    Queue.Add(Item);
    auto *Rule = NewObject<UMythicUnlockRule>();
    Rule->Effect = EMythicUnlockEffect::GrantPerkSlot;
    FMythicHudNotice NewSlot;
    NewSlot.Kind = EMythicNoticeKind::Celebration;
    NewSlot.Discovery = Rule;
    NewSlot.Count = 3;
    Queue.Add(NewSlot);
    TestTrue(TEXT("Identical gifts share a quantity"), Queue.Take(Out) && Out.Count == 4 && Out.Pickup == Goods);
    TestTrue(TEXT("The award uses the pack's item portrait"), FMythicAwardReading(Out).Portrait == FSoftObjectPath(Goods));
    TestTrue(TEXT("A drop is separate"), Queue.Take(Out) && Out.Count == 2 && Out.bDroppedNearby);

    auto *Recipe = NewObject<UConversionRecipe>();
    Recipe->DisplayName = NSLOCTEXT("MythicTests", "GiftSchematic", "Forge Obsidian Blade");
    auto &Product = Recipe->Products.AddDefaulted_GetRef();
    Product.ItemDefinition = Goods;
    FMythicHudNotice Learned;
    Learned.Kind = EMythicNoticeKind::Celebration;
    Learned.Discovery = Recipe;
    const FMythicAwardReading Forged(Learned);
    TestTrue(TEXT("A known output keeps its name and painting"), Forged.Title.EqualTo(Recipe->DisplayName)
        && Forged.Portrait == FSoftObjectPath(Goods));
    Product.Probability = .5f;
    TestTrue(TEXT("Chance products keep the recipe art"), FMythicAwardReading(Learned).Portrait.IsNull());
    Product.Probability = 1.f;
    Recipe->Products.AddDefaulted();
    TestTrue(TEXT("Several possible items keep the recipe art"), FMythicAwardReading(Learned).Portrait.IsNull());
    TestTrue(TEXT("A rune slot uses its own symbol"), Queue.Take(Out)
        && FMythicAwardReading(Out).Mark == EMythicAwardMark::Rune);
    auto *Achievement = NewObject<UMythicAchievementDefinition>();
    NewSlot.Discovery = Achievement;
    Queue.Add(NewSlot);
    TestTrue(TEXT("An unnamed achievement is never blank"), Queue.Take(Out)
        && !FMythicAwardReading(Out).Title.IsEmptyOrWhitespace());
    Queue.Restore(MoveTemp(Out));
    TestTrue(TEXT("A rebuild resumes a paused award"), Queue.Take(Out) && Out.Discovery == Achievement);
    for (int32 i = 1; i <= 96; ++i) {
        NewSlot.Count = i;
        Queue.Add(NewSlot);
    }
    for (int32 i = 1; i <= 96; ++i) {
        if (!TestTrue(TEXT("A long award queue keeps its order"), Queue.Take(Out) && Out.Count == i)) return false;
        if (i == 17 || i == 48) {
            Queue.Restore(MoveTemp(Out));
            TestTrue(TEXT("Resume before the next entry"), Queue.Take(Out) && Out.Count == i);
        }
    }
    return TestFalse(TEXT("The last reward retires"), Queue.Take(Out));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSkyHudTest,
    "Mythic.Arch.UI.SkyReading", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicSkyHudTest::RunTest(const FString &) {
    const auto &Style = FMythicUIStyle::Get();
    TArray<const UMythicHUDLayout *> Layouts;
    GatherAuthoredDefaults(Layouts);
    if (!TestFalse(TEXT("A gameplay HUD is authored"), Layouts.IsEmpty())) return false;
    for (const auto *Layout : Layouts) {
        const auto *Root = CastChecked<UWidgetBlueprintGeneratedClass>(Layout->GetClass())->GetWidgetTreeArchetype();
        const auto *Names = Cast<UMythicNameplateLayer>(Root->FindWidget(TEXT("NameplateLayer")));
        const auto *Signals = Cast<UMythicCombatUtilityOverlay>(Root->FindWidget(TEXT("PartySignals")));
        if (!TestTrue(TEXT("Party cues and nameplates share an authored world layer"),
            Names && Signals && Names->GetParent() && Names->GetParent() == Signals->GetParent())) return false;
        const auto *PlateStyle = Names->GetVisualStyle();
        const auto *Policy = Names->GetNameplatePolicy();
        TestTrue(TEXT("The layer and its policy both resolve designer styles"),
            Policy && Policy->VisualStyle && PlateStyle && !PlateStyle->HasAnyFlags(RF_ClassDefaultObject));
        TestTrue(TEXT("Actions and names have authored renderers"),
            MenuRoute_WidgetClass(Names, TEXT("NameplateWidgetClass")) && MenuRoute_WidgetClass(Names, TEXT("ActionRailWidgetClass")));
        const auto *Sky = Cast<UMythicWorldClockWidget>(Root->FindWidget(TEXT("WorldClock")));
        const auto *Bearing = Cast<UMythicCompassWidget>(Root->FindWidget(TEXT("Compass")));
        if (!TestTrue(TEXT("The HUD binds both instruments"), Sky && Bearing)) return false;
        const auto *Dial = CastChecked<UWidgetBlueprintGeneratedClass>(Sky->GetClass())->GetWidgetTreeArchetype();
        const auto *Strip = CastChecked<UWidgetBlueprintGeneratedClass>(Bearing->GetClass())->GetWidgetTreeArchetype();
        const auto *Mark = MenuRoute_WidgetClass(Bearing, TEXT("MarkClass"));
        TestTrue(TEXT("A place takes the size of its symbol without a stretching panel"),
            Mark && Cast<UImage>(Mark->GetWidgetTreeArchetype()->RootWidget) &&
            Mark->GetWidgetTreeArchetype()->RootWidget->GetFName() == TEXT("Glyph"));
        const auto *Face = Cast<UImage>(Dial->FindWidget(TEXT("Img_Face")));
        const auto *Plate = Cast<UImage>(Strip->FindWidget(TEXT("Plate")));
        const auto *Time = Dial->FindWidget(TEXT("Txt_Time"));
        const auto *Detail = Dial->FindWidget(TEXT("Txt_Phase"));
        if (!TestTrue(TEXT("The sky, clock, calendar and heading are authored together"),
            Face && Plate && Time && Detail)) return false;
        TestTrue(TEXT("Reading down keeps the extra words out of the compass"),
            Time->GetParent() == Detail->GetParent() && Cast<UVerticalBox>(Time->GetParent())
            && Time->GetParent()->GetChildIndex(Time) < Time->GetParent()->GetChildIndex(Detail)
            && Cast<UVerticalBox>(Face->GetParent()) && Face->GetParent()->GetChildIndex(Face) == 0);
        const auto Size = Face->GetBrush().GetImageSize();
        TestTrue(TEXT("A short arc and a separate compass fit the safe width at enlarged scale"),
            Size.Y > 0 && Size.Y < Size.X && Size.X * 2 < Plate->GetBrush().GetImageSize().X
            && Size.X * 2 + Plate->GetBrush().GetImageSize().X < 850.f / 1.25f);
        auto *SkyInk = Cast<UMaterialInterface>(Face->GetBrush().GetResourceObject());
        auto *Thread = Cast<UMaterialInterface>(Plate->GetBrush().GetResourceObject());
        if (!TestTrue(TEXT("Both readings use live materials"), SkyInk && Thread)) return false;
        const auto CheckParameters = [this](UMaterialInterface &Material, std::initializer_list<FName> Inputs) {
            for (FName Name : Inputs) {
                float Value;
                TestTrue(Name.ToString(), !Name.IsNone() && Material.GetScalarParameterValue(Name, Value));
            }
        };
        CheckParameters(*SkyInk, {Style.SkyPitchParameter, Style.SkyMoonParameter, Style.SkySeasonParameter, Style.SkyReadyParameter,
                                  Style.ClothMotionParameter, Style.ClothFocusParameter});
        CheckParameters(*Thread, {Style.CompassYawParameter, Style.CompassArcParameter, Style.CompassLaneParameter,
            Style.ClothMotionParameter, Style.ClothFocusParameter});
        FLinearColor View;
        TestTrue(TEXT("Wind is projected into this player's view"), SkyInk->GetVectorParameterValue(Style.ClothWindViewParameter, View));
#if WITH_EDITOR
        const auto *World = GetDefault<UMythicWorldSimulationSettings>();
        TSet<FName> Weather;
        for (const auto &Node : SkyInk->GetMaterial()->GetExpressions()) {
            const auto *Parameter = Cast<UMaterialExpressionCollectionParameter>(Node.Get());
            if (Parameter && Parameter->Collection && FSoftObjectPath(Parameter->Collection.Get()) == World->WeatherMPC.ToSoftObjectPath()) {
                Weather.Add(Parameter->ParameterName);
            }
        }
        for (const FName Key : {World->WindSpeedName, World->WindTargetName, FName(TEXT("Rain")),
                                 FName(TEXT("Snow")), FName(TEXT("UseClouds")), FName(TEXT("CloudCoverage"))}) {
            TestTrue(Key.ToString(), Weather.Contains(Key));
        }
#endif
    }
    TestEqual(TEXT("Midnight"), UMythicWorldClockWidget::FormatClockTime(0, 0).ToString(), FString(TEXT("00:00")));
    TestEqual(TEXT("Minute before rollover"), UMythicWorldClockWidget::FormatClockTime(23, 59).ToString(), FString(TEXT("23:59")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMeasureTest, "Mythic.Arch.UI.ProgressReadings",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicMeasureTest::RunTest(const FString &) {
    auto *Bar = NewObject<UMythicBarWidget>();
    for (const float Value : {.99998f, 1.f, .00002f, 0.f, .75f, .08f}) {
        Bar->SetPercent(Value);
        TestTrue(TEXT("Reused progress reaches the exact amount, including empty and full"), Bar->GetPercent() == Value);
    }

    TArray<const UMythicBarWidget *> Bars;
    GatherAuthoredDefaults(Bars);
    bool bWork = false;
    bool bExperience = false;
    for (const auto *Default : Bars) {
        const auto *Tree = CastChecked<UWidgetBlueprintGeneratedClass>(Default->GetClass())->GetWidgetTreeArchetype();
        const auto *Fill = Cast<UMythicClothImage>(Tree->FindWidget(TEXT("Fill")));
        const auto *Material = Fill ? Cast<UMaterialInterface>(Fill->GetBrush().GetResourceObject()) : nullptr;
        float Value = 0.f;
        if (!TestTrue(Default->GetName(), Material && Material->GetScalarParameterValue(TEXT("Percent"), Value)
            && Material->GetScalarParameterValue(FMythicUIStyle::Get().ClothMotionParameter, Value)
            && Material->GetScalarParameterValue(FMythicUIStyle::Get().ClothFocusParameter, Value))) return false;
        if (Material->GetScalarParameterValue(TEXT("Working"), Value) && Value > 0.f) bWork = true;
        else bExperience = true;
    }
    return TestTrue(TEXT("An active job and a settled level have distinct fills"), bWork && bExperience);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCombatHudTest,
    "Mythic.Arch.UI.CombatRow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicCombatHudTest::RunTest(const FString &) {
    TArray<const UMythicHUDLayout *> Layouts;
    GatherAuthoredDefaults(Layouts);
    if (!TestFalse(TEXT("A gameplay HUD is authored"), Layouts.IsEmpty())) return false;
    for (const auto *Layout : Layouts) {
        const auto *Tree = CastChecked<UWidgetBlueprintGeneratedClass>(Layout->GetClass())->GetWidgetTreeArchetype();
        const auto *Row = Cast<UHorizontalBox>(Tree->FindWidget(TEXT("CombatRow")));
        if (!TestTrue(TEXT("Two side spaces share the remaining width"), Row && Row->GetChildrenCount() == 3)) return false;
        const auto *Left = CastChecked<UHorizontalBoxSlot>(Row->GetChildAt(0)->Slot);
        const auto *Keys = CastChecked<UHorizontalBoxSlot>(Row->GetChildAt(1)->Slot);
        const auto *Right = CastChecked<UHorizontalBoxSlot>(Row->GetChildAt(2)->Slot);
        TStrongObjectPtr<UMythicAbilityHudWidget> Bar(NewObject<UMythicAbilityHudWidget>(
            GetTransientPackage(), Row->GetChildAt(1)->GetClass()));
        if (!TestTrue(TEXT("The action row binds"), Bar->Initialize() && Bar->PreparedSpace && Bar->AbilityRow)) return false;
        Bar->BuildCells();
        const auto *Fit = Cast<UScaleBox>(Bar->PreparedSpace->GetContent());
        if (!TestTrue(TEXT("Long bindings shrink to the reserved width"), Fit && Fit->GetContent() == Bar->AbilityRow
            && Fit->GetStretch() == EStretch::ScaleToFitX && Fit->GetStretchDirection() == EStretchDirection::DownOnly)) return false;
        // A size box ignores its width if its direct child collapses. Measure both states after layout.
        const auto Rail = Bar->PreparedSpace->TakeWidget();
        const auto Measure = [&](ESlateVisibility State) {
            Bar->AbilityRow->SetVisibility(State);
            Rail->SlatePrepass(1.f);
            return Rail->GetDesiredSize().X;
        };
        const auto Width = Measure(ESlateVisibility::HitTestInvisible);
        TestTrue(TEXT("The action row keeps its place through a fade"),
            Width > 0 && Measure(ESlateVisibility::Collapsed) == Width && Measure(ESlateVisibility::HitTestInvisible) == Width);
        // On the first frame back the previous allocation can still have zero height.
        for (auto *Action : Bar->AbilityRow->GetAllChildren()) Action->SetVisibility(ESlateVisibility::HitTestInvisible);
        Measure(ESlateVisibility::HitTestInvisible);
        const auto Narrow = Bar->AbilityRow->GetDesiredSize().X * .5;
        if (!TestTrue(TEXT("Prepared actions have a width"), Narrow > 0)) return false;
        FArrangedChildren Children(EVisibility::Visible);
        Fit->GetCachedWidget()->ArrangeChildren(FGeometry::MakeRoot(FVector2D(Narrow, 0.), FSlateLayoutTransform()), Children);
        if (!TestEqual(TEXT("The returning row is laid out"), Children.Num(), 1)) return false;
        TestEqual(TEXT("Long bindings shrink with width alone"), Children[0].Geometry.GetAccumulatedLayoutTransform().GetScale(), .5f);
        const auto *Reserve = Row->GetChildAt(0);
        const auto *Health = Tree->FindWidget(TEXT("PlayerStatus"));
        const auto *Track = Health ? Cast<UOverlaySlot>(Health->Slot) : nullptr;
        TestTrue(TEXT("Fading health cannot move the prepared actions"),
            Reserve->GetVisibility() != ESlateVisibility::Collapsed && Row->GetChildAt(2)->GetVisibility() != ESlateVisibility::Collapsed
            && Track && Health->GetParent() == Reserve && Track->GetHorizontalAlignment() == HAlign_Left);
        TestTrue(TEXT("The health track leaves room for the prepared actions"),
            Left->GetSize().SizeRule == ESlateSizeRule::Fill && Left->GetHorizontalAlignment() == HAlign_Fill
            && Right->GetSize().SizeRule == ESlateSizeRule::Fill && Right->GetSize().Value == Left->GetSize().Value);
        TestTrue(TEXT("The actions keep a gap on both sides of centre"),
            Row->GetChildAt(1) == Tree->FindWidget(TEXT("AbilityHUD")) && Keys->GetSize().SizeRule == ESlateSizeRule::Automatic
            && Keys->GetPadding().Left > 0.f && Keys->GetPadding().Left == Keys->GetPadding().Right);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicChapterFeedbackTest,
    "Mythic.Arch.UI.ChapterFeedback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicChapterFeedbackTest::RunTest(const FString &) {
    TArray<const UMythicMenuShell *> Shells;
    GatherAuthoredDefaults(Shells);
    TSet<const UClass *> Seen;
    for (const auto *Shell : Shells) {
        const auto *Class = CastChecked<UWidgetBlueprintGeneratedClass>(Shell->GetClass());
        const auto *Tree = Class->GetWidgetTreeArchetype();
        for (const UWidgetAnimation *Animation : Class->Animations) {
            if (!Animation->GetName().StartsWith(TEXT("IntroAnim"))) continue;
            for (const auto &Binding : Animation->GetBindings()) {
                TestFalse(TEXT("The camera reveals Gear when the player is clear of the equipment"),
                    Binding.bIsRootWidget || Tree->FindWidget(Binding.WidgetName) == Tree->RootWidget);
            }
        }
        const auto *Turn = Cast<UCommonActivatableWidgetSwitcher>(Tree->FindWidget(TEXT("ContentSwitcher")));
        const auto *Duration = FindFProperty<FFloatProperty>(UCommonAnimatedSwitcher::StaticClass(), TEXT("TransitionDuration"));
        // CommonUI divides its duration equally between the outgoing and incoming pages.
        TestTrue(TEXT("The old page gets the full fade before the camera moves"), Turn && Duration
            && Duration->GetPropertyValue_InContainer(Turn) >= 2.f * FMythicUIStyle::Get().RetireSeconds);
        const auto *Slot = FindFProperty<FNameProperty>(Shell->GetClass(), TEXT("PageActionSlot"));
        const auto *Source = FindFProperty<FNameProperty>(Shell->GetClass(), TEXT("PageActionSource"));
        if (!Slot || !Source) return false;
        TArray<const UPrimaryGameLayout *> Layouts;
        GatherAuthoredDefaults(Layouts);
        for (const auto *Layout : Layouts) {
            const auto *Root = CastChecked<UWidgetBlueprintGeneratedClass>(Layout->GetClass())->GetWidgetTreeArchetype();
            const auto *Dock = Cast<USizeBox>(Root->FindWidget(Slot->GetPropertyValue_InContainer(Shell)));
            TestTrue(TEXT("The action row has one free space for the active page"), Dock && !Dock->GetContent());
        }
        TSet<FSoftObjectPath> Icons;
        for (const auto &Page : Shell->GetPages()) {
            if (Page.PageClass && (Page.PageClass->IsChildOf(UMythicCharacterPageWidget::StaticClass())
                || Page.PageClass->IsChildOf(UMythicProficiencyPageWidget::StaticClass()))) {
                const auto *Sheet = CastChecked<UWidgetBlueprintGeneratedClass>(Page.PageClass.Get())->GetWidgetTreeArchetype();
                const auto *Seat = Cast<USizeBox>(Sheet->FindWidget(Source->GetPropertyValue_InContainer(Shell)));
                TestTrue(TEXT("The page lends its controls to the common row"), Seat && Seat->GetContent());
            }
            const auto Emblem = Page.TabIcon.ToSoftObjectPath();
            TestTrue(Page.PageId.ToString() + TEXT(" has its own chapter mark"), !Icons.Contains(Emblem) && Page.TabIcon.LoadSynchronous());
            Icons.Add(Emblem);
            const auto *Tab = Cast<UWidgetBlueprintGeneratedClass>(Shell->GetTabButtonClass(Page).Get());
            if (!TestNotNull(TEXT("Tab design"), Tab)) return false;
            if (Seen.Contains(Tab)) continue;
            TestNotNull(TEXT("The chapter mark sits with the name"), Tab->GetWidgetTreeArchetype()->FindWidget(TEXT("Img_Emblem")));
            Seen.Add(Tab);
            int32 Count = 0;
            Tab->GetWidgetTreeArchetype()->ForEachWidget([this, &Count](UWidget *Widget) {
                if (const auto *Mark = Cast<UMythicButtonFeedback>(Widget)) {
                    ++Count;
                    const auto *Point = Mark->GetBrush().GetResourceObject();
                TestTrue(TEXT("The page mark is a small point"), Point && Point->GetFName() == TEXT("M_UI_SelectionPoint"));
                TestTrue(TEXT("Only the active page carries a mark"), Mark->bSelectionOnly && !Mark->ChoiceLabel.IsNone());
                    TestTrue(TEXT("The shell plays the page sound"), Mark->ActivationSound == EMythicInterfaceSound::Silent);
                }
            });
            TestEqual(TEXT("One response per tab"), Count, 1);
        }
    }
    return TestFalse(TEXT("The menu has tab designs"), Seen.IsEmpty());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicProficiencyReadingsTest,
    "Mythic.Arch.UI.ProficiencyReadings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicProficiencyReadingsTest::RunTest(const FString &) {
    TArray<const UMythicProficiencyPageWidget *> Pages;
    GatherAuthoredDefaults(Pages);
    if (!TestEqual(TEXT("One proficiency page"), Pages.Num(), 1)) return false;
    TArray<const UMythicGrantLine *> Lines;
    GatherAuthoredDefaults(Lines);
    if (!TestFalse(TEXT("A designer has supplied the grant drawing"), Lines.IsEmpty())) return false;
    FProficiencyGrantPreview Unknown;
    Unknown.Kind = URewardBase::StaticClass();
    for (const auto *Line : Lines) {
        TestNotNull(TEXT("New reward types inherit a visible mark"), Line->SymbolFor(Unknown).LoadSynchronous());
        const auto *Layout = CastChecked<UWidgetBlueprintGeneratedClass>(Line->GetClass())->GetWidgetTreeArchetype();
        const auto *Wording = Cast<UCommonTextBlock>(Layout->FindWidget(TEXT("Wording")));
        TestTrue(TEXT("The grant follows the width of the reward"), Wording && Wording->GetAutoWrapText());
    }
    const auto *Page = Pages[0];
    const auto *Tree = CastChecked<UWidgetBlueprintGeneratedClass>(Page->GetClass())->GetWidgetTreeArchetype();
    const auto *Trades = Cast<UListView>(Tree->FindWidget(TEXT("Trades")));
    const auto *Transcript = Cast<UScrollBox>(Tree->FindWidget(TEXT("Transcript")));
    const auto *ScrollStyle = FindFProperty<FStructProperty>(UListView::StaticClass(), TEXT("ScrollBarStyle"));
    if (!TestTrue(TEXT("Both reading lists have a scroll style"), Transcript && Trades && ScrollStyle)) return false;
    const auto &Thumb = ScrollStyle->ContainerPtrToValuePtr<FScrollBarStyle>(Trades)->NormalThumbImage;
    TestTrue(TEXT("Long indices and reward lists share the ink thumb"), Thumb.GetResourceObject()
        && Thumb.GetResourceObject() == Transcript->GetWidgetBarStyle().NormalThumbImage.GetResourceObject());
    const auto *Edges = FindFProperty<FBoolProperty>(UListView::StaticClass(), TEXT("bEnableShadowBrush"));
    const auto &IndexStyle = Trades->GetShadowBrushStyle();
    const auto &NoteStyle = Transcript->GetWidgetStyle();
    TestTrue(TEXT("The index fades partially clipped rows"),
        Edges && Edges->GetPropertyValue_InContainer(Trades)
        && IndexStyle.TopShadowBrush.GetResourceObject() && IndexStyle.BottomShadowBrush.GetResourceObject());
    TestTrue(TEXT("Both ends of a long reading fade"),
        NoteStyle.TopShadowBrush.GetResourceObject() && NoteStyle.BottomShadowBrush.GetResourceObject());
    TestTrue(TEXT("Recycled tracks retain rank and selection"), Trades->GetEntryWidgetClass()
        && Trades->GetEntryWidgetClass()->IsChildOf(UMythicProficiencyEntry::StaticClass()));
    TestNotNull(TEXT("Milestones have a live path"), Cast<UCanvasPanel>(Tree->FindWidget(TEXT("Stops"))));
    const auto HasRoom = [](const UWidgetTree *Widgets, FName Name) {
        const auto *Fit = Cast<UScaleBox>(Widgets->FindWidget(Name));
        const auto *Line = Fit ? Cast<UCanvasPanelSlot>(Fit->Slot) : nullptr;
        return Line && !Line->GetAutoSize() && Line->GetSize().GetMin() > 0.f;
    };
    TestTrue(TEXT("The first title, rank gain and reward have room before layout"), HasRoom(Tree, TEXT("TitleFit"))
        && HasRoom(Tree, TEXT("GainFit")) && HasRoom(Tree, TEXT("InspectedFit")));
    TestTrue(TEXT("The index, level controls and rewards share one view"), !Tree->FindWidget(TEXT("Fall"))
        && !Tree->FindWidget(TEXT("BodySpace")) && Tree->FindWidget(TEXT("RewardIcon")) && Tree->FindWidget(TEXT("RewardLight"))
        && Tree->FindWidget(TEXT("Grants")) && Tree->FindWidget(TEXT("PreviousLeaf"))
        && Tree->FindWidget(TEXT("NextLeaf")) && Tree->FindWidget(TEXT("Folio")));
    const auto *Drawings = FindFProperty<FMapProperty>(Page->GetClass(), TEXT("Drawings"));
    const auto *Button = FindFProperty<FClassProperty>(Page->GetClass(), TEXT("MilestoneClass"));
    if (!Drawings || !Button) return false;
    const auto &Studies = *Drawings->ContainerPtrToValuePtr<TMap<FGameplayTag, FMythicTradeDrawing>>(Page);
    const auto *Seal = Cast<UWidgetBlueprintGeneratedClass>(Button->GetObjectPropertyValue_InContainer(Page));
    TestTrue(TEXT("A reader can focus each seal"), Seal && Seal->IsChildOf(UMythicMilestoneLine::StaticClass())
        && HasRoom(Seal->GetWidgetTreeArchetype(), TEXT("NoteFit"))
        && Seal->GetWidgetTreeArchetype()->FindWidget(TEXT("Threshold"))
        && Seal->GetWidgetTreeArchetype()->FindWidget(TEXT("Numeral"))
        && Seal->GetWidgetTreeArchetype()->FindWidget(TEXT("Annotation"))
        && Tree->FindWidget(TEXT("RewardIcon")) && Tree->FindWidget(TEXT("Emblem")));
    if (!Seal) return false;
    const auto *Face = FindFProperty<FFloatProperty>(Seal, TEXT("MinimumScale"));
    if (!TestTrue(TEXT("Keep long titles in the inspection when labels would be too small"),
        Face && Face->GetPropertyValue_InContainer(Seal->GetDefaultObject()) > 0.f)) return false;
    const auto *Fit = Cast<UScaleBox>(Tree->FindWidget(TEXT("ArtFit")));
    TestTrue(TEXT("The reward symbol yields room to the grants"),
        Fit && Fit->GetContent() == Tree->FindWidget(TEXT("RewardSpan")));
    auto FillLayer = [this](const UWidgetTree &Root, const TCHAR *Name) {
        const auto *Image = Cast<UImage>(Root.FindWidget(FName(Name)));
        const auto *Slot = Image ? Cast<UOverlaySlot>(Image->Slot) : nullptr;
        TestTrue(FString::Printf(TEXT("%s covers its layer"), Name), Slot
            && Slot->GetHorizontalAlignment() == HAlign_Fill && Slot->GetVerticalAlignment() == VAlign_Fill);
    };
    for (const auto *Name : {TEXT("Road"), TEXT("RewardLight")}) FillLayer(*Tree, Name);
    for (const auto *Name : {TEXT("Seal"), TEXT("Annotation")}) FillLayer(*Seal->GetWidgetTreeArchetype(), Name);
    for (const auto *Name : {TEXT("LeafShade"), TEXT("Underleaf"), TEXT("Paper"), TEXT("Landscape"), TEXT("Pennant"),
                             TEXT("WorkingPart"), TEXT("Scrap"), TEXT("ToolStudy")}) {
        TestNull(FString::Printf(TEXT("No scenery or pennant named %s"), Name), Tree->FindWidget(Name));
    }
    const auto *Field = Cast<UOverlay>(Tree->FindWidget(TEXT("Field")));
    const auto *Marks = Tree->FindWidget(TEXT("Stops"));
    const auto *Path = Cast<UMythicRouteInk>(Tree->FindWidget(TEXT("Road")));
    TestTrue(TEXT("Only the live road and the stops occupy the field"), Field && Path && Marks
        && Field->GetChildrenCount() == 2 && Field->GetChildAt(0) == Path && Field->GetChildAt(1) == Marks);
    const auto *Art = Tree->FindWidget(TEXT("ArtFit"));
    const auto *Notes = Tree->FindWidget(TEXT("Reading"));
    TestTrue(TEXT("The reward can breathe independently of its text"),
        Art && Notes && Art->GetParent() == Notes->GetParent());
    const auto *Fallback = FindFProperty<FStructProperty>(Page->GetClass(), TEXT("CommonLand"));
    const auto *Long = FindFProperty<FArrayProperty>(Page->GetClass(), TEXT("LongRoad"));
    const auto *Spacing = FindFProperty<FFloatProperty>(Page->GetClass(), TEXT("StepSpace"));
    const auto *SealGap = FindFProperty<FFloatProperty>(Page->GetClass(), TEXT("SealSpace"));
    const auto *Map = Cast<USizeBox>(Tree->FindWidget(TEXT("MapSize")));
    if (!Fallback || !Long || !Spacing || !SealGap || !Map) return false;
    const auto &Plain = *Fallback->ContainerPtrToValuePtr<FMythicTradeDrawing>(Page);
    const auto &Dense = *Long->ContainerPtrToValuePtr<TArray<FVector2D>>(Page);
    const FVector2D Extent(Map->GetWidthOverride(), Map->GetHeightOverride());
    const float Gap = Spacing->GetPropertyValue_InContainer(Page);
    const float Clear = SealGap->GetPropertyValue_InContainer(Page);
    FProficiencySummary Crowded;
    Crowded.MaxLevel = 1000;
    TestEqual(TEXT("An ordinary road needs no extra space"), FMythicTradeRoad::Spacing(Crowded, Gap, Clear), Gap);
    Crowded.MilestoneCount = Crowded.MaxLevel;
    TestTrue(TEXT("Close seals get room on every bend"), FMythicTradeRoad::Spacing(Crowded, Gap, Clear) == Clear && Clear > Gap);
    const auto *Empty = Tree->FindWidget(TEXT("Empty"));
    TestTrue(TEXT("A pursuit without levels still has an empty state"), Empty && Empty->GetParent() == Tree->FindWidget(TEXT("Leaves")));
    if (!TestTrue(TEXT("An unlisted pursuit has a complete route"),
        Plain.Bends.Num() >= 2 && Dense.Num() >= 2 && Gap > 0 && Extent.GetMin() > 0)) return false;
    const auto &Style = FMythicUIStyle::Get();
    for (const FName Layer : {FName(TEXT("Road")), FName(TEXT("RewardLight"))}) {
        const auto *Image = Cast<UMythicClothImage>(Tree->FindWidget(Layer));
        const auto *Brush = Image ? Cast<UMaterialInterface>(Image->GetBrush().GetResourceObject()) : nullptr;
        float Value = 0.f;
        if (!TestTrue(Layer.ToString(), Brush && Brush->GetScalarParameterValue(Style.ClothMotionParameter, Value)
                && Brush->GetScalarParameterValue(Style.ClothFocusParameter, Value))) continue;
        TArray<FMaterialParameterInfo> TextureInputs;
        TArray<FGuid> Ids;
        Brush->GetAllTextureParameterInfo(TextureInputs, Ids);
        TestTrue(TEXT("Neither effect samples a painting"), TextureInputs.IsEmpty());
        if (Layer != TEXT("Road")) continue;
        for (const auto *Key : {TEXT("Previous"), TEXT("Travelled"), TEXT("ShowHead"), TEXT("Tracing")}) {
            TestTrue(Key, Brush->GetScalarParameterValue(FName(Key), Value));
        }
        FLinearColor Unused;
        TestFalse(TEXT("The material no longer scans the route per pixel"), Brush->GetVectorParameterValue(TEXT("BendA"), Unused));
        TestTrue(TEXT("The stroke has a designer-adjustable width"), Brush->GetScalarParameterValue(TEXT("PenWidth"), Value) && Value > 0.f);
    }
    if (!Path) return false;
    TestFalse(TEXT("One point needs the common route"), Path->CanDraw(MakeArrayView(Plain.Bends).Left(1)));
    TArray<FVector2D> Broken = Plain.Bends;
    Broken[1] = Broken[0];
    TestFalse(TEXT("A collapsed bend needs the common route"), Path->CanDraw(Broken));
    Broken = Plain.Bends;
    Broken[1].X = -1.;
    TestFalse(TEXT("An off-page bend needs the common route"), Path->CanDraw(Broken));
    TestTrue(TEXT("Long courses fit the same brush"), Path->CanDraw(Dense));
    auto CourseCapacity = [&](const TArray<FVector2D> &Bends) {
        if (!TestTrue(TEXT("Each course fits a single ink stroke"), Path->CanDraw(Bends))) return 0;
        FMythicTradeRoad Road;
        Road.Measure(Bends, Extent);
        for (int32 Knot = 0; Knot < Bends.Num(); ++Knot) {
            const float Distance = float(Knot) / (Bends.Num() - 1);
            TestTrue(TEXT("The ink reaches every knot"), FMythicTradeRoad::PointAt(Bends, Distance).Equals(Bends[Knot], UE_KINDA_SMALL_NUMBER));
        }
        const int32 Capacity = Road.Capacity(Gap);
        TArray<FVector2D> Centres;
        for (int32 Index = 0; Index < Capacity; ++Index) {
            const float Distance = Road.AtFraction(float(Index) / (Capacity - 1));
            const FVector2D Place = FMythicTradeRoad::PointAt(Bends, Distance) * Extent;
            TestTrue(TEXT("A level fits inside the live route"), Place.GetMin() >= Gap * .5 && (Extent - Place).GetMin() >= Gap * .5);
            for (const auto &Earlier : Centres) {
                TestTrue(TEXT("Every step has a clear centre even on the inside of the bend"), (Earlier - Place).Size() > Gap * .85);
            }
            Centres.Add(Place);
        }
        return Capacity;
    };
    const int32 Capacity = CourseCapacity(Dense);
    if (!TestTrue(TEXT("See at least ten steps and extend the journey with a longer road"),
        Capacity > CourseCapacity(Plain.Bends) && Capacity >= 10)) return false;
    TestTrue(TEXT("The shared route has room for ten levels"), CourseCapacity(Plain.Bends) >= 10);
    for (const auto &Study : Studies) {
        if (!Study.Value.Bends.IsEmpty()) {
            TestTrue(TEXT("A custom route has room for ten levels"), CourseCapacity(Study.Value.Bends) >= 10);
        }
    }

    for (int32 Max : {1, 2, 10, 17, Capacity, Capacity + 1, 100, 1000}) {
        int32 Seen = 0;
        int32 PageCount = 0;
        while (Seen < Max) {
            const auto Leaf = FMythicProficiencyLeaf::ForLevel(Seen + 1, Max, Capacity);
            if (!TestTrue(TEXT("Pages cover the route once without stranding a stop"),
                Leaf.First == Seen + 1 && Leaf.Count > 0 && Leaf.Count <= Capacity && Leaf.Last() <= Max
                && Leaf.Number == PageCount + 1 && (Max > Capacity || Leaf.Total == 1))) return false;
            for (int32 Level = Leaf.First; Level <= Leaf.Last(); ++Level) {
                const auto Open = FMythicProficiencyLeaf::ForLevel(Level, Max, Capacity);
                TestTrue(TEXT("Open directly at any level"), Leaf.First == Open.First && Open.Contains(Level));
                if (Level < Leaf.Last()) {
                    TestTrue(TEXT("Half a level moves the glint between two real stops"),
                        Leaf.Fraction(Level) < Leaf.Fraction(Level + .5f) && Leaf.Fraction(Level + .5f) < Leaf.Fraction(Level + 1));
                }
            }
            Seen += Leaf.Count;
            ++PageCount;
            if (Seen == Max) TestEqual(TEXT("Last mark closes the final leaf"), PageCount, Leaf.Total);
        }
    }
    const auto *Property = CastFieldChecked<FArrayProperty>(Page->GetClass()->FindPropertyByName(TEXT("Families")));
    TSet<FGameplayTag> Placed;
    for (const auto &Group : *Property->ContainerPtrToValuePtr<TArray<FMythicProficiencyFamily>>(Page)) {
        TestTrue(TEXT("Groups have a heading and tracks"), !Group.Label.IsEmpty() && !Group.Tracks.IsEmpty());
        for (const auto Tag : Group.Tracks) {
            TestTrue(Tag.ToString(), Tag.IsValid() && !Placed.Contains(Tag));
            Placed.Add(Tag);
        }
    }

    const auto *Kit = UMythicUIKit::Get();
    if (!TestNotNull(TEXT("The proficiency book has an interface kit"), Kit)) return false;
    TArray<FAssetData> Tracks;
    FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get()
        .GetAssetsByPath(TEXT("/Game/Mythic/Proficiencies"), Tracks, true);
    auto *Roster = NewObject<UProficiencyComponent>();
    for (const auto &Asset : Tracks) {
        auto *Track = Cast<UProficiencyDefinition>(Asset.GetAsset());
        if (!Track) continue;
        TestTrue(Asset.AssetName.ToString(), !Track->Description.IsEmpty() && Track->HasOrderedMilestones());
        const int32 Index = Roster->Proficiencies.AddDefaulted();
        auto &Trade = Roster->Proficiencies[Index];
        Trade.Definition = Track;
        Trade.GenerateTrack();
        if (!TestEqual(Asset.AssetName.ToString(), Trade.Track.Num(), Track->MaxLevel)) continue;
        for (int32 Level = 1; Level < Track->MaxLevel; ++Level) {
            Trade.SavedXP = UProficiencyDefinition::CalcCumulativeXPForLevel(Level, Track);
            const auto Reading = Roster->GetStanding(Index);
            const auto &Grants = Trade.Track[Level].Rewards;
            const FString At = FString::Printf(TEXT("%s after level %d"), *Asset.AssetName.ToString(), Level);
            TestEqual(At, Reading.Level, Level);
            TestEqual(At, Reading.MaxLevel, Track->MaxLevel);
            if (!TestFalse(At, Grants.IsEmpty()) || !TestNotNull(At, Grants.Last())) continue;
            TestFalse(At, Reading.NextLevelGain.IsEmpty());
            TestEqual(At, Reading.NextLevelGain.ToString(), Grants.Last()->GetPreviewText().ToString());
        }
        Trade.SavedXP = UProficiencyDefinition::CalcCumulativeXPForLevel(Track->MaxLevel, Track);
        const auto Last = Roster->GetSummary(Index);
        TestTrue(TEXT("Mastery has no further promise"), Last.bMastered && Last.ProgressFraction == 1.f && Last.NextLevelGain.IsEmpty());
        TArray<FProficiencyMilestonePreview> Visible;
        int32 Named = 0;
        for (int32 First = 1; First <= Track->MaxLevel; First += Capacity) {
            Roster->ReadLevels(Index, First, Capacity, Last.CurrentXP, Visible);
            TestEqual(TEXT("Every level gets one stop"), Visible.Num(), FMath::Min(Capacity, Track->MaxLevel - First + 1));
            for (const auto &Step : Visible) {
                const auto &Compiled = Trade.Track[Step.Level - 1];
                TestTrue(TEXT("The seal uses the name on the server"), Compiled.Name.EqualTo(Step.Name));
                if (Step.Level > 1 && !Step.RegularGain.IsEmpty()) {
                    FProficiencyAward Award;
                    Award.Level = Step.Level;
                    Award.Count = 1;
                    FText Title;
                    TSoftObjectPtr<UTexture2D> Emblem;
                    const auto Grant = UProficiencyComponent::ReadAward(*Track, Award, Title, Emblem);
                    TestTrue(TEXT("The gain carries the same stat in the book and in play"),
                             Step.GainStat.IsValid() && Grant.Stat == Step.GainStat && Grant.Description.EqualTo(Step.RegularGain));
                    const auto *Mark = Kit->StatMarks.Find(Step.GainStat);
                    TestTrue(Step.GainStat.ToString(), Mark && Mark->GetResourceObject());
                }
                if (Step.bMilestone) ++Named;
                int32 Grants = 0;
                for (int32 Slot = 0; Slot + 1 < Compiled.Rewards.Num(); ++Slot) {
                    const auto *Reward = Compiled.Rewards[Slot];
                    const FText Line = Reward->GetPreviewText();
                    if (!TestFalse(TEXT("Each reward has a player reading"), Line.IsEmpty())) continue;
                    if (!TestTrue(TEXT("Each grant keeps its place"), Step.Grants.IsValidIndex(Grants))) return false;
                    const auto &Grant = Step.Grants[Grants];
                    TestTrue(TEXT("Use the actual grant and its own illustration"),
                        Grant.Description.EqualTo(Line) && Grant.Icon == Reward->GetPreviewIcon() && Grant.Kind.Get() == Reward->GetClass());
                    for (const auto *Row : Lines) {
                        const auto Drawing = Row->SymbolFor(Grant);
                        TestTrue(TEXT("Preserve authored artwork and give other grants a symbol"),
                            !Drawing.IsNull() && (Grant.Icon.IsNull() || Drawing == Grant.Icon));
                    }
                    ++Grants;
                }
                TestEqual(TEXT("Every special grant is present"), Step.Grants.Num(), Grants);
            }
        }
        TestEqual(TEXT("The map and the full report count the same marks"), Named, Last.Milestones.Num());
        int32 Previous = 0;
        for (const auto &Mark : Last.Milestones) {
            TestEqual(TEXT("A mastered trade owes no XP to any title"), Mark.RemainingXP, 0.);
            if (Mark.Level > 1 && Trade.Track.IsValidIndex(Mark.Level - 1)) {
                const auto &Granted = Trade.Track[Mark.Level - 1].Rewards;
                if (!Granted.IsEmpty() && Granted.Last()) {
                    TestEqual(TEXT("Each title also explains the ordinary gain"), Mark.RegularGain.ToString(),
                        Granted.Last()->GetPreviewText().ToString());
                }
            }
            TestTrue(Mark.Name.ToString(), Mark.Level > Previous && Mark.Level <= Last.MaxLevel);
            Previous = Mark.Level;
        }
    }
    if (!TestFalse(TEXT("The proficiency roster exists"), Roster->Proficiencies.IsEmpty())) return false;

    auto &Changed = Roster->Proficiencies[0];
    auto *Edited = DuplicateObject<UProficiencyDefinition>(Changed.Definition.Get(), Roster);
    Changed.Definition = Edited;
    Edited->GrowthRate = 1.f;
    Edited->MaxLevel = 1;
    Edited->AttributeGoals.SetNum(1);
    Edited->KeyMilestones.Reset();
    Changed.GenerateTrack();
    TestTrue(TEXT("A single level can be mastered without special rewards"),
        Changed.Track.Num() == 1 && Roster->GetStanding(0).bMastered && Roster->GetSummary(0).Milestones.IsEmpty());
    auto &First = Edited->KeyMilestones.AddDefaulted_GetRef();
    First.Name = Edited->Name;
    First.Level = 1;
    TestTrue(TEXT("A title may name the starting level"), Edited->HasOrderedMilestones());
    First.Rewards.Add(Changed.Track[0].Rewards.Last());
    TestFalse(TEXT("Do not promise an extra grant at the starting level"), Edited->HasOrderedMilestones());
    First.Rewards.Reset();

    Edited->MaxLevel = 37;
    auto &Moved = Edited->KeyMilestones.AddDefaulted_GetRef();
    Moved.Level = 13;
    Moved.Name = Edited->Name;
    for (const auto &Other : Roster->Proficiencies) {
        if (Other.Definition == Edited) continue;
        for (const auto &Key : Other.Definition->KeyMilestones) {
            if (!Key.Rewards.IsEmpty()) {
                Moved.Rewards.Append(Key.Rewards);
                break;
            }
        }
    }
    const int32 Extra = Moved.Rewards.Num();
    Changed.SavedXP = UProficiencyDefinition::CalcCumulativeXPForLevel(Moved.Level - 1, Edited);
    Changed.GenerateTrack();
    TArray<FProficiencyMilestonePreview> Slice;
    Roster->ReadLevels(0, Moved.Level, 1, Changed.SavedXP, Slice);
    if (!TestTrue(TEXT("An explicit mark and its reading move together"),
        Changed.Track.IsValidIndex(Moved.Level - 1) && Slice.Num() == 1)) return false;
    TestTrue(TEXT("Repeated titles do not join or lose grants"),
        Slice[0].Name.EqualTo(Moved.Name) && Slice[0].Level == Moved.Level && Slice[0].Grants.Num() == Extra
        && Changed.Track[Moved.Level - 1].Rewards.Num() == Extra + 1 && Slice[0].RemainingXP > 0);
    Moved.Level = 1;
    TestFalse(TEXT("Two marks cannot occupy one stop"), Edited->HasOrderedMilestones());

    Edited->KeyMilestones.Reset();
    Edited->KeyMilestones.SetNum(Edited->MaxLevel / 2 + 1);
    TestTrue(TEXT("Automatic marks spread the remainder across the road"),
        Edited->HasOrderedMilestones() && Edited->GetMilestoneLevel(0) == 2
        && Edited->GetMilestoneLevel(Edited->KeyMilestones.Num() - 1) == Edited->MaxLevel);
    Edited->MaxLevel = Crowded.MaxLevel;
    Edited->KeyMilestones.SetNum(Edited->MaxLevel);
    for (auto &Mark : Edited->KeyMilestones) Mark.Name = Edited->Name;
    Changed.GenerateTrack();
    Roster->ReadLevels(0, Edited->MaxLevel, Capacity, Changed.SavedXP, Slice);
    TestTrue(TEXT("The last grant remains available without reading the earlier leaves"),
        Changed.Track.Num() == Edited->MaxLevel && Slice.Num() == 1 && Slice[0].Level == Edited->MaxLevel
        && Slice[0].bMilestone && Roster->GetStanding(0).MilestoneCount == Edited->MaxLevel);
    const int32 Middle = Edited->MaxLevel / 2;
    TestTrue(TEXT("Look up only the marks that fit on the page or the notice"),
        Edited->FirstMarkAt(Middle) == Middle - 1 && Edited->FirstMarkAt(Edited->MaxLevel + 1) == Edited->KeyMilestones.Num());
    FMythicHudNotice Late;
    Late.Kind = EMythicNoticeKind::Celebration;
    Late.Proficiency = Edited;
    Late.Award.Level = Edited->MaxLevel;
    TestTrue(TEXT("The last title has an independent reading"), FMythicAwardReading(Late).Detail.EqualTo(Edited->Name));
    Edited->GrowthRate = 2.f;
    TestFalse(TEXT("An overflowing XP curve is caught during authoring"), Edited->HasReachableMastery());

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSpeakerReadingsTest,
    "Mythic.Arch.UI.SpeakerReadings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicSpeakerReadingsTest::RunTest(const FString &) {
    auto TreeFor = [this]<typename T>() -> const UWidgetTree * {
        TArray<const T *> Defaults;
        GatherAuthoredDefaults(Defaults);
        if (!TestEqual(T::StaticClass()->GetName(), Defaults.Num(), 1)) return nullptr;
        if constexpr (std::is_same_v<T, UMythicReplyRow>) {
            TestTrue(TEXT("The whole answer accepts the pointer"), Defaults[0]->GetVisibility() == ESlateVisibility::Visible);
        }
        if constexpr (std::is_base_of_v<UMythicSpeakerPage, T>) {
            const auto *Page = Defaults[0];
            const auto *Bar = FindFProperty<FBoolProperty>(Page->GetClass(), TEXT("bIsBackActionDisplayedInActionBar"));
            TestTrue(TEXT("Back belongs to the shared action bar"), IsAuthoredBackHandler(Page)
                && Bar && Bar->GetPropertyValue_InContainer(Page));
        }
        return CastChecked<UWidgetBlueprintGeneratedClass>(Defaults[0]->GetClass())->GetWidgetTreeArchetype();
    };
    const auto *Layout = TreeFor.operator()<UPrimaryGameLayout>();
    const auto *Bar = Layout ? Cast<UScaleBox>(Layout->FindWidget(TEXT("ActionFit"))) : nullptr;
    // The empty bar reports zero height immediately before the first action arrives.
    TestTrue(TEXT("Action hints shrink only for the available width"),
        Bar && Bar->GetStretch() == EStretch::ScaleToFitX && Bar->GetStretchDirection() == EStretchDirection::DownOnly);
    const auto *Talk = TreeFor.operator()<UMythicDialoguePanel>();
    const auto *Look = TreeFor.operator()<UMythicEntityInspectPage>();
    const auto *Reply = TreeFor.operator()<UMythicReplyRow>();
    if (!Talk || !Look || !Reply) return false;
    const auto Frame = [this](const UWidgetTree *Tree) {
        const auto *Wash = Cast<UMythicMenuFrame>(Tree->FindWidget(TEXT("PlayerBackdrop")));
        TestTrue(TEXT("A full-width shade behind a side reading"), Wash && Wash->bExtendBackdrop);
            const auto *Box = Cast<USizeBox>(Tree->FindWidget(TEXT("Conversation")));
        const auto *Side = Box ? Cast<UHorizontalBoxSlot>(Box->Slot) : nullptr;
        TestTrue(TEXT("Keep a stable name beside the speaker"), Side && Side->GetHorizontalAlignment() == HAlign_Right
            && Side->GetVerticalAlignment() == VAlign_Fill);
    };
    Frame(Talk);
    Frame(Look);
    const auto *Reading = Cast<USizeBox>(Talk->FindWidget(TEXT("ReadLimit")));
    TestTrue(TEXT("Reserve space for an answer and its reason before the choices"), Reading
        && Reading->IsMinDesiredHeightOverride() && Reading->GetMinDesiredHeight() > 0.f
        && Reading->IsMaxDesiredHeightOverride() && Reading->GetMinDesiredHeight() < Reading->GetMaxDesiredHeight());
    TestNull(TEXT("No technical instruction in an empty dossier"), Look->FindWidget(TEXT("PrivacyHint")));
    for (const TCHAR *Kind : {TEXT("Traits"), TEXT("History"), TEXT("Connections"), TEXT("Likes"), TEXT("Dislikes")}) {
        const auto *Facts = Cast<UCommonTextBlock>(Look->FindWidget(FName(FString(Kind) + TEXT("Text"))));
        const auto *Heading = Cast<UCommonTextBlock>(Look->FindWidget(FName(FString(Kind) + TEXT("Heading"))));
        TestTrue(FString(Kind) + TEXT(" leaves with its heading"), Facts && Heading && Facts->GetParent() == Heading->GetParent());
    }
    const auto *Response = Reply->FindWidget(TEXT("Response"));
    const auto *Area = Response ? Cast<UOverlaySlot>(Response->Slot) : nullptr;
    TestTrue(TEXT("The answer uses its full line before wrapping"), Area && Area->GetHorizontalAlignment() == HAlign_Fill);
    TestNotNull(TEXT("A paid answer uses the same coin as Trade"), Cast<UMythicGoldAmount>(Reply->FindWidget(TEXT("Cost"))));
    TestNotNull(TEXT("A group can have breathing room without a rule"), Reply->FindWidget(TEXT("Breath")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTaskReadingsTest,
    "Mythic.Arch.UI.TaskReadings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicTaskReadingsTest::RunTest(const FString &) {
    const auto *Kit = UMythicUIKit::Get();
    const auto *Shade = Kit ? Kit->Find(TEXT("Ground.Shade")) : nullptr;
    if (!TestNotNull(TEXT("Soft local contrast"), Shade)) return false;
    const auto *Ground = Shade->Normal.LoadSynchronous();
    auto Readings = [this, Ground]<typename T>() -> const UWidgetTree * {
        TArray<const T *> Defaults;
        GatherAuthoredDefaults(Defaults);
        if (!TestEqual(T::StaticClass()->GetName(), Defaults.Num(), 1)) return nullptr;
        const auto *Tree = CastChecked<UWidgetBlueprintGeneratedClass>(Defaults[0]->GetClass())->GetWidgetTreeArchetype();
        const auto *Image = Tree ? Cast<UImage>(Tree->FindWidget(TEXT("ReadingShade"))) : nullptr;
        TestTrue(TEXT("The words keep their own shade over pale skies"),
            Image && Ground && Image->GetBrush().GetResourceObject() == Ground);
        return Tree;
    };
    auto Wraps = [](const UWidgetTree *Tree, FName Name) {
        const auto *Label = Cast<UCommonTextBlock>(Tree->FindWidget(Name));
        return Label && !Label->GetAutoWrapText() && Label->GetWrapTextAt() > 0;
    };
    auto *First = NewObject<UItemDefinition>();
    auto *Other = NewObject<UItemDefinition>();
    First->Name = Other->Name = FText::FromString(TEXT("Stone"));
    const auto Pickup = FMythicHudNotice::ForPickup(*First, 2, false);
    const auto Second = FMythicHudNotice::ForPickup(*Other, 3, false);
    TestFalse(TEXT("A shared display name does not merge different items"), FMythicHudNoticeRules::CanMerge(Pickup, Second));
    const auto Gold = FMythicHudNotice::ForPickup(*First, 9, true);
    TestTrue(TEXT("The coin amount has no second painting or name"), Gold.Gold == 9 && !Gold.Pickup && Gold.Text.IsEmpty());

    FMythicFeedEntry Row;
    Row.Update(Pickup, 0., false);
    First->Name = FText::FromString(TEXT("Piedra"));
    const auto Repeated = FMythicHudNotice::ForPickup(*First, 5, false);
    Row.Update(Repeated, 1., FMythicHudNoticeRules::CanMerge(Pickup, Repeated));
    TestTrue(TEXT("A translated pickup keeps the stack and painting"),
        Row.Notice.Count == 7 && Row.Notice.Pickup == First && Row.Notice.Text.EqualTo(First->Name));

    FMythicHudNotice Pulse;
    Pulse.Kind = EMythicNoticeKind::Warning;
    Pulse.StackKey = TEXT("Dehydrated");
    Row.Update(Pulse, 0., false);
    const double Initial = Row.ExpiresAt;
    Row.Update(Pulse, 1., FMythicHudNoticeRules::CanMerge(Row.Notice, Pulse));
    TestTrue(TEXT("Repeated warnings renew one state"), Row.ExpiresAt > Initial && Row.Notice.Count == 1);
    Pulse.bTerminal = true;
    Row.Update(Pulse, 2., FMythicHudNoticeRules::CanMerge(Row.Notice, Pulse));
    TestTrue(TEXT("Recovery replaces onset"), Row.Notice.bTerminal && Row.Notice.Count == 1);
    Pulse = FMythicHudNotice();
    Pulse.StackKey = TEXT("Wood");
    Pulse.Count = 7;
    Row.Update(Pulse, 3., false);
    Row.Update(Pulse, 4., FMythicHudNoticeRules::CanMerge(Row.Notice, Pulse));
    TestEqual(TEXT("Picked up goods combine"), Row.Notice.Count, 14);
    Pulse.StackKey = TEXT("Currency.Gold");
    Pulse.Gold = Pulse.Count;
    Row.Update(Pulse, 5., FMythicHudNoticeRules::CanMerge(Row.Notice, Pulse));
    Row.Update(Pulse, 6., FMythicHudNoticeRules::CanMerge(Row.Notice, Pulse));
    TestEqual(TEXT("The purse change combines amounts"), Row.Notice.Gold, 14);

    const auto *Feed = Readings.operator()<UMythicHudFeedLine>();
    TestTrue(TEXT("A receipt reuses the palette mark"), Feed && Cast<UMythicSignalSample>(Feed->FindWidget(TEXT("ItemMark"))));
    TestTrue(TEXT("A short report cannot shrink the next one's line length"), Feed && Wraps(Feed, TEXT("Message")));
    const auto *Tasks = Readings.operator()<UMythicObjectiveTrackerWidget>();
    const auto *List = Tasks ? Cast<UVerticalBox>(Tasks->FindWidget(TEXT("ObjectiveList"))) : nullptr;
    if (!TestTrue(TEXT("Concurrent tasks can occupy separate rows"), List && List->GetChildrenCount() > 1)) return false;
    TestTrue(TEXT("Long quest names have a reading width"), Wraps(Tasks, TEXT("Txt_Title")));
    for (int32 Index = 0; Index < List->GetChildrenCount(); ++Index) {
        const FName Name(*FString::Printf(TEXT("Txt_Line_%d"), Index));
        const auto *Instruction = Cast<UCommonTextBlock>(Tasks->FindWidget(Name));
        const auto *Limit = Instruction ? Cast<USizeBox>(Instruction->GetParent()) : nullptr;
        TestTrue(TEXT("Long instructions stay short on the HUD"), Wraps(Tasks, Name)
            && Limit && Limit->GetMaxDesiredHeight() > 0 && Limit->GetMaxDesiredHeight() <= 72.f
            && Instruction->GetTextOverflowPolicy() == ETextOverflowPolicy::MultilineEllipsis);
        TestNotNull(TEXT("Progress has a separate place"),
            Cast<UCommonTextBlock>(Tasks->FindWidget(*FString::Printf(TEXT("Txt_Count_%d"), Index))));
        const auto *Done = Cast<UImage>(Tasks->FindWidget(*FString::Printf(TEXT("Img_Done_%d"), Index)));
        if (TestNotNull(TEXT("Each task has a completion mark"), Done)) {
            const FBox2f Region = Done->GetBrush().GetUVRegion();
            TestTrue(TEXT("The completed task uses a single mark from the atlas"),
                Done->GetBrush().GetResourceObject() && Region.bIsValid && Region.GetArea() > 0.f);
        }
        TestNull(TEXT("The instruction stays readable"), Tasks->FindWidget(*FString::Printf(TEXT("Img_Strike_%d"), Index)));
    }

    FMythicTrackedObjective Free, Older, Recent, Done;
    Older.LastChange = 1;
    Recent.LastChange = 2;
    Done.LastChange = 3;
    Done.Notice.bTerminal = true;
    TestTrue(TEXT("Use empty space, then completed work and finally the oldest active task"),
        Free.ReuseBefore(Done) && Done.ReuseBefore(Older) && Older.ReuseBefore(Recent)
        && !Older.ReuseBefore(Done) && !Recent.ReuseBefore(Free));
    Older.bFollowed = true;
    TestTrue(TEXT("A burst of changes cannot push aside the chosen task"),
        Recent.ReuseBefore(Older) && !Older.ReuseBefore(Recent));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMenuLayersTest,
    "Mythic.Arch.UI.MenuLayers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicMenuLayersTest::RunTest(const FString &) {
    const auto Check = [this]<typename T>(bool bBackdrop, bool bOwnFooter) {
        TArray<const T *> Defaults;
        GatherAuthoredDefaults(Defaults);
        if (!TestFalse(T::StaticClass()->GetName(), Defaults.IsEmpty())) return;
        for (const UCommonActivatableWidget *Screen : Defaults) {
            const FString Name = Screen->GetClass()->GetName();
            const auto *Widget = CastChecked<UWidgetBlueprintGeneratedClass>(Screen->GetClass());
            const auto *Tree = Widget->GetWidgetTreeArchetype();
            if (!TestNotNull(Name, Tree)) continue;
            if (bBackdrop) {
                const auto *Frame = Cast<UMythicMenuFrame>(Tree->FindWidget(TEXT("PlayerBackdrop")));
                TestTrue(Name + TEXT(" extends the blur beyond the controls"), Frame && Frame->bExtendBackdrop && Frame->GetContent());
            }
            if (Screen->IsA<UMythicEscapeMenuWidget>() || Screen->IsA<UMythicPartyScreen>()
                || Screen->IsA<UMythicConfirmPromptWidget>()) {
                const auto *Wash = Cast<UMythicMenuFrame>(Tree->FindWidget(TEXT("MenuWash")));
                TestTrue(Name + TEXT(" shades the screen edge while the commands stay put"),
                         Wash && Wash->bExtendBackdrop && Wash->bAnchorLeft && Wash->GetContent());
                const auto *Shade = Wash ? Cast<UImage>(Wash->GetContent()) : nullptr;
                const auto *Column = Cast<USizeBox>(Tree->FindWidget(
                    Screen->IsA<UMythicConfirmPromptWidget>() ? TEXT("PromptWidth") : TEXT("MenuWidth")));
                TestTrue(Name + TEXT(" lets the commands determine the width of the shade"),
                         Shade && Column && Shade->GetRenderTransform().Scale.X > 0.f
                         && Shade->GetBrush().GetImageSize().X <= Column->GetWidthOverride());
            }
            if (!bOwnFooter) continue;
            TestTrue(Name + TEXT(" handles Back locally"), IsAuthoredBackHandler(Screen));
            TestNotNull(Name + TEXT("Choose"), Cast<UCommonActionWidget>(Tree->FindWidget(TEXT("ChooseSymbol"))));
            if (!Screen->IsA<UMythicTitleScreen>()) {
                TestNotNull(Name + TEXT("Back"), Cast<UCommonActionWidget>(Tree->FindWidget(TEXT("DismissSymbol"))));
            }
            // CommonUI can advertise the same Back binding through either property.
            for (const auto *Flag : {TEXT("bDisplayInActionBar"), TEXT("bIsBackActionDisplayedInActionBar")}) {
                auto *Property = FindFProperty<FBoolProperty>(Screen->GetClass(), Flag);
                TestTrue(Name + Flag, Property && !Property->GetPropertyValue_InContainer(Screen));
            }
        }
    };
    Check.operator()<UMythicTitleScreen>(false, true);
    Check.operator()<UMythicEscapeMenuWidget>(true, true);
    Check.operator()<UMythicConfirmPromptWidget>(true, true);
    Check.operator()<UMythicSettingsScreenBase>(true, false);
    Check.operator()<UMythicPartyScreen>(true, false);
    Check.operator()<UMythicAbilityPickerWidget>(true, false);
    Check.operator()<UMythicRunePickerWidget>(true, false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSharedItemSurfacesTest,
    "Mythic.Arch.UI.SharedItemSurfaces", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicSharedItemSurfacesTest::RunTest(const FString &) {
    const auto *Kit = UMythicUIKit::Get();
    if (!TestNotNull(TEXT("shared interface catalogue"), Kit)) return false;
    for (const auto &[Kind, Label] : Kit->ItemKinds) {
        TestTrue(Kind.ToString(), Kind.IsValid() && !Label.IsEmptyOrWhitespace()
            && (Label.IsFromStringTable() || Label.ShouldGatherForLocalization()));
    }
    TestTrue(TEXT("Ore has its own localised noun"), Kit->ItemKinds.Contains(ITEMIZATION_TYPE_MINING_ORE));
    const auto *Material = Kit->ItemKinds.Find(ITEMIZATION_TYPE_MINING);
    const auto *Stone = Kit->ItemKinds.Find(ITEMIZATION_TYPE_MINING_GEM);
    const auto *Gem = Kit->ItemKinds.Find(ITEMIZATION_GEM);
    TestTrue(TEXT("Mined Obsidian and a socketable gem have distinct item types"),
        Material && Gem && !Gem->EqualTo(Stone ? *Stone : *Material));
    for (const FGameplayTag &Kind : {ITEMIZATION_GEM_RUBY.GetTag(), ITEMIZATION_GEM_SAPPHIRE.GetTag(), ITEMIZATION_GEM_OBSIDIAN.GetTag(),
            ITEMIZATION_GEM_MONKEYS_PAW.GetTag(), ITEMIZATION_GEM_DRAGONFIRE.GetTag(), ITEMIZATION_GEM_STARPIECE.GetTag()}) {
        const auto *Mark = Kit->SocketMark(Kind);
        TestTrue(Kind.ToString(), Mark && Mark->Family.ShouldGatherForLocalization()
            && Mark->Portrait.GetResourceObject() && Gem && !Mark->Family.EqualTo(*Gem));
    }
    TestTrue(TEXT("An absent requirement stays invisible"), Kit->ItemLabel({}).IsEmpty());
    const auto *Pocket = Kit->Find(TEXT("Cell.Pocket"));
    const auto *Card = Kit->Find(TEXT("Item.Hide"));
    if (!TestNotNull(TEXT("connected slots"), Pocket) || !TestNotNull(TEXT("item surface"), Card)) return false;
    for (const auto &Entry : Kit->Components) {
        TestFalse(Entry.Id.ToString(), Entry.Id.ToString().StartsWith(TEXT("Plate.Slot")));
    }
    for (const auto &Art : Kit->ItemPortraits) {
        TestNotNull(Art.Key.ToString(), Art.Value.GetResourceObject());
        const FBox2f Region = Art.Value.GetUVRegion();
        TestTrue(Art.Key.ToString(), Region.bIsValid && Region.GetArea() > 0.f);
    }
    TestFalse(TEXT("the inventory has item-specific paintings"), Kit->ItemPortraits.IsEmpty());
    auto TreeFor = [this]<class T>() -> const UWidgetTree * {
        TArray<const T *> Screens;
        GatherAuthoredDefaults(Screens);
        if (!TestEqual(T::StaticClass()->GetName(), Screens.Num(), 1)) return nullptr;
        const auto *BP = CastChecked<UWidgetBlueprintGeneratedClass>(Screens[0]->GetClass());
        const auto *Tree = BP->GetWidgetTreeArchetype();
        for (const UWidgetAnimation *Animation : BP->Animations) {
            for (const FWidgetAnimationBinding &Binding : Animation->GetBindings()) {
                if (!Binding.bIsRootWidget && !Binding.WidgetName.IsNone()) {
                    TestNotNull(Animation->GetName() + TEXT(" animates ") + Binding.WidgetName.ToString(),
                        Tree->FindWidget(Binding.WidgetName));
                }
            }
        }
        return Tree;
    };
    auto CheckImage = [this](const UWidgetTree *Tree, FName Part, UMaterialInterface *Material) {
        auto *Image = Cast<UImage>(Tree->FindWidget(Part));
        if (TestNotNull(Part.ToString(), Image) && TestNotNull(Part.ToString(), Material)) {
            TestTrue(Part.ToString(), Image->GetBrush().GetResourceObject() == Material);
        }
    };
    const auto *Tile = TreeFor.operator()<UMythicInventoryCell>();
    if (!Tile) return false;
    CheckImage(Tile, TEXT("Pocket"), Pocket->Normal.LoadSynchronous());
    CheckImage(Tile, TEXT("SelectionMark"), Pocket->Selected.LoadSynchronous());
    const auto *Stamp = Cast<UMythicClothImage>(Tile->FindWidget(TEXT("SelectionMark")));
    TestTrue(TEXT("The pressed stamp accepts the player's contrast preference"), Stamp && Stamp->bUsesFocusDye);
    TestNull(TEXT("The stamp stays inside the cell"), Tile->FindWidget(TEXT("RibbonTail")));
    TestNotNull(TEXT("rarity is counted along the bottom"), Cast<UHorizontalBox>(Tile->FindWidget(TEXT("TierMarks"))));

    const auto *Details = TreeFor.operator()<UMythicItemDetailsWidget>();
    if (!Details) return false;
    const auto *Header = TreeFor.operator()<UMythicItemIdentity>();
    if (!Header) return false;
    for (const auto *Name : {TEXT("LocationLabel"), TEXT("ItemTitle"), TEXT("Tier")}) {
        const auto *Label = Cast<UCommonTextBlock>(Header->FindWidget(Name));
        TestTrue(FString::Printf(TEXT("%s wraps before paired rows are measured"), Name), Label && !Label->GetAutoWrapText());
    }
    for (const auto *Name : {TEXT("PortraitBox"), TEXT("Tier"), TEXT("JunkMark"), TEXT("ItemLevel")}) {
        const auto *Part = Header->FindWidget(Name);
        TestTrue(FString::Printf(TEXT("%s shares the measured header width"), Name), Part && Cast<UHorizontalBoxSlot>(Part->Slot));
    }
    const auto *Source = Header->FindWidget(TEXT("LocationLabel"));
    const auto *Level = Header->FindWidget(TEXT("ItemLevel"));
    const auto *Tier = Header->FindWidget(TEXT("Tier"));
    TestTrue(TEXT("The level shares the source line and leaves the full width to the item type"),
        Source && Level && Tier && Source->GetParent() == Level->GetParent() && Tier->GetParent() != Level->GetParent());
    CheckImage(Details, TEXT("ReadGround"), Card->Normal.LoadSynchronous());
    CheckImage(Details, TEXT("EquippedGround"), Card->Normal.LoadSynchronous());
    TestNotNull(TEXT("both columns scroll together"), Cast<UScrollBox>(Details->FindWidget(TEXT("DetailsScrollBox"))));
    for (const FName Part : {FName(TEXT("SelectedCondition")), FName(TEXT("EquippedCondition"))}) {
        TestNotNull(Part.ToString(), Cast<UMythicItemCondition>(Details->FindWidget(Part)));
    }
    for (const FName Part : {FName(TEXT("SocketRow")), FName(TEXT("WornSocketRow"))}) {
        TestNotNull(Part.ToString(), Cast<UMythicSocketRowWidget>(Details->FindWidget(Part)));
    }
    for (const auto *Name : {TEXT("SelectedColumn"), TEXT("EquippedColumn")}) {
        const auto *Column = Details->FindWidget(Name);
        const auto *Cell = Column ? Cast<UHorizontalBoxSlot>(Column->Slot) : nullptr;
        TestTrue(FString::Printf(TEXT("%s ends at its own cost"), Name), Cell && Cell->GetVerticalAlignment() == VAlign_Top);
    }
    for (const auto *Name : {TEXT("PropertyRows"), TEXT("GemRows"), TEXT("EquippedPropertyRows"), TEXT("EquippedGemRows")}) {
        const auto *Grid = Cast<UGridPanel>(Details->FindWidget(Name));
        const auto *Column = Details->FindWidget(FCString::Strncmp(Name, TEXT("Equipped"), 8) == 0
            ? TEXT("EquippedColumn") : TEXT("SelectedColumn"));
        TestTrue(FString::Printf(TEXT("%s stays inside its own card"), Name),
            Grid && Column && Grid->GetParent() && Grid->GetParent()->GetParent() == Column);
    }
    const auto *Pack = TreeFor.operator()<UMythicBackpackWidget>();
    if (!Pack) return false;
    for (const TCHAR *Part : {TEXT("Accessories"), TEXT("WornGrid"), TEXT("Pouches"), TEXT("Weapon"),
                              TEXT("Tools"), TEXT("BagGrid"), TEXT("Compartments")}) {
        TestNotNull(Part, Pack->FindWidget(Part));
    }
    const auto *Empty = Cast<UImage>(Tile->FindWidget(TEXT("EmptyFocus")));
    const auto *Occupied = Cast<UImage>(Tile->FindWidget(TEXT("SelectionMark")));
    TestTrue(TEXT("Focus on an empty space has its own mark, clear of the stamp"),
        Empty && Occupied && Empty->GetBrush().GetResourceObject()
        && Empty->GetBrush().GetResourceObject() != Occupied->GetBrush().GetResourceObject());
    const auto *Foot = Cast<USizeBox>(Pack->FindWidget(TEXT("ToolFrame")));
    const auto *Belt = Pack->FindWidget(TEXT("ToolScale"));
    TestTrue(TEXT("The tool row scales with the space reserved for the character"),
        Foot && Foot->IsWidthOverride() && Foot->IsHeightOverride() && Cast<UScaleBox>(Foot->GetParent())
        && Belt && Belt->GetParent() == Foot->GetContent());
    const auto *Fold = Cast<UMythicClothImage>(Pack->FindWidget(TEXT("UpperFold")));
    const auto *Ground = Cast<UMythicClothImage>(Pack->FindWidget(TEXT("PackGround")));
    const auto *Corner = Fold ? Cast<USizeBox>(Fold->GetParent()) : nullptr;
    auto *Book = Ground ? Ground->GetParent() : nullptr;
    TestTrue(TEXT("the wide fold shares the scarf and stays behind the pack without taking input"),
        Corner && Book && Corner->GetParent() == Book
        && Corner->IsWidthOverride() && Corner->IsHeightOverride()
        && Corner->GetVisibility() == ESlateVisibility::HitTestInvisible
        && Fold->GetBrush().GetResourceObject() == Ground->GetBrush().GetResourceObject()
        && Book->GetChildIndex(Corner) < Book->GetChildIndex(Ground));
    const auto *Cells = Cast<UTileView>(Pack->FindWidget(TEXT("BagGrid")));
    const auto *Face = Cast<USizeBox>(Tile->FindWidget(TEXT("Square")));
    const auto *Fit = Cast<UScaleBox>(Tile->FindWidget(TEXT("Proportions")));
    const auto *Paint = Fit ? Cast<UOverlaySlot>(Fit->Slot) : nullptr;
    const auto *Well = Cast<USizeBox>(Pack->FindWidget(TEXT("PocketSize")));
    TestTrue(TEXT("four connected, square pocket paintings fill the row without stretching the worn items"),
        Cells && Face && Fit && Paint && Well && Cells->GetEntryWidth() > 0.f &&
        Face->GetWidthOverride() == Cells->GetEntryWidth() && Face->GetHeightOverride() == Cells->GetEntryHeight() &&
        Cells->GetEntryWidth() == Cells->GetEntryHeight() &&
        FMath::FloorToInt(Well->GetWidthOverride() / Cells->GetEntryWidth()) == 4 &&
        Paint->GetHorizontalAlignment() == HAlign_Fill && Paint->GetVerticalAlignment() == VAlign_Fill &&
        Fit->GetStretchDirection() == EStretchDirection::DownOnly);
    const auto *Pockets = Pack->FindWidget(TEXT("PocketsAndRunes"));
    const auto *Runes = Pack->FindWidget(TEXT("RunesMount"));
    const auto *Rail = Cast<UHorizontalBox>(Pack->FindWidget(TEXT("BagAndRuneRail")));
    TestTrue(TEXT("the pack can give the entire rail to carried items at a counter"),
        Rail && Runes && Pockets && Runes->GetParent() == Rail && Pockets->GetParent() == Rail);
    const auto *Purse = Pack->FindWidget(TEXT("PurseAndSort"));
    const auto *Wallet = Pack->FindWidget(TEXT("Wallet"));
    const auto *Amount = Cast<UScaleBox>(Pack->FindWidget(TEXT("PurseAmount")));
    const auto *Sort = Pack->FindWidget(TEXT("SortButtonDock"));
    TestTrue(TEXT("the wallet and sort action have room below the items"),
        Purse && Wallet && Sort && Amount && Wallet->GetParent() == Amount && Amount->GetParent() == Purse
        && Amount->GetStretch() == EStretch::UserSpecified && Amount->GetUserSpecifiedScale() > 1.f && Sort->GetParent() == Purse
        && Rail && Rail->GetParent() && Rail->GetParent() == Purse->GetParent()
        && Rail->GetParent()->GetChildIndex(Rail) < Rail->GetParent()->GetChildIndex(Purse));
    const auto *Totals = Cast<USizeBox>(Pack->FindWidget(TEXT("InventoryTotals")));
    for (const TCHAR *Name : {TEXT("PreviousCategoryGlyphDock"), TEXT("NextCategoryGlyphDock")}) {
        const auto *Key = Cast<USizeBox>(Pack->FindWidget(Name));
        TestTrue(TEXT("shoulder keys have at least half a pocket each in height"),
            Cells && Key && Totals && Key->GetHeightOverride() >= Cells->GetEntryHeight() * .5f
            && Totals->GetHeightOverride() >= Key->GetHeightOverride());
    }
    TestNull(TEXT("No redundant pack title"), Pack->FindWidget(TEXT("PackTitle")));
    for (auto *Name : {TEXT("ActiveCategory"), TEXT("EmptyGems"), TEXT("SortButton")}) {
        TestNotNull(Name, Pack->FindWidget(Name));
    }
    TestNull(TEXT("No weight without a carry limit"), Pack->FindWidget(TEXT("PackWeight")));
    TestNull(TEXT("The scarf carries the bag alone"), Pack->FindWidget(TEXT("OverBelt")));
    const auto *Values = TreeFor.operator()<UMythicItemValue>();
    if (!Values) return false;
    const auto *Property = Cast<UHorizontalBox>(Values->FindWidget(TEXT("Property")));
    const auto *Limit = Cast<USizeBox>(Details->FindWidget(TEXT("TooltipLimit")));
    TestTrue(TEXT("narrow comparisons reserve a readable column"), Limit && Limit->GetMinDesiredWidth() > 0.f
        && Limit->GetMinDesiredWidth() * 2.f < Limit->GetMaxDesiredWidth());
    const auto *Where = Cast<UCommonTextBlock>(Values->FindWidget(TEXT("ForEquipment")));
    const auto *Caption = Values->FindWidget(TEXT("CompactLabel"));
    const auto *FitRow = Property ? Cast<UScaleBox>(Property->GetParent()) : nullptr;
    const auto *Block = FitRow ? FitRow->GetParent() : nullptr;
    const auto *Range = Values->FindWidget(TEXT("RollRange"));
    const auto *Difference = Values->FindWidget(TEXT("InlineChange"));
    TestTrue(TEXT("Socket rules and the compact stat name precede the value, range and change."),
        Block && Where && Caption && Range && Difference && FitRow->GetStretchDirection() == EStretchDirection::DownOnly
        && Block->GetChildIndex(Where) >= 0 && Block->GetChildIndex(Where) < Block->GetChildIndex(Caption)
        && Block->GetChildIndex(Caption) < Block->GetChildIndex(FitRow)
        && Property->GetChildIndex(Range) > Property->GetChildIndex(Values->FindWidget(TEXT("Perfect")))
        && Property->GetChildIndex(Difference) > Property->GetChildIndex(Range));
    const auto *NameFirst = Cast<UCommonTextBlock>(Values->FindWidget(TEXT("FactName")));
    const auto *Space = NameFirst ? Cast<UHorizontalBoxSlot>(NameFirst->Slot) : nullptr;
    const auto *Numbers = Values->FindWidget(TEXT("AmountWidth"));
    const auto *NameAfter = Values->FindWidget(TEXT("Attribute"));
    TestTrue(TEXT("tool facts read label then value, while affix rolls lead the stat"),
        Space && Space->GetSize().SizeRule == ESlateSizeRule::Fill && Property && Numbers && NameAfter
        && Property->GetChildAt(0) == NameFirst && Property->GetChildIndex(Numbers) > 0
        && Property->GetChildIndex(Numbers) < Property->GetChildIndex(NameAfter));
    for (const FName Part : {FName(TEXT("Perfect")), FName(TEXT("RollDirection")), FName(TEXT("MeasureDirection"))}) {
        TestNotNull(Part.ToString(), Cast<UImage>(Values->FindWidget(Part)));
    }
    for (const auto *Picker : {TreeFor.operator()<UMythicAbilityPickerWidget>(), TreeFor.operator()<UMythicRunePickerWidget>()}) {
        if (!Picker) return false;
        TestNotNull(TEXT("a single destination strip"), Picker->FindWidget(TEXT("SocketStrip")));
        TestNotNull(TEXT("loadout filters"), Cast<UMythicCollectionBar>(Picker->FindWidget(TEXT("CollectionBar"))));
        TestNotNull(TEXT("no matching choices"), Picker->FindWidget(TEXT("NoChoices")));
        TestTrue(TEXT("loadout choices use a virtual grid"), Cast<UTileView>(Picker->FindWidget(TEXT("AbilityList")))
            || Cast<UTileView>(Picker->FindWidget(TEXT("RuneList"))));
        TestNull(TEXT("Back stays on the common action bar"), Picker->FindWidget(TEXT("CloseButton")));
        TestNull(TEXT("the modal has no second footer"), Picker->FindWidget(TEXT("AbilityFooter")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCollectionLayoutTest,
    "Mythic.Arch.UI.Collections", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicCollectionLayoutTest::RunTest(const FString &) {
    const auto *Snap = FindFProperty<FBoolProperty>(UListViewBase::StaticClass(), TEXT("bEnableFixedLineOffset"));
    const auto *Offset = FindFProperty<FFloatProperty>(UListViewBase::StaticClass(), TEXT("FixedLineScrollOffset"));
    if (!Snap || !Offset) {
        AddError(TEXT("Review the engine's line alignment settings"));
        return false;
    }
    const auto Check = [this, Snap, Offset](const UListView *List, EOrientation Axis) {
        if (!TestNotNull(TEXT("Collection list"), List)) return;
        const FString Name = List->GetName();
        TestTrue(Name + TEXT(" fits complete entries"), List->GetOrientation() == Axis && Cast<UMythicRowWindow>(List->GetParent()));
        TestTrue(Name + TEXT(" settles on the start of a row"), Snap->GetPropertyValue_InContainer(List)
            && FMath::IsNearlyZero(Offset->GetPropertyValue_InContainer(List)));
    };
    const auto CheckScreen = [this, &Check]<class T>(FName GridName) {
        TArray<const T *> Screens;
        GatherAuthoredDefaults(Screens);
        if (!TestEqual(GridName.ToString(), Screens.Num(), 1)) return;
        const auto *Tree = CastChecked<UWidgetBlueprintGeneratedClass>(Screens[0]->GetClass())->GetWidgetTreeArchetype();
        if (!TestNotNull(TEXT("Collection widget tree"), Tree)) return;
        const auto *Grid = Cast<UTileView>(Tree->FindWidget(GridName));
        Check(Grid, Orient_Vertical);
        const UPanelWidget *Area = Grid ? Grid->GetParent() : nullptr;
        while (Area && !Area->IsA<UVerticalBox>()) Area = Area->GetParent();
        const bool bPicker = std::is_same_v<T, UMythicAbilityPickerWidget> || std::is_same_v<T, UMythicRunePickerWidget>;
        if constexpr (std::is_same_v<T, UMythicVendorMenuWidget>) {
            const auto *Fit = Cast<UScaleBox>(Tree->FindWidget(TEXT("StockFit")));
            const auto *Measure = Cast<USizeBox>(Tree->FindWidget(TEXT("StockMeasure")));
            TestTrue(TEXT("Fit the shop and its controls together beside the reading"),
                Fit && Measure && Area && Area == Tree->FindWidget(TEXT("VendorShelf"))
                && Area->GetParent() == Measure && Measure->GetParent() == Fit && Fit->GetParent() == Tree->FindWidget(TEXT("Counter"))
                && Fit->GetStretch() == EStretch::ScaleToFitX && Measure->IsWidthOverride() && Measure->GetWidthOverride() > Grid->GetEntryWidth());
            TestNull(TEXT("No name-only reading under the shop"), Tree->FindWidget(TEXT("Txt_Offer")));
        } else {
            const auto *Reading = Tree->FindWidget(bPicker ? TEXT("DetailCard") : TEXT("DetailRoom"));
            TestTrue(GridName.ToString() + TEXT(" shares the column with its reading"), Area && Reading && Area == Reading->GetParent());
        }
        if (bPicker) {
            TestNotNull(TEXT("the reading owns the shade"), Tree->FindWidget(TEXT("ReadingShade")));
            TestNull(TEXT("no second blur over the player"), Tree->FindWidget(TEXT("ViewBlur")));
        }
        if constexpr (std::is_same_v<T, UMythicStationMenuWidget>) {
            Check(Cast<UListView>(Tree->FindWidget(TEXT("OrderList"))), Orient_Horizontal);
            Check(Cast<UListView>(Tree->FindWidget(TEXT("TrayList"))), Orient_Horizontal);
            TestNotNull(TEXT("a single job keeps its name and timer beside the cancel target"), Tree->FindWidget(TEXT("InlineWork")));
            const auto *OrderBand = Cast<UHorizontalBox>(Tree->FindWidget(TEXT("OrderPair")));
            TestTrue(TEXT("one order pairs the tile and its reading"), OrderBand && OrderBand->GetChildrenCount() == 2);
            const auto *Work = Tree->FindWidget(TEXT("Pane_Orders"));
            const auto *Tray = Tree->FindWidget(TEXT("Pane_Tray"));
            const auto *Active = Tree->FindWidget(TEXT("ActiveWork"));
            TestTrue(TEXT("a full tray never adds another row of tiles below the orders"),
                Work && Tray && Active && Cast<UHorizontalBox>(Work->GetParent())
                && Work->GetParent() == Tray->GetParent() && Active->GetParent() == Area
                && Work->GetParent()->GetParent() == Area);
        }
        const auto *Bar = Cast<UMythicCollectionBar>(Tree->FindWidget(TEXT("CollectionBar")));
        if (!TestNotNull(TEXT("Shared filters"), Bar)) return;
        const auto *Controls = CastChecked<UWidgetBlueprintGeneratedClass>(Bar->GetClass())->GetWidgetTreeArchetype();
        for (const auto *Part : {TEXT("SearchField"), TEXT("GroupTabs"), TEXT("ClearButton"),
            TEXT("ResultCount"), TEXT("PreviousGlyphDock"), TEXT("NextGlyphDock"), TEXT("ClearLight")}) {
            TestNotNull(Part, Controls->FindWidget(Part));
        }
        const auto *ClearRoom = Cast<USizeBox>(Controls->FindWidget(TEXT("ClearSize")));
        TestTrue(TEXT("A clear command never changes the width of the query"),
            ClearRoom && ClearRoom->IsWidthOverride() && ClearRoom->GetWidthOverride() > 0.f && ClearRoom->GetVisibility() != ESlateVisibility::Collapsed);
        for (const auto *Part : {TEXT("ClearButton"), TEXT("ClearLight"), TEXT("ResetLabel")}) {
            const auto *Control = Controls->FindWidget(Part);
            TestTrue(TEXT("An empty search starts without a button, label or highlight"),
                Control && Control->GetVisibility() == ESlateVisibility::Collapsed);
        }
        TestNull(TEXT("no availability checkbox or reserved slot"), Controls->FindWidget(TEXT("AvailableSize")));
        const auto *TabRoom = Cast<USizeBox>(Controls->FindWidget(TEXT("TabRoom")));
        const auto *Label = Cast<USizeBox>(Controls->FindWidget(TEXT("CategoryLabel")));
        const auto *Heading = FindFProperty<FBoolProperty>(Bar->GetClass(), TEXT("bSeparateHeading"));
        TestTrue(TEXT("Only the narrow shop gives the category and count their own row"),
            Heading && Heading->GetPropertyValue_InContainer(Bar) == std::is_same_v<T, UMythicVendorMenuWidget>
            && Controls->FindWidget(TEXT("HeadingRow")) && Controls->FindWidget(TEXT("PageTotals")));
        TestNotNull(TEXT("A pointer can read a category before opening it"), Controls->FindWidget(TEXT("TabPreview")));
        TestTrue(TEXT("Categories have a stable name and a window for whole tabs"),
            TabRoom && Label && Label->IsWidthOverride() && TabRoom->IsWidthOverride() && TabRoom->IsHeightOverride()
            && TabRoom->GetHeightOverride() > 0.f && Label->GetWidthOverride() >= 3.f * TabRoom->GetHeightOverride()
            && TabRoom->GetWidthOverride() >= TabRoom->GetHeightOverride()
            && FMath::IsNearlyZero(FMath::Fmod(TabRoom->GetWidthOverride(), TabRoom->GetHeightOverride())));
        TSet<const UObject *> Commands;
        for (const auto *Name : {TEXT("FindChoice"), TEXT("PreviousPage"), TEXT("NextPage"), TEXT("PreviousGroup"), TEXT("NextGroup")}) {
            const auto *Property = FindFProperty<FObjectProperty>(Bar->GetClass(), Name);
            const auto *Action = Property ? Property->GetObjectPropertyValue_InContainer(Bar) : nullptr;
            TestTrue(Name, Action && Action->IsA<UInputAction>() && !Commands.Contains(Action));
            Commands.Add(Action);
        }
    };
    CheckScreen.operator()<UMythicStationMenuWidget>(TEXT("RecipeList"));
    CheckScreen.operator()<UMythicVendorMenuWidget>(TEXT("StockList"));
    CheckScreen.operator()<UMythicAbilityPickerWidget>(TEXT("AbilityList"));
    CheckScreen.operator()<UMythicRunePickerWidget>(TEXT("RuneList"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCounterLayoutTest,
    "Mythic.Arch.UI.CounterLayout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicCounterLayoutTest::RunTest(const FString &) {
    const auto *Mapping = FindFProperty<FObjectProperty>(UCommonActivatableWidget::StaticClass(), TEXT("InputMapping"));
    if (!TestNotNull(TEXT("CommonUI input context"), Mapping)) return false;
    const auto *Alternate = FindFProperty<FObjectProperty>(UMythicContainerMenuWidget::StaticClass(), TEXT("CounterAction"));
    if (!TestNotNull(TEXT("Counter command"), Alternate)) return false;
    const UInputMappingContext *Inspection = nullptr;
    const UInputAction *SharedAction = nullptr;
    auto Check = [this, Mapping, Alternate, &Inspection, &SharedAction]<class T>() {
        TArray<const T *> Menus;
        GatherAuthoredDefaults(Menus);
        const FString Name = T::StaticClass()->GetName();
        if (!TestEqual(Name, Menus.Num(), 1)) return;
        const auto *Context = Cast<UInputMappingContext>(Mapping->GetObjectPropertyValue_InContainer(Menus[0]));
        const auto *Action = Cast<UInputAction>(Alternate->GetObjectPropertyValue_InContainer(Menus[0]));
        if (!Inspection) Inspection = Context;
        if (!SharedAction) SharedAction = Action;
        TestTrue(Name + TEXT(" shares inspection controls"), Context && Context == Inspection);
        TestTrue(Name + TEXT(" uses the shared counter command"), Action && Action == SharedAction);
        const auto *Tree = CastChecked<UWidgetBlueprintGeneratedClass>(Menus[0]->GetClass())->GetWidgetTreeArchetype();
        if constexpr (std::is_same_v<T, UMythicStallMenuWidget>) {
            auto Field = [&](FName Key) -> UObject * {
                const auto *Property = FindFProperty<FObjectProperty>(T::StaticClass(), Key);
                return Property ? Property->GetObjectPropertyValue_InContainer(Menus[0]) : nullptr;
            };
            const auto *Prices = Cast<UInputMappingContext>(Field(TEXT("PriceControls")));
            TestTrue(TEXT("The owner has separate price controls"), Prices && Prices != Inspection);
            auto CheckStep = [&](FName Key, FName Button, FKey Letter, FKey Shoulder) {
                const auto *Step = Cast<UInputAction>(Field(Key));
                TSet<FKey> Keys;
                if (Prices && Step) {
                    for (const auto &Binding : Prices->GetMappings()) {
                        if (Binding.Action == Step) Keys.Add(Binding.Key);
                    }
                }
                const auto *Control = Tree->FindWidget(Button);
                TestTrue(Key.ToString(), Control && Control->GetParent() == Tree->FindWidget(TEXT("Pricing"))
                    && Keys.Num() == 2 && Keys.Contains(Letter) && Keys.Contains(Shoulder));
            };
            CheckStep(TEXT("LowerPriceAction"), TEXT("AskLess"), EKeys::Q, EKeys::Gamepad_LeftShoulder);
            CheckStep(TEXT("RaisePriceAction"), TEXT("AskMore"), EKeys::E, EKeys::Gamepad_RightShoulder);
        }
        constexpr bool bCrafting = std::is_same_v<T, UMythicStationMenuWidget>;
        for (const TCHAR *Part : {TEXT("Meeting"), TEXT("PackHost"), TEXT("Counter"), TEXT("Inspection")}) {
            if (bCrafting && !FCString::Strcmp(Part, TEXT("Inspection"))) continue;
            const auto *Child = Tree->FindWidget(Part);
            const auto *Slot = Child ? Cast<UOverlaySlot>(Child->Slot) : nullptr;
            TestTrue(Name + TEXT(" keeps space around ") + Part, Slot && Slot->GetHorizontalAlignment() == HAlign_Fill
                && Slot->GetVerticalAlignment() == VAlign_Fill);
        }
        const auto *Inspector = Tree->FindWidget(TEXT("InspectCard"));
        const auto *CardSlot = Inspector ? Cast<UOverlaySlot>(Inspector->Slot) : nullptr;
        if constexpr (bCrafting) {
            const auto *Binding = FindFProperty<FObjectProperty>(T::StaticClass(), TEXT("InspectAction"));
            TestTrue(TEXT("The station cannot compare an unrolled result"), Binding && !Binding->GetObjectPropertyValue_InContainer(Menus[0]));
            TestNull(TEXT("The station has no comparison card"), Inspector);
            TestNull(TEXT("The station reserves no space for a comparison"), Tree->FindWidget(TEXT("Inspection")));
            return;
        }
        TestTrue(Name + TEXT(" anchors the reading at the right edge of its own column"),
            CardSlot && CardSlot->GetHorizontalAlignment() == HAlign_Right);
        const auto *Pack = Tree->FindWidget(TEXT("PackHost"));
        const auto *Room = Pack ? Pack->GetParent() : nullptr;
        const auto *Lane = Room ? Cast<UHorizontalBoxSlot>(Room->Slot) : nullptr;
        const auto *Blank = Tree->FindWidget(TEXT("PackSpace"));
        const auto *Reserved = Blank ? Cast<UHorizontalBoxSlot>(Blank->Slot) : nullptr;
        const auto *World = Tree->FindWidget(TEXT("World"));
        const auto *Opening = World ? Cast<UHorizontalBoxSlot>(World->Slot) : nullptr;
        const auto *Info = Tree->FindWidget(TEXT("Info"));
        const auto *Reading = Info ? Cast<UHorizontalBoxSlot>(Info->Slot) : nullptr;
        if (!Lane || !Reserved || !Opening || !Reading) {
            AddError(Name + TEXT(" must reserve the pack and the view during inspection"));
            return;
        }
        const auto *Panel = Tree->FindWidget(TEXT("Counter"));
        const auto *Counter = Panel ? Panel->GetParent() : nullptr;
        const auto *Stock = Counter ? Cast<UHorizontalBoxSlot>(Counter->Slot) : nullptr;
        if (!TestNotNull(Name + TEXT(" has its own counter space"), Stock)) return;
        const float PackWidth = Lane->GetSize().Value;
        const float OpeningWidth = Opening->GetSize().Value;
        const float StockWidth = Stock->GetSize().Value;
        TestTrue(Name + TEXT(" keeps a fixed pack, view and counter"), PackWidth > 0.f && OpeningWidth > 0.f && StockWidth > 0.f
            && Lane->GetSize().SizeRule == ESlateSizeRule::Fill && Opening->GetSize().SizeRule == ESlateSizeRule::Fill
            && Stock->GetSize().SizeRule == ESlateSizeRule::Fill && FMath::IsNearlyEqual(PackWidth + OpeningWidth + StockWidth, 1.f));
        if constexpr (std::is_same_v<T, UMythicVendorMenuWidget>) {
            const auto *Keeper = Cast<USizeBox>(Tree->FindWidget(TEXT("KeeperSpace")));
            const auto *Shade = Tree->FindWidget(TEXT("PairShade"));
            TestTrue(TEXT("Only a pair can use the keeper's space"),
                Keeper && Keeper->IsWidthOverride() && Keeper->GetWidthOverride() > 0.f
                && Inspector && Inspector->GetParent() == Keeper->GetParent() && !Keeper->GetContent() && Keeper->GetVisibility() == ESlateVisibility::HitTestInvisible
                && Shade && Shade->GetParent() == Info && Shade->GetVisibility() == ESlateVisibility::Collapsed);
            const auto *End = Tree->FindWidget(TEXT("StockSpace"));
            const auto *Margin = End ? Cast<UHorizontalBoxSlot>(End->Slot) : nullptr;
            const auto *Meeting = Cast<UHorizontalBox>(Tree->FindWidget(TEXT("Meeting")));
            const auto *Layout = Cast<UHorizontalBox>(Tree->FindWidget(TEXT("Inspection")));
            TestTrue(TEXT("Shop and bag stay on opposite edges as the card expands"),
                Meeting && Meeting->GetChildAt(0) == Room && Meeting->GetChildAt(1) == World && Meeting->GetChildAt(2) == Counter
                && Layout && Layout->GetChildAt(0) == Blank && Layout->GetChildAt(1) == Info && Layout->GetChildAt(2) == End
                && Margin && Margin->GetSize().SizeRule == ESlateSizeRule::Fill
                && FMath::IsNearlyEqual(Margin->GetSize().Value, StockWidth)
                && FMath::IsNearlyEqual(Reserved->GetSize().Value, PackWidth)
                && FMath::IsNearlyEqual(Reading->GetSize().Value, OpeningWidth));
        } else {
            TestTrue(Name + TEXT(" replaces only the contents during inspection"),
                Inspector && Inspector->GetParent() && Inspector->GetParent()->GetChildrenCount() == 1
                && FMath::IsNearlyEqual(PackWidth + OpeningWidth, Reserved->GetSize().Value)
                && FMath::IsNearlyEqual(Reading->GetSize().Value, StockWidth));
        }
    };
    Check.operator()<UMythicVendorMenuWidget>();
    Check.operator()<UMythicStorageMenuWidget>();
    Check.operator()<UMythicStationMenuWidget>();
    Check.operator()<UMythicStallMenuWidget>();
    if (!Inspection || !SharedAction) return false;
    TSet<FKey> Keys;
    for (const auto &Binding : Inspection->GetMappings()) {
        if (Binding.Action == SharedAction) Keys.Add(Binding.Key);
    }
    TestTrue(TEXT("The secondary command leaves directions free on both devices"),
        Keys.Num() == 2 && Keys.Contains(EKeys::F) && Keys.Contains(EKeys::Gamepad_FaceButton_Left));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPriceAndChoiceTest,
    "Mythic.Arch.UI.PricesAndLoadoutFeedback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicPriceAndChoiceTest::RunTest(const FString &) {
    const auto TreeFor = [this]<typename T>() -> const UWidgetTree * {
        TArray<const T *> Widgets;
        GatherAuthoredDefaults(Widgets);
        if (!TestEqual(T::StaticClass()->GetName(), Widgets.Num(), 1)) return nullptr;
        return CastChecked<UWidgetBlueprintGeneratedClass>(Widgets[0]->GetClass())->GetWidgetTreeArchetype();
    };
    const auto *Settings = TreeFor.operator()<UMythicSocketRowWidget>();
    if (!Settings) return false;
    const auto *Fitting = Cast<UCommonTextBlock>(Settings->FindWidget(TEXT("FittingName")));
    TestTrue(TEXT("recovery can name the chosen fitting alongside the settings"),
        Fitting && Fitting->GetParent() == Settings->FindWidget(TEXT("WellHost")) && Fitting->GetAutoWrapText());
    const auto *Wells = Settings->FindWidget(TEXT("GemPositions"));
    TestTrue(TEXT("A single stone's name can sit beside its natural width"),
        Wells && Wells->GetParent() && Cast<UHorizontalBoxSlot>(Wells->GetParent()->Slot));
    const auto *Pair = TreeFor.operator()<UMythicGoldAmount>();
    const auto *Row = TreeFor.operator()<UMythicVendorStockRowBase>();
    const auto *Market = TreeFor.operator()<UMythicVendorMenuWidget>();
    const auto *Workshop = TreeFor.operator()<UMythicStationMenuWidget>();
    if (!Workshop || !Market) return false;
    const auto CheckWash = [this](const UWidgetTree *Tree, FName Part) {
        const auto *Image = Cast<UImage>(Tree->FindWidget(Part));
        const auto *Material = Image ? Cast<UMaterialInterface>(Image->GetBrush().GetResourceObject()) : nullptr;
        FLinearColor Wash;
        TestTrue(Part.ToString() + TEXT(" keeps the shade neutral"),
            Material && Material->GetVectorParameterValue(FName(TEXT("Wash")), Wash)
            && FMath::IsNearlyEqual(Wash.R, Wash.G) && FMath::IsNearlyEqual(Wash.G, Wash.B) && Wash.A > 0.f);
    };
    CheckWash(Market, TEXT("TradeGround"));
    CheckWash(Market, TEXT("PairShade"));
    CheckWash(Workshop, TEXT("ForgeGround"));
    const auto *Recipes = Cast<UTileView>(Workshop->FindWidget(TEXT("RecipeList")));
    const auto *Type = Recipes ? Cast<UWidgetBlueprintGeneratedClass>(Recipes->GetEntryWidgetClass().Get()) : nullptr;
    const auto *Recipe = Type ? Type->GetWidgetTreeArchetype() : nullptr;
    TestNotNull(TEXT("the recipe grid uses authored tiles"), Recipe);
    const auto *StockGrid = Cast<UTileView>(Market->FindWidget(TEXT("StockList")));
    if (!TestNotNull(TEXT("stock is a grid"), StockGrid)) return false;
    for (const UWidgetTree *Counter : {Market, Workshop}) {
        TestNotNull(TEXT("counter filters"), Cast<UMythicCollectionBar>(Counter->FindWidget(TEXT("CollectionBar"))));
    }
    for (auto *Name : {TEXT("ActiveWork"), TEXT("Reading")}) {
        TestNotNull(Name, Cast<UMythicStationRowWidget>(Workshop->FindWidget(Name)));
    }
    const auto *Storage = TreeFor.operator()<UMythicStorageRowWidget>();
    const auto *Condition = TreeFor.operator()<UMythicItemCondition>();
    const auto *Pack = TreeFor.operator()<UMythicBackpackWidget>();
    if (!Pair || !Row || !Market || !Workshop || !Storage || !Condition || !Pack || !Recipe) return false;
    const auto *Product = Cast<UCommonTextBlock>(Workshop->FindWidget(TEXT("Txt_ProductType")));
    TestTrue(TEXT("long product categories can wrap"), Product && Product->GetAutoWrapText());
    const FVector2D Natural(80., 40.);
    const auto Root = FGeometry::MakeRoot(FVector2f(96.f, 96.f), FSlateLayoutTransform(1.25f));
    const auto Pressed = Root.MakeChild(FSlateRenderTransform(FScale2f(.75f, 1.25f)));
    TestTrue(TEXT("A pressed item clears the pointer at its original aspect with DPI applied once"),
        UMythicBackpackWidget::CarrySize(Pressed, Natural, 1.25f).Equals(FVector2D(72., 36.), .01));
    TestTrue(TEXT("A tall item fits the other axis after resize"),
        UMythicBackpackWidget::CarrySize(Root, FVector2D(40., 80.), 1.25f).Equals(FVector2D(48., 96.), .01));
    TestTrue(TEXT("A missing viewport cannot start a drag"),
        UMythicBackpackWidget::CarrySize(Root, Natural, 0.f).IsZero());
    const auto *Carry = Cast<UMythicIllustration>(Pack->FindWidget(TEXT("CarriedItem")));
    TestTrue(TEXT("The pack lends its own hidden illustration to the cursor"),
        Carry && Carry->GetVisibility() == ESlateVisibility::Collapsed && Cast<UOverlay>(Carry->GetParent()));
    const auto *Traits = Cast<UWrapBox>(Workshop->FindWidget(TEXT("ProductTraits")));
    TestTrue(TEXT("Recipe descriptions reflow on resize"), Traits && Cast<UMythicRowWindow>(Traits->GetParent()));
    TArray<const UMythicStationMenuWidget *> Stations;
    GatherAuthoredDefaults(Stations);
    for (const auto *Station : Stations) {
        const auto *Benefit = MenuRoute_WidgetClass(Station, TEXT("BenefitClass"));
        if (!TestNotNull(TEXT("The crafting forecast is an editable widget"), Benefit)) return false;
        const auto *Parts = Benefit->GetWidgetTreeArchetype();
        const auto *Icon = Cast<UMythicIllustration>(Parts->FindWidget(TEXT("Sign")));
        const auto *Box = Icon ? Cast<USizeBox>(Icon->GetParent()) : nullptr;
        const auto *Inset = Icon ? Cast<USizeBoxSlot>(Icon->Slot) : nullptr;
        const auto *Description = Cast<URichTextBlock>(Parts->FindWidget(TEXT("Description")));
        TestTrue(TEXT("The stat symbol stays square with a gap before the forecast"), Box && Inset &&
            Inset->GetPadding().Right > 0.f && FMath::IsNearlyEqual(Box->GetWidthOverride() - Inset->GetPadding().Right, Box->GetHeightOverride()));
        TestTrue(TEXT("One benefit gets independent type for an amount and its range"),
            Description && Description->GetTextStyleSet() && !Description->GetAutoWrapText());
    }
    TestTrue(TEXT("each guaranteed benefit wraps as a unit with room between two forecasts"),
        Traits && Traits->GetInnerSlotPadding().X > 0.f && Traits->GetInnerSlotPadding().Y > 0.f);
    const auto *ReadingSpace = Cast<USizeBox>(Workshop->FindWidget(TEXT("DetailRoom")));
    TestTrue(TEXT("an order reserves space for the recipe reading"), ReadingSpace && ReadingSpace->GetMinDesiredHeight() > 0.f);
    TestTrue(TEXT("the first stock stamp can extend past the tile"), StockGrid->GetClipping() == EWidgetClipping::Inherit);
    const auto *Duration = Cast<UCommonTextBlock>(Workshop->FindWidget(TEXT("Txt_RecipeFacts")));
    TestTrue(TEXT("a short workbench duration stays on one line"), Duration && !Duration->GetAutoWrapText());
    const auto *Lock = Cast<UImage>(Recipe->FindWidget(TEXT("LockMark")));
    TestTrue(TEXT("locked recipes have an illustrated mark"), Lock && Lock->GetBrush().GetResourceObject());

    for (const UWidgetTree *ListRow : {Row, Storage, Recipe}) {
        TestNotNull(TEXT("a list selection has a stamp"), Cast<UMythicClothImage>(ListRow->FindWidget(TEXT("SelectionMark"))));
        TestNull(TEXT("selection never trails into adjacent goods"), ListRow->FindWidget(TEXT("RibbonTail")));
    }

    const auto *Gold = Cast<UImage>(Pair->FindWidget(TEXT("Painting")));
    const auto *Amount = Cast<UCommonTextBlock>(Pair->FindWidget(TEXT("Numeral")));
    if (!TestNotNull(TEXT("price painting"), Gold) || !TestNotNull(TEXT("price numeral"), Amount)) return false;
    TestNotNull(TEXT("currency artwork is assigned"), Gold->GetBrush().GetResourceObject());
    const auto *Group = Cast<UHorizontalBox>(Gold->GetParent());
    TestTrue(TEXT("coin and numeral occupy two adjacent cells"), Group && Group->GetChildrenCount() == 2
        && Group->GetChildAt(0) == Gold && Group->GetChildAt(1) == Amount);
    const auto *StockPrice = Cast<UMythicGoldAmount>(Row->FindWidget(TEXT("UnitPrice")));
    const auto *Count = Cast<UCommonTextBlock>(Row->FindWidget(TEXT("Txt_Qty")));
    TestTrue(TEXT("the stock count stays outside the compact price"),
        StockPrice && Count && Count->GetParent() != StockPrice->GetParent());
    TestNotNull(TEXT("the player's stall quotes the same way"), Cast<UMythicGoldAmount>(Storage->FindWidget(TEXT("RowPrice"))));
    for (const UWidgetTree *Stock : {Row, Storage}) {
        const auto *Dock = Cast<USizeBox>(Stock->FindWidget(Stock == Row ? TEXT("UnitPriceDock") : TEXT("RowPriceDock")));
        TestTrue(TEXT("a four-digit price never moves the count"),
            Dock && Dock->IsMinDesiredWidthOverride() && Dock->GetMinDesiredWidth() >= 96.f);
    }
    TestNotNull(TEXT("current quote"), Cast<UMythicGoldAmount>(Market->FindWidget(TEXT("UnitOffer"))));
    auto FillsLine = [](const UWidget *Text) {
        const auto *Slot = Text ? Cast<UHorizontalBoxSlot>(Text->Slot) : nullptr;
        return Slot && Slot->GetHorizontalAlignment() == HAlign_Fill;
    };
    TestNull(TEXT("A stall cannot take rows from the bag"), Pack->FindWidget(TEXT("StockMount")));
    const auto *BodyPage = Pack->FindWidget(TEXT("BodyPage"));
    const auto *BodySlot = BodyPage ? Cast<UHorizontalBoxSlot>(BodyPage->Slot) : nullptr;
    const auto *Satchel = Pack->FindWidget(TEXT("SatchelPage"));
    const auto *BagSlot = Satchel ? Cast<UHorizontalBoxSlot>(Satchel->Slot) : nullptr;
    TestTrue(TEXT("The second page frames the player at its centre"),
        BodySlot && BagSlot && BodyPage->GetParent() == Satchel->GetParent()
        && BodyPage->GetParent()->GetChildAt(0) == Satchel && BodyPage->GetParent()->GetChildAt(1) == BodyPage
        && BodySlot->GetSize().SizeRule == ESlateSizeRule::Fill && BagSlot->GetSize().SizeRule == ESlateSizeRule::Fill
        && FMath::IsNearlyEqual(BodySlot->GetSize().Value + BagSlot->GetSize().Value, 1.f));
    TestNull(TEXT("Recipes stay at the workbench"), Workshop->FindWidget(TEXT("VendorShelf")));
    for (const UWidgetTree *Counter : {Market, Workshop}) {
        const auto *Receipt = Counter->FindWidget(TEXT("ReceiptLine"));
        const auto *Message = Cast<UCommonTextBlock>(Counter->FindWidget(TEXT("Txt_Receipt")));
        const auto *Fee = Cast<UMythicGoldAmount>(Counter->FindWidget(TEXT("PaidAmount")));
        const auto *Fit = Receipt ? Cast<UScaleBox>(Receipt->GetParent()) : nullptr;
        const auto *Lane = Fit ? Cast<USizeBoxSlot>(Fit->Slot) : nullptr;
        TestTrue(TEXT("A hidden receipt keeps its width for the first purchase"),
            Lane && Lane->GetHorizontalAlignment() == HAlign_Fill && Fit->GetStretch() == EStretch::ScaleToFitX);
        TestTrue(TEXT("The amount stays on the same line as the receipt"), Message && !Message->GetAutoWrapText());
        TestTrue(TEXT("transaction receipts group their outcome with the charge"),
            Receipt && FillsLine(Message) && Message->GetParent() == Receipt && Fee && Fee->GetParent() == Receipt);
    }
    TestNotNull(TEXT("the wallet can show an empty purse"), Cast<UMythicGoldAmount>(Pack->FindWidget(TEXT("Wallet"))));
    TestNotNull(TEXT("a card shows the current offer"), Cast<UMythicGoldAmount>(Condition->FindWidget(TEXT("Value"))));

    TArray<const UMythicRuneSocketWidget *> Marks;
    GatherAuthoredDefaults(Marks);
    TestFalse(TEXT("the game has authored loadout controls"), Marks.IsEmpty());
    for (const auto *Mark : Marks) {
        const auto *Class = CastChecked<UWidgetBlueprintGeneratedClass>(Mark->GetClass());
        const auto *Tree = Class->GetWidgetTreeArchetype();
        const UWidget *Hit = Tree->FindWidget(TEXT("Hit"));
        TestNotNull(Class->GetName(), Hit);
        if (const auto *Key = Tree->FindWidget(TEXT("MappedKey"))) {
            const auto *Fit = Cast<UScaleBox>(Key->GetParent());
            const auto *Shelf = Cast<USizeBox>(Tree->FindWidget(TEXT("KeyShelf")));
            const auto *Print = Cast<USizeBox>(Tree->FindWidget(TEXT("PowerPrint")));
            for (const auto *Layer : {TEXT("PressedArt"), TEXT("ImpactArt")}) {
                const auto *Painting = Tree->FindWidget(Layer);
                const auto *Position = Painting ? Cast<UOverlaySlot>(Painting->Slot) : nullptr;
                TestTrue(FString::Printf(TEXT("%s stays centred over its binding"), Layer),
                    Position && Position->GetHorizontalAlignment() == HAlign_Center
                    && Position->GetVerticalAlignment() == VAlign_Center);
            }
            TestTrue(TEXT("The binding has its own shelf below the ability"),
                Shelf && Print && Fit && Fit->GetParent() == Shelf && Fit->GetStretchDirection() == EStretchDirection::Both
                && Shelf->GetWidthOverride() >= Print->GetWidthOverride()
                && Shelf->GetHeightOverride() < Print->GetHeightOverride());
        }
        const auto *Face = Cast<USizeBox>(Tree->FindWidget(TEXT("StoneFace")));
        if (Face) {
            TestTrue(TEXT("the rune always has a square print"), Face->GetWidthOverride() > 0.f
                && Face->GetWidthOverride() == Face->GetHeightOverride());
        }
        for (const TCHAR *Name : {TEXT("RaiseMark"), TEXT("PressMark"), TEXT("Land"), TEXT("Unland"), TEXT("Unseal"), TEXT("Refuse")}) {
            const auto *Found = Class->Animations.FindByPredicate([Name](const UWidgetAnimation *A) {
                return A && A->GetName().StartsWith(Name);
            });
            if (!TestTrue(Class->GetName() + TEXT(" has ") + Name, Found != nullptr)) continue;
            for (const auto &Track : (*Found)->GetBindings()) {
                const auto *Target = Tree->FindWidget(Track.WidgetName);
                TestTrue(TEXT("motion belongs to the art and leaves the hit and input still"),
                    Target && Target != Hit && Track.WidgetName != TEXT("KeyShelf") && Track.WidgetName != TEXT("MappedKey"));
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicVisitPlacesTest,
    "Mythic.Arch.UI.VisitPlaces", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicVisitPlacesTest::RunTest(const FString &) {
    auto *Request = NewObject<UCommonSession_HostSessionRequest>();
    const int32 Capacity = GetDefault<UMythicSessionSettings>()->CooperativeCapacity;
    Request->MaxPlayerCount = Capacity;
    const int32 Places = Request->GuestPlaces(1);
    TestEqual(TEXT("Dedicated servers have no local player"), Request->GuestPlaces(0), Capacity);
    TestEqual(TEXT("The host has a place"), Places + 1, Capacity);
    TestEqual(TEXT("A full game has no places to offer"), Request->GuestPlaces(Capacity), 0);
    auto *Party = NewObject<UPartyBeaconState>();
    if (!TestTrue(TEXT("One cooperative party"), Party->InitState(1, Places, Places, NAME_GameSession, 0, false))) return false;
    FPartyReservation Visit;
    Visit.PartyMembers.SetNum(Places);
    TestTrue(TEXT("Every advertised guest fits"), Party->DoesReservationFit(Visit));
    Visit.PartyMembers.AddDefaulted();
    TestFalse(TEXT("No room for an extra guest"), Party->DoesReservationFit(Visit));
    TestFalse(TEXT("Empty invitations fail"), UCommonSessionSubsystem::MatchesBuild({}));
    TestFalse(TEXT("An omitted build stamp fails"), UCommonSessionSubsystem::MatchesBuild(Visit.PartyMembers));
    const uint32 Version = FNetworkVersion::GetLocalNetworkVersion();
    for (auto &Member : Visit.PartyMembers) Member.ValidationStr = LexToString(Version);
    TestTrue(TEXT("Current visitors pass the build check"), UCommonSessionSubsystem::MatchesBuild(Visit.PartyMembers));
    Visit.PartyMembers.Last().ValidationStr = LexToString(Version + 1);
    TestFalse(TEXT("Every visitor needs a matching game"), UCommonSessionSubsystem::MatchesBuild(Visit.PartyMembers));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLocalDirectoryTest,
    "Mythic.Arch.UI.LocalDirectory", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicLocalDirectoryTest::RunTest(const FString &) {
    auto *Batch = NewObject<UCommonSession_SearchSessionRequest>();
    Batch->OnlineMode = ECommonSessionOnlineMode::LAN;
    TestEqual(TEXT("the local beacon runs to timeout"), Batch->ResultLimit(NULL_SUBSYSTEM), MAX_int32);
    Batch->OnlineMode = ECommonSessionOnlineMode::Online;
    Batch->bUseLobbies = true;
    TestEqual(TEXT("Steam lobby reply limit"), Batch->ResultLimit(STEAM_SUBSYSTEM), 50);
    TestEqual(TEXT("EOS lobby reply limit"), Batch->ResultLimit(EOS_SUBSYSTEM), 200);
    Batch->bUseLobbies = false;
    TestEqual(TEXT("EOS server reply limit"), Batch->ResultLimit(EOS_SUBSYSTEM), 200);
    FOnlineSessionSearch Search;
    Search.SearchResults.Emplace();
    Batch->CompleteSessionSearch(Search, EOS_SUBSYSTEM, true);
    TestTrue(TEXT("a stale entry cannot be joined or presented as an empty directory"), Batch->Results.IsEmpty() && Batch->bIncomplete);
    Search.SearchResults.Reset();
    Batch->CompleteSessionSearch(Search, EOS_SUBSYSTEM, true);
    TestFalse(TEXT("a clean empty reply clears the warning"), Batch->bIncomplete);
    Batch->Results.SetNum(200);
    Batch->NotifySearchFinished(true, FText(), 200, 200);
    TestTrue(TEXT("filtering a full batch cannot rule out other games"), Batch->bIncomplete);
    Batch->CompleteSessionSearch(Search, EOS_SUBSYSTEM, false);
    TestTrue(TEXT("a failed refresh cannot leave old games joinable"), Batch->Results.IsEmpty() && !Batch->bIncomplete);

    using EHost = EMythicHostAccess;
    const auto Local = UMythicJourneySelector::HostChoices(true);
    TestTrue(TEXT("A local host has to opt into discovery"), Local.Num() == 2 && Local[0] == EHost::Private && Local[1] == EHost::Public);
    const auto Online = UMythicJourneySelector::HostChoices(false);
    TestTrue(TEXT("An online host can still limit access to friends or invitations"),
        Online.Contains(EHost::Friends) && Online.Contains(EHost::Invitation)
        && Online.Contains(EHost::Private) && Online.Contains(EHost::Public));

    auto *Result = NewObject<UCommonSession_SearchResult>();
    auto &Session = Result->Result.Session;
    Session.OwningUserName = TEXT("DEVICE_ID");
    auto &Settings = Session.SessionSettings;
    Settings.NumPrivateConnections = GetDefault<UMythicSessionSettings>()->CooperativeCapacity;
    Settings.bIsLANMatch = true;
    Settings.bAllowInvites = Settings.bUsesPresence = Settings.bUseLobbiesIfAvailable = Settings.bUseLobbiesVoiceChatIfAvailable = true;
    UCommonSessionSubsystem::SetVisibility(Settings, ECommonSessionVisibility::Public);
    TestTrue(TEXT("Local discovery opens the advertised places"), Settings.bShouldAdvertise
        && Settings.NumPublicConnections == GetDefault<UMythicSessionSettings>()->CooperativeCapacity);
    TestFalse(TEXT("No presence, lobby or invitations on a LAN"), Settings.bUseLobbiesIfAvailable || Settings.bUsesPresence
        || Settings.bUseLobbiesVoiceChatIfAvailable || Settings.bAllowJoinViaPresence || Settings.bAllowInvites);
    TestTrue(TEXT("A missing name cannot display the local device id"), Result->GetHostDisplayName().IsEmpty());
    const FString Host(TEXT("Éira Quen"));
    Settings.Set(GET_MEMBER_NAME_CHECKED(UCommonSession_HostSessionRequest, LocalHostName), Host,
        EOnlineDataAdvertisementType::ViaOnlineService);
    TestEqual(TEXT("Discovery uses the character name"), Result->GetHostDisplayName(), Host);
    Settings.bIsLANMatch = false;
    TestEqual(TEXT("An online directory uses the platform display name"), Result->GetHostDisplayName(), Session.OwningUserName);

    auto *First = NewObject<UMythicJourneyVM>();
    auto *Second = NewObject<UMythicJourneyVM>();
    auto *Other = NewObject<UMythicJourneyVM>();
    First->Id = TEXT("A");
    Second->Id = TEXT("B");
    Other->Id = TEXT("C");
    Other->Name = FText::FromString(TEXT("Sable"));
    TArray<UObject *> Rows{First, Other, Second};
    First->Name = Second->Name = FText::FromString(Host);
    UMythicJourneyVM::DistinguishHosts(Rows);
    const FText Remember = Second->Name;
    TestFalse(TEXT("Two hosts with the same character name appear distinct"), First->Name.EqualTo(Second->Name));
    Rows.Swap(0, 2);
    First->Name = Second->Name = FText::FromString(Host);
    UMythicJourneyVM::DistinguishHosts(Rows);
    TestTrue(TEXT("A reversed reply preserves the choice and its label"),
        Remember.EqualTo(Second->Name) && UMythicJourneyVM::Preferred(Rows, Second->Id) == Second);
    TestEqual(TEXT("A unique name stays simple"), Other->Name.ToString(), FString(TEXT("Sable")));

    Settings.NumPublicConnections = 4;
    Settings.NumPrivateConnections = 2;
    Session.NumOpenPublicConnections = 0;
    Session.NumOpenPrivateConnections = 2;
    Result->Result.PingInMs = MAX_QUERY_PING;
    First->ReadGame(*Result, false);
    TestTrue(TEXT("reserved places are not available to a stranger"), !First->bAvailable && First->Players == 4 && First->Places == 0);
    TestTrue(TEXT("an unmeasured connection cannot rank as the fastest"), First->Latency == INDEX_NONE);
    Second->ReadGame(*Result, true);
    TestTrue(TEXT("an invitation keeps access to the reserved places"), Second->bAvailable && Second->Places == 2);
    Session.NumOpenPublicConnections = 1;
    Result->Result.PingInMs = 32;
    Other->ReadGame(*Result, false);
    TestTrue(TEXT("public places, total population and delay have separate meanings"),
        Other->bAvailable && Other->Places == 1 && Other->Players == 3 && Other->Latency == 32);
    for (auto Order : {EMythicGameOrder::Name, EMythicGameOrder::Connection, EMythicGameOrder::Places}) {
        UMythicJourneyVM::SortGames(Rows, Order);
        TestTrue(TEXT("invitation first and closed game last"), Rows[0] == Second && Rows.Last() == First);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSessionAccessTest,
    "Mythic.Arch.UI.HostAccess", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicSessionAccessTest::RunTest(const FString &) {
    const auto Map = UMythicGameInstance::GetPlayMapId();
    const auto World = UAssetManager::Get().GetPrimaryAssetPath(Map);
    TestTrue(TEXT("the server map resolves for hosting in packaged games"),
        World.IsAsset() && World.GetLongPackageName() == UGameMapsSettings::GetGameDefaultMap(EDefaultMapRequestType::Server)
        && UAssetManager::Get().GetPrimaryAssetIdForPath(World) == Map);

    const int32 Capacity = GetDefault<UMythicSessionSettings>()->CooperativeCapacity;
    FOnlineSessionSettings Settings;
    Settings.NumPublicConnections = Capacity;
    Settings.bUsesPresence = true;
    using EAccess = ECommonSessionVisibility;
    for (auto Access : {EAccess::Invitation, EAccess::Public, EAccess::Friends, EAccess::Invitation}) {
        UCommonSessionSubsystem::SetVisibility(Settings, Access);
        TestTrue(TEXT("roster displays the applied host policy"), UCommonSessionSubsystem::GetVisibility(Settings) == Access);
        const bool bPublic = Access == EAccess::Public;
        TestEqual(TEXT("restricted worlds stay unlisted"), Settings.bShouldAdvertise, bPublic);
        TestEqual(TEXT("restricted worlds have no public seats"), Settings.NumPublicConnections, bPublic ? Capacity : 0);
        TestEqual(TEXT("capacity survives changes of policy"), Settings.NumPrivateConnections + Settings.NumPublicConnections, Capacity);
        TestEqual(TEXT("only friends can use presence in a friends game"),
            Settings.bAllowJoinViaPresenceFriendsOnly, Access == EAccess::Friends);
        if (Access == EAccess::Invitation) TestFalse(TEXT("invitation games disable join via presence"), Settings.bAllowJoinViaPresence);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicMenuRouteTest,
    "Mythic.Content.MenuRoutes",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMenuRouteTest::RunTest(const FString &Parameters) {
    TArray<const UMythicMenuShell *> Shells;
    GatherAuthoredDefaults(Shells);
    if (!TestTrue(TEXT("the project has a menu shell to check - an empty scan would pass for the wrong reason"),
                  Shells.Num() > 0)) {
        return false;
    }

    int32 TotalPages = 0;
    for (const UMythicMenuShell *Shell : Shells) {
        TestTrue(*FString::Printf(TEXT("%s owns the pushed screen Back action"), *Shell->GetName()),
                 IsAuthoredBackHandler(Shell));
        const auto *Tree = CastChecked<UWidgetBlueprintGeneratedClass>(Shell->GetClass())->GetWidgetTreeArchetype();
        const auto *Chapters = Tree ? Cast<UScaleBox>(Tree->FindWidget(TEXT("PageChaptersFit"))) : nullptr;
        TestTrue(TEXT("Global tabs fit by width and keep their space between pages"), Chapters
            && Chapters->GetStretch() == EStretch::ScaleToFitX && Chapters->GetStretchDirection() == EStretchDirection::DownOnly);
        TSet<FName> SeenHere;
        for (const FMythicMenuPage &Page : Shell->GetPages()) {
            ++TotalPages;
            const FString Where = FString::Printf(TEXT("%s page '%s'"), *Shell->GetName(), *Page.PageId.ToString());

            TestFalse(*FString::Printf(TEXT("%s has an id"), *Where), Page.PageId.IsNone());

            const UCommonActivatableWidget *PageDefaults =
                Page.PageClass ? Page.PageClass->GetDefaultObject<UCommonActivatableWidget>() : nullptr;
            TestTrue(Where + TEXT(" keeps focus even without a selectable entry"), PageDefaults && PageDefaults->IsFocusable());
            TestNotNull(*FString::Printf(TEXT("%s has loadable defaults"), *Where), PageDefaults);
            TestFalse(
                *FString::Printf(TEXT("%s leaves Back ownership with its pushed menu shell"), *Where),
                IsAuthoredBackHandler(PageDefaults));

            // Two pages sharing an id means one of them is unreachable, and which one is an ordering accident.
            TestFalse(*FString::Printf(TEXT("%s id is not a duplicate"), *Where), SeenHere.Contains(Page.PageId));
            SeenHere.Add(Page.PageId);
            // A tab reading one word while its id says another is the defect that started #127: the strip said
            // Sockets and the page id said Runes, so the page opened was never the page named.
            if (!Page.TabLabel.IsEmpty() && !Page.PageId.IsNone()) {
                const FString Label = Page.TabLabel.ToString().Replace(TEXT(" "), TEXT(""));
                TestTrue(*FString::Printf(TEXT("%s label '%s' names its id"), *Where, *Page.TabLabel.ToString()),
                         Label.Equals(Page.PageId.ToString(), ESearchCase::IgnoreCase));
            }
        }
    }

    TArray<const UMythicHUDLayout *> Layouts;
    GatherAuthoredDefaults(Layouts);
    if (!TestTrue(TEXT("the project has a HUD layout to check"), Layouts.Num() > 0)) {
        return false;
    }
    for (const TCHAR *Window : {TEXT("StorageMenuClass"), TEXT("VendorMenuClass"), TEXT("StationMenuClass"), TEXT("EscapeMenuClass")}) {
        const auto *Menu = CastField<FClassProperty>(UMythicHUDLayout::StaticClass()->FindPropertyByName(Window));
        if (!TestNotNull(*FString::Printf(TEXT("%s loads with the HUD"), Window), Menu)) return false;
        for (const UMythicHUDLayout *Layout : Layouts) {
            TestNotNull(*FString::Printf(TEXT("%s sets %s"), *Layout->GetName(), Window), Menu->GetObjectPropertyValue_InContainer(Layout));
        }
    }

    TestTrue(TEXT("the shell has pages"), TotalPages > 0);
    return true;
}

namespace {
int32 CountAuthoredMapping(const UInputMappingContext *Context, const FName ActionName, const FKey Key) {
    if (!Context) {
        return 0;
    }

    int32 MatchingMappings = 0;
    for (const FEnhancedActionKeyMapping &Mapping : Context->GetMappings()) {
        if (Mapping.Action && Mapping.Action->GetFName() == ActionName && Mapping.Key == Key) {
            ++MatchingMappings;
        }
    }
    return MatchingMappings;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLookDeviceTest, "Mythic.Arch.UI.LookDevice",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicLookDeviceTest::RunTest(const FString &) {
    using Look = UMythicLookInputModifier;
    TestFalse(TEXT("Recentering the cursor on a device change cannot turn the camera"),
        Look::IsPhysicalLook(FVector2D(-132543528., -132543528.), true));
    TestTrue(TEXT("Both stick axes retain their full travel"), Look::IsPhysicalLook(FVector2D(1., -1.), true));
    TestFalse(TEXT("A single warped axis is discarded"), Look::IsPhysicalLook(FVector2D(0., 1.01), true));
    TestTrue(TEXT("A real mouse sweep can traverse many pixels"), Look::IsPhysicalLook(FVector2D(120., -48.), false));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicMenuAndInventoryInputContractTest,
    "Mythic.Content.MenuAndInventoryInputContract",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMenuAndInventoryInputContractTest::RunTest(const FString &Parameters) {
    FString DefaultInput;
    const FString DefaultInputPath = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("DefaultInput.ini"));
    if (!TestTrue(TEXT("DefaultInput.ini can be read"),
                  FFileHelper::LoadFileToString(DefaultInput, *DefaultInputPath))) {
        return false;
    }

    const TCHAR *ForbiddenDirectPageActions[] = {
        TEXT("UI.Action.Inventory"),
        TEXT("UI.Action.Character"),
        TEXT("UI.Action.Crafting"),
        TEXT("UI.Action.Proficiencies"),
        TEXT("UI.Action.Map"),
        TEXT("UI.Action.Journal"),
        TEXT("UI.Action.Witchcraft"),
        TEXT("UI.Action.Powers"),
        TEXT("UI.Action.Sockets"),
        TEXT("UI.Action.Settings"),
    };
    for (const TCHAR *ActionTag : ForbiddenDirectPageActions) {
        TestFalse(*FString::Printf(TEXT("%s has no direct CommonUI key mapping"), ActionTag),
                  DefaultInput.Contains(FString::Printf(TEXT("ActionTag=%s,"), ActionTag),
                                        ESearchCase::CaseSensitive));
    }
    const UMythicControlsSettings *ControlsSettings = GetDefault<UMythicControlsSettings>();
    const FMythicControlBinding *MenuBinding = ControlsSettings->Find(EMythicControl::CharacterMenu);
    if (TestNotNull(TEXT("the character menu control exists"), MenuBinding)) {
        TestEqual(TEXT("Tab opens the character menu"), MenuBinding->Keyboard, EKeys::Tab);
        TestEqual(TEXT("View opens the character menu"), MenuBinding->Gamepad, EKeys::Gamepad_Special_Left);
    }
    const FMythicControlBinding *PrimaryBinding = ControlsSettings->Find(EMythicControl::Primary);
    if (TestNotNull(TEXT("the primary gameplay control exists"), PrimaryBinding)) {
        TestEqual(TEXT("left mouse triggers the primary gameplay control"), PrimaryBinding->Keyboard, EKeys::LeftMouseButton);
        TestEqual(TEXT("right trigger activates the primary gameplay control"), PrimaryBinding->Gamepad, EKeys::Gamepad_RightTrigger);
    }
    const FMythicControlBinding *CameraBinding = ControlsSettings->Find(EMythicControl::CameraMode);
    if (TestNotNull(TEXT("the camera perspective control exists"), CameraBinding)) {
        TestEqual(TEXT("C changes camera perspective"), CameraBinding->Keyboard, EKeys::C);
    }

    const UInputMappingContext *DefaultContext = LoadObject<UInputMappingContext>(
        nullptr, TEXT("/Game/Mythic/Player/Input/IMC_Default.IMC_Default"));
    const UInputMappingContext *CameraContext = LoadObject<UInputMappingContext>(
        nullptr, TEXT("/Game/Mythic/Player/Input/IMC_Camera.IMC_Camera"));
    const UInputMappingContext *InventoryContext = LoadObject<UInputMappingContext>(
        nullptr, TEXT("/Game/Mythic/Player/Input/IMC_CharacterInventory.IMC_CharacterInventory"));
    const auto *TradeContext = LoadObject<UInputMappingContext>(
        nullptr, TEXT("/Game/Mythic/Player/Input/IMC_InspectItem.IMC_InspectItem"));
    const auto *GlobalTabs = LoadObject<UInputMappingContext>(
        nullptr, TEXT("/Game/Mythic/Player/Input/Actions/UI/IMC_UI_Tabs.IMC_UI_Tabs"));
    if (!TestNotNull(TEXT("the shared trade and storage context exists"), TradeContext)
        || !TestNotNull(TEXT("the global tab context exists"), GlobalTabs)
        || !TestNotNull(TEXT("the gameplay mapping context exists"), DefaultContext)
        || !TestNotNull(TEXT("the camera mapping context exists"), CameraContext)
        || !TestNotNull(TEXT("the character-inventory mapping context exists"), InventoryContext)) {
        return false;
    }

    for (const FEnhancedActionKeyMapping &Mapping : DefaultContext->GetMappings()) {
        TestFalse(TEXT("the gameplay context does not reopen inventory directly"),
                  Mapping.Action && Mapping.Action->GetFName() == TEXT("IA_Inventory"));
        TestFalse(TEXT("C is reserved out of the gameplay context"), Mapping.Key == EKeys::C);
    }
    TestEqual(TEXT("the static gameplay context leaves left mouse primary to the control profile"),
              CountAuthoredMapping(DefaultContext, TEXT("IA_PrimaryAction"), EKeys::LeftMouseButton), 0);
    TestEqual(TEXT("the static gameplay context leaves right trigger primary to the control profile"),
              CountAuthoredMapping(DefaultContext, TEXT("IA_PrimaryAction"), EKeys::Gamepad_RightTrigger), 0);
    TestEqual(TEXT("the static camera context leaves C to the control profile"),
              CountAuthoredMapping(CameraContext, TEXT("IA_SwitchCamera"), EKeys::C), 0);

    IAssetRegistry &Registry =
        FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TArray<FName> LegacyInventoryContextReferencers;
    Registry.GetReferencers(
        TEXT("/Game/Mythic/Player/Input/IMC_Inventory"),
        LegacyInventoryContextReferencers);
    for (const FName Referencer : LegacyInventoryContextReferencers) {
        AddError(FString::Printf(
            TEXT("legacy global IMC_Inventory is still activated or referenced by %s"),
            *Referencer.ToString()));
    }
    TestEqual(TEXT("the retired global inventory mapping context has no referencers"),
              LegacyInventoryContextReferencers.Num(), 0);

    struct FExpectedInventoryMapping {
        FName ActionName;
        FKey Key;
    };
    const FExpectedInventoryMapping ExpectedMappings[] = {
        {TEXT("IA_InventoryPrimary"), EKeys::Enter},
        {TEXT("IA_InventoryPrimary"), EKeys::Gamepad_FaceButton_Bottom},
        {TEXT("IA_InventoryCompare"), EKeys::LeftShift},
        {TEXT("IA_InventorySocket"), EKeys::G},
        {TEXT("IA_InventorySocket"), EKeys::Gamepad_RightStick_Right},
        {TEXT("IA_InventoryDrop"), EKeys::Delete},
        {TEXT("IA_InventoryCompare"), EKeys::Gamepad_FaceButton_Top},
        {TEXT("IA_InventoryPreviousCategory"), EKeys::LeftBracket},
        {TEXT("IA_InventoryPreviousCategory"), EKeys::Gamepad_LeftTrigger},
        {TEXT("IA_InventoryNextCategory"), EKeys::RightBracket},
        {TEXT("IA_InventoryNextCategory"), EKeys::Gamepad_RightTrigger},
        {TEXT("IA_InventorySort"), EKeys::R},
        {TEXT("IA_InventorySort"), EKeys::Gamepad_RightStick_Left},
        {TEXT("IA_InventoryMove"), EKeys::M},
        {TEXT("IA_InventoryMove"), EKeys::Gamepad_LeftThumbstick},
        {TEXT("IA_InventoryActions"), EKeys::J},
        {TEXT("IA_InventoryActions"), EKeys::Gamepad_FaceButton_Left},
        {TEXT("IA_InventoryDrop"), EKeys::Gamepad_RightThumbstick},
    };
    TestEqual(TEXT("the page-local inventory context has no hidden mappings"),
              InventoryContext->GetMappings().Num(), static_cast<int32>(UE_ARRAY_COUNT(ExpectedMappings)));
    for (const FExpectedInventoryMapping &Expected : ExpectedMappings) {
        TestEqual(
            *FString::Printf(TEXT("%s is mapped once to %s"),
                             *Expected.ActionName.ToString(), *Expected.Key.ToString()),
            CountAuthoredMapping(InventoryContext, Expected.ActionName, Expected.Key), 1);
        if (Expected.ActionName == TEXT("IA_InventoryPreviousCategory") || Expected.ActionName == TEXT("IA_InventoryNextCategory")
            || Expected.ActionName == TEXT("IA_InventorySort")) {
            TestEqual(*FString::Printf(TEXT("trade preserves %s on %s"), *Expected.ActionName.ToString(), *Expected.Key.ToString()),
                CountAuthoredMapping(TradeContext, Expected.ActionName, Expected.Key), 1);
        }
    }
    const FExpectedInventoryMapping Global[] = {
        {TEXT("IA_UI_PreviousTab"), EKeys::Q},
        {TEXT("IA_UI_NextTab"), EKeys::E},
        {TEXT("IA_UI_PreviousTab"), EKeys::Gamepad_LeftShoulder},
        {TEXT("IA_UI_NextTab"), EKeys::Gamepad_RightShoulder},
    };
    for (const auto &Tab : Global) {
        TestEqual(*FString::Printf(TEXT("global page action uses %s"), *Tab.Key.ToString()),
            CountAuthoredMapping(GlobalTabs, Tab.ActionName, Tab.Key), 1);
        for (const auto *Context : {InventoryContext, TradeContext}) {
            TestFalse(*FString::Printf(TEXT("%s leaves %s for global tabs"), *Context->GetName(), *Tab.Key.ToString()),
                Context->GetMappings().ContainsByPredicate([&Tab](const auto &Mapping) { return Mapping.Key == Tab.Key; }));
        }
    }
    return true;
}

namespace {
// The picker and page keep their authored knobs protected, so the test reads them the way the editor does.
bool MenuRoute_ReadClassIsSet(const UObject *Object, const FName Name) {
    const FClassProperty *Property = FindFProperty<FClassProperty>(Object->GetClass(), Name);
    return Property && Property->GetPropertyValue_InContainer(Object) != nullptr;
}

FSoftObjectPtr MenuRoute_ReadSoftObject(const UObject *Object, const FName Name) {
    const FSoftObjectProperty *Property = FindFProperty<FSoftObjectProperty>(Object->GetClass(), Name);
    return Property ? Property->GetPropertyValue_InContainer(Object) : FSoftObjectPtr();
}

FGameplayTag MenuRoute_ReadTag(const UObject *Object, const FName Name) {
    const FStructProperty *Property = FindFProperty<FStructProperty>(Object->GetClass(), Name);
    if (!Property || Property->Struct != FGameplayTag::StaticStruct()) {
        return FGameplayTag();
    }
    return *Property->ContainerPtrToValuePtr<FGameplayTag>(Object);
}

int64 MenuRoute_ReadEnumValue(const UObject *Object, const FName Name) {
    const FProperty *Property = FindFProperty<FProperty>(Object->GetClass(), Name);
    if (const FEnumProperty *Enum = CastField<FEnumProperty>(Property)) {
        return Enum->GetUnderlyingProperty()->GetSignedIntPropertyValue(Enum->ContainerPtrToValuePtr<void>(Object));
    }
    if (const FByteProperty *Byte = CastField<FByteProperty>(Property)) {
        return Byte->GetPropertyValue_InContainer(Object);
    }
    return -1;
}

int32 MenuRoute_ReadInt(const UObject *Object, const FName Name) {
    const FIntProperty *Property = FindFProperty<FIntProperty>(Object->GetClass(), Name);
    return Property ? Property->GetPropertyValue_InContainer(Object) : INDEX_NONE;
}

bool MenuRoute_ContextMapsAction(const UInputMappingContext *Context, const UObject *Action) {
    if (!Context || !Action) {
        return false;
    }
    for (const FEnhancedActionKeyMapping &Mapping : Context->GetMappings()) {
        if (Mapping.Action.Get() == Action) {
            return true;
        }
    }
    return false;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLocalNameTest,
    "Mythic.Arch.UI.CharacterName", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicLocalNameTest::RunTest(const FString &) {
    const int32 Limit = UMythicPersistenceSettings::Get().MaxCharacterNameLength;
    if (!TestTrue(TEXT("A character can be named"), Limit > 0)) return false;
    const auto Valid = [](const FString &Text) { return UMythicSaveGameSubsystem::LocalNameError(Text).IsEmpty(); };
    const FString Full = FString::ChrN(Limit, TEXT('a'));
    TestTrue(TEXT("Trim the edges before counting"), Valid(TEXT("  ") + Full + TEXT("  ")));
    TestTrue(TEXT("A final combining accent fits"), Valid(Full + TEXT("\u0301")));
    TestFalse(TEXT("An extra letter after the accent exceeds the limit"), Valid(Full + TEXT("\u0301a")));
    TestFalse(TEXT("No empty names"), Valid(TEXT("   ")));
    TestFalse(TEXT("Pasted control characters are refused"), Valid(TEXT("a\t")));
    TestFalse(TEXT("An accent alone has no base"), Valid(TEXT("\u0301")));
    TestFalse(TEXT("An invisible separator cannot form a name"), Valid(TEXT("\u200b")));
    TestFalse(TEXT("Joining marks alone cannot form a name"), Valid(TEXT("\u200c\u200d")));
    TestFalse(TEXT("A line separator cannot break the roster"), Valid(TEXT("a\u2028")));
    TestFalse(TEXT("A pasted override cannot reverse the level beside the name"), Valid(TEXT("a\u202e")));
    TestTrue(TEXT("A letter with a vowel mark is visible"), Valid(TEXT("\u0646\u064f")));
    if (Limit >= 3) {
        TestTrue(TEXT("A space inside the name is allowed"), Valid(TEXT("A B")));
        TestTrue(TEXT("A word can include an intentional break between letters"), Valid(TEXT("\u0646\u200c\u0627")));
        TestTrue(TEXT("Conjuncts can use a joiner"), Valid(TEXT("\u0915\u094d\u200d\u0937")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLensTest, "Mythic.UI.Portrait.AuthoredSkeletons",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicLensTest::RunTest(const FString &) {
    TArray<const UMythicAppearanceWidget *> Rooms;
    GatherAuthoredDefaults(Rooms);
    const auto *Catalog = UMythicAppearanceCatalog::Get();
    if (!TestTrue(TEXT("Living portrait and body choices"), Rooms.Num() == 1 && Catalog && !Catalog->Frames.IsEmpty())) return false;
    const auto &Lens = Rooms[0]->Lens;
    if (!TestTrue(TEXT("Framing has a usable range"), Lens.ZoomSteps > 0 && Lens.BodyFill > 0.f && Lens.BodyFill < 1.f
        && Lens.ZoomSeconds > 0.f && Lens.FieldOfView > 0.f && Lens.FieldOfView < 90.f && Lens.EyeLine > 0.f)) return false;
    for (const auto &Frame : Catalog->Frames) {
        auto Recipe = Catalog->DefaultRecipe;
        Recipe.Frame = Frame.Id;
        Recipe.Head = Frame.HeadId;
        FMythicAppearancePublicState Outfit;
        if (!TestTrue(TEXT("The creation outfit resolves"), Catalog->ResolveOutfit(Recipe, {}, Outfit))) continue;
        const USkeletalMesh *Mesh = nullptr;
        for (const auto &Piece : Outfit.Parts) {
            const auto *Part = Catalog->FindPart(Piece.Part);
            if (Part && Part->Region == FName(TEXT("Head"))) {
                Mesh = Part->Mesh.LoadSynchronous();
                break;
            }
        }
        if (!TestNotNull(TEXT("The fitted head is loadable"), Mesh)) continue;
        const auto &Rig = Mesh->GetRefSkeleton();
        const int32 Head = Rig.FindBoneIndex(Lens.Head);
        const int32 Left = Rig.FindBoneIndex(Lens.LeftEye);
        const int32 Right = Rig.FindBoneIndex(Lens.RightEye);
        if (!TestTrue(Frame.Id.ToString(), Head != INDEX_NONE && Left != INDEX_NONE && Right != INDEX_NONE && Left != Right)) continue;
        const FVector Pivot = Rig.GetBoneAbsoluteTransform(Head).GetLocation();
        const double Eyes = (Rig.GetBoneAbsoluteTransform(Left).GetLocation().Z + Rig.GetBoneAbsoluteTransform(Right).GetLocation().Z) * .5;
        if (!TestTrue(TEXT("Eyes sit above the ground"), Eyes > 0.)) continue;
        const auto Standing = Lens.Compose(Pivot, Eyes, 0.f);
        TestTrue(TEXT("The full view leaves ground below the feet"), Standing.Focus.Z < Standing.Height * .5);
        const auto& Feet = FMythicCorpseConfig::Get().Bones;
        for (FName Bone : {Feet.LeftFoot, Feet.RightFoot}) {
            const int32 Index = Rig.FindBoneIndex(Bone);
            if (!TestTrue(Bone.ToString(), Index != INDEX_NONE)) continue;
            const FVector Ankle = Rig.GetBoneAbsoluteTransform(Index).GetLocation().RotateAngleAxis(-90., FVector::UpVector);
            const auto Project = [&](const FMythicPortraitView& View, const FVector& Direction) {
                const float Width = View.Height * .75f;
                const float Distance = Width * .5f / FMath::Tan(FMath::DegreesToRadians(Lens.FieldOfView * .5f));
                return View.FloorUV(Ankle, Direction, Width, Distance);
            };
            const auto Front = Project(Standing, FVector::ForwardVector);
            const auto Back = Project(Standing, -FVector::ForwardVector);
            const auto Close = Project(Lens.Compose(Pivot, Eyes, Lens.ZoomSteps), FVector::ForwardVector);
            TestTrue(TEXT("A foot and its contact cross sides together"),
                (Front.X - .5f) * (Back.X - .5f) < 0.f && Front.Y < 1.f && Back.Y < 1.f && Close.Y > 1.f);
        }
        float Last = TNumericLimits<float>::Max();
        for (int32 Step = -1; Step <= Lens.ZoomSteps + 1; ++Step) {
            const auto View = Lens.Compose(Pivot, Eyes, Step);
            TestTrue(TEXT("A closer step magnifies the figure"), View.Height > 0.f && View.Height < Last);
            Last = View.Height;
            const double Top = View.Focus.Z + View.Height * .5;
            TestTrue(TEXT("Eyes and crown stay in view"), Top + UE_KINDA_SMALL_NUMBER >= Eyes + Lens.Crown && Top - View.Height < Eyes);
            if (Step >= Lens.ZoomSteps) {
                TestTrue(TEXT("The close view follows this head"), FMath::IsNearlyEqual((Top - Eyes) / View.Height,
                    static_cast<double>(Lens.EyeLine), static_cast<double>(UE_KINDA_SMALL_NUMBER)));
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAppearanceLayoutTest,
    "Mythic.Arch.UI.FittingRoom", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicAppearanceLayoutTest::RunTest(const FString &) {
    TArray<const UMythicCharacterPageWidget *> Pages;
    GatherAuthoredDefaults(Pages);
    if (!TestFalse(TEXT("Gear has a page"), Pages.IsEmpty())) return false;
    TArray<const UMythicTitleScreen *> Titles;
    GatherAuthoredDefaults(Titles);
    if (!TestEqual(TEXT("The title has one first arrival"), Titles.Num(), 1)) return false;
    const auto *Title = CastChecked<UWidgetBlueprintGeneratedClass>(Titles[0]->GetClass())->GetWidgetTreeArchetype();
    const auto *Creator = Cast<UMythicAppearanceWidget>(Title->FindWidget(TEXT("Creator")));
    if (!TestNotNull(TEXT("Start with a name and a live model"), Creator)) return false;
    const auto *Catalog = UMythicAppearanceCatalog::Get();
    if (!TestNotNull(TEXT("Appearance names come from the appearance catalogue"), Catalog)) return false;
    for (const auto &Frame : Catalog->Frames) TestTrue(Frame.Id.ToString(), Frame.Label.ShouldGatherForLocalization());
    for (const auto &Dye : Catalog->Palettes) TestTrue(Dye.Id.ToString(), Dye.Label.ShouldGatherForLocalization());
    for (const auto &Part : Catalog->Parts) {
        for (const auto &Binding : Part.Materials) {
            TestTrue(Part.Id.ToString(), Binding.Label.ShouldGatherForLocalization());
        }
    }
    for (const auto *Page : Pages) {
        const auto *Room = MenuRoute_WidgetClass(Page, TEXT("AppearanceClass"));
        if (!TestNotNull(TEXT("Gear opens an authored fitting room"), Room)) return false;
        const auto *Choice = MenuRoute_WidgetClass(Room->GetDefaultObject(), TEXT("ChoiceClass"));
        if (!TestNotNull(TEXT("The fitting room has a selector"), Choice)) return false;
        const auto *Sample = MenuRoute_WidgetClass(Choice->GetDefaultObject(), TEXT("SampleClass"));
        if (!TestNotNull(TEXT("The selector has a direct dye choice"), Sample)) return false;

        const auto *Layout = Room->GetWidgetTreeArchetype();
        const auto *Looks = Layout->FindWidget(TEXT("Choices"));
        const auto *Features = Layout->FindWidget(TEXT("Features"));
        TestTrue(TEXT("The two lists occupy the same space when fading between them"), Looks && Features
            && Cast<UOverlay>(Looks->GetParent()) && Features->GetParent() == Looks->GetParent()
            && Features->GetParent()->GetParent() == Layout->FindWidget(TEXT("ChoiceScroll")));
        TestTrue(TEXT("Character creation and Gear share the same fitting room"), Creator->GetClass() == Room);
        TestTrue(TEXT("The name, random look and light have their own controls"),
            Layout->FindWidget(TEXT("NewName")) && Layout->FindWidget(TEXT("Randomise")) && Layout->FindWidget(TEXT("LightChoice")));
        const auto *LightSlot = Cast<USizeBox>(Layout->FindWidget(TEXT("LightSpan")));
        const auto *LightButton = Layout->FindWidget(TEXT("LightChoice"));
        const auto *LightClass = LightButton ? Cast<UWidgetBlueprintGeneratedClass>(LightButton->GetClass()) : nullptr;
        const auto *ButtonTree = LightClass ? LightClass->GetWidgetTreeArchetype() : nullptr;
        const auto *Touch = ButtonTree ? Cast<USizeBox>(ButtonTree->FindWidget(TEXT("OptionTouch"))) : nullptr;
        const auto *Sign = ButtonTree ? Cast<UCommonTextBlock>(ButtonTree->FindWidget(TEXT("Sign"))) : nullptr;
        TestTrue(TEXT("A longer light name fits within a stable target"),
            LightSlot && LightSlot->GetWidthOverride() > 0.f && Touch && Touch->GetHeightOverride() > 0.f
            && Sign && !Sign->GetAutoWrapText() && ButtonTree->FindWidget(TEXT("CaptionFit")));
        const auto *Design = Room->GetDefaultObject<UMythicAppearanceWidget>();
        TestFalse(TEXT("A preview before possession has a body to animate"), Design->StartingBody.IsNull());
        const auto *Picture = Cast<UImage>(Layout->FindWidget(TEXT("PreviewImage")));
        const auto *Portrait = Picture ? Cast<UMaterialInterface>(Picture->GetBrush().GetResourceObject()) : nullptr;
        float Weight = 0.f;
        TestTrue(TEXT("The standing view starts without shoulder shading"), Portrait && !Design->CloseParameter.IsNone()
            && Portrait->GetScalarParameterValue(Design->CloseParameter, Weight) && FMath::IsNearlyZero(Weight));
        FLinearColor Contacts;
        TestTrue(TEXT("Both footprints start outside the image before a pose is available"),
            Portrait && !Design->FootprintParameter.IsNone()
            && Portrait->GetVectorParameterValue(Design->FootprintParameter, Contacts)
            && Contacts.G < 0.f && Contacts.A < 0.f);
        const auto *Busy = Cast<UMythicClothImage>(Layout->FindWidget(TEXT("PreviewBusy")));
        TestTrue(TEXT("The loading mark shares the model area without resizing it"), Busy && Picture
            && Busy->GetParent() == Layout->FindWidget(TEXT("Model")) && Busy->GetBrush().GetResourceObject());
        TestTrue(TEXT("The fill faces the head when the viewer turns"),
            FVector::DotProduct(Design->Lens.FillFromView.Vector(), FVector::ForwardVector) > 0.);
        TestTrue(TEXT("Day, dusk and night light are available"), Design->Lighting.Num() >= 3);
        for (const auto& Light : Design->Lighting) {
            TestTrue(TEXT("Each light has a translatable name"), Light.Label.ShouldGatherForLocalization());
            TestTrue(TEXT("The shaded eye keeps some light"), Light.Fill > 0.f && Light.Bounce.GetLuminance() > 0.f);
        }

        TSet<FName> Names;
        for (const auto& Group : Design->Sections) {
            TestTrue(TEXT("Each section has a name and controls"), Group.Label.ShouldGatherForLocalization() && !Group.Fields.IsEmpty());
            for (const auto& Field : Group.Fields) {
                TestTrue(Field.Feature.ToString(), !Names.Contains(Field.Feature) && Field.Label.ShouldGatherForLocalization()
                    && FindFProperty<FFloatProperty>(FMythicBodyShape::StaticStruct(), Field.Feature));
                Names.Add(Field.Feature);
            }
        }
        for (TFieldIterator<FFloatProperty> Member(FMythicBodyShape::StaticStruct()); Member; ++Member) {
            TestTrue(Member->GetName() + TEXT(" has a control"), Names.Contains(Member->GetFName()));
        }
        if (!TestTrue(TEXT("A local slider is authored"), Design->SliderClass != nullptr)) return false;
        TStrongObjectPtr<UMythicSettingRowBase> Slider(NewObject<UMythicSettingRowBase>(GetTransientPackage(), Design->SliderClass));
        if (!TestTrue(TEXT("The slider binds"), Slider->Initialize())) return false;
        FMythicSettingDefinition Field;
        Field.SourceName = GET_MEMBER_NAME_CHECKED(FMythicBodyShape, Cheeks);
        Field.Control = EMythicSettingControl::Slider;
        Field.MinValue = -1.f;
        Field.MaxValue = 1.f;
        float Shape = 0.f;
        int32 Writes = 0;
        Slider->SetLocalSlider(Field, -.5f, -.5f, FMythicNumberSample::CreateLambda([&](float Value, bool bCommit) {
            Shape = Value;
            if (bCommit) ++Writes;
        }));
        Slider->DragPointer = 0;
        Slider->PreviewNormalised(.75f);
        TestEqual(TEXT("A drag previews without accepting"), Shape, .5f);
        Slider->EndDrag();
        TestEqual(TEXT("Capture loss restores the beginning of the drag"), Shape, -.5f);
        TestEqual(TEXT("An interrupted preview stages nothing"), Writes, 0);
        Slider->DragPointer = 0;
        Slider->PreviewNormalised(.25f);
        Slider->SetNormalisedValue(.75f);
        Slider->EndDrag();
        TestEqual(TEXT("A release takes the final position"), Shape, .5f);
        TestEqual(TEXT("One release changes the draft once"), Writes, 1);
        Slider->Local.Reset();
        const auto *Left = Layout->FindWidget(TEXT("TurnLeft"));
        const auto *Right = Layout->FindWidget(TEXT("TurnRight"));
        TestTrue(TEXT("Turn signs point in opposite directions"), Left && Right
            && Left->GetRenderTransform().Scale.X * Right->GetRenderTransform().Scale.X < 0.f);
        const auto *Caption = Cast<USizeBox>(Layout->FindWidget(TEXT("ToolCaption")));
        TestTrue(TEXT("An empty hint keeps its space below the viewing tools"),
            Caption && Cast<UOverlay>(Caption->GetContent()) && Caption->GetMinDesiredHeight() > 0.f);
        const auto *Fit = Picture ? Cast<USizeBox>(Picture->GetParent()) : nullptr;
        TestTrue(TEXT("The live portrait retains its capture ratio when resized"),
            Fit && Cast<UScaleBox>(Fit->GetParent()) && Fit->IsWidthOverride() && Fit->IsHeightOverride()
            && Fit->GetHeightOverride() > 0.f && Fit->GetWidthOverride() * 4 == Fit->GetHeightOverride() * 3);
        TestTrue(TEXT("Back can return to editing without accepting a dye"),
            Layout->FindWidget(TEXT("KeepEditing")) && Layout->FindWidget(TEXT("Discard"))
            && Layout->FindWidget(TEXT("SaveAndExit")));
        const auto *SampleTree = Sample->GetWidgetTreeArchetype();
        const auto *Spot = Cast<UImage>(SampleTree->FindWidget(TEXT("Dye")));
        const auto *Material = Spot ? Cast<UMaterialInterface>(Spot->GetBrush().GetResourceObject()) : nullptr;
        FLinearColor Tint;
        TestTrue(TEXT("The dye takes a palette colour, with a separate shape for selection"),
            Material && Material->GetVectorParameterValue(FName(TEXT("Swatch")), Tint)
            && SampleTree->FindWidget(TEXT("SelectedMark")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRunePickerContentTest,
    "Mythic.Content.RunePicker",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRunePickerContentTest::RunTest(const FString &Parameters) {
    TArray<const UMythicRunePickerWidget *> Pickers;
    GatherAuthoredDefaults(Pickers);
    TArray<const UMythicLoadoutPage *> Pages;
    GatherAuthoredDefaults(Pages);
    AddInfo(FString::Printf(TEXT("pickers: %d, pages: %d"), Pickers.Num(), Pages.Num()));
    if (!TestTrue(TEXT("the project has a rune picker to check - an empty scan would pass for the wrong reason"),
                  Pickers.Num() > 0)) {
        return false;
    }
    if (!TestTrue(TEXT("the project has a character page to check"), Pages.Num() > 0)) {
        return false;
    }

    TArray<const UInputMappingContext *> PageContexts;
    TArray<const UMythicCharacterPageWidget *> Hosts;
    GatherAuthoredDefaults(Hosts);
    TestFalse(TEXT("Gear owns the ability and rune input context"), Hosts.IsEmpty());
    for (const UMythicCharacterPageWidget *Page : Hosts) {
        TestFalse(TEXT("switching devices respects the current pocket instead of a stale focus target"), Page->AutoRestoresFocus());
        if (const FObjectProperty *Property = FindFProperty<FObjectProperty>(Page->GetClass(), TEXT("InputMapping"))) {
            if (const UInputMappingContext *Context = Cast<UInputMappingContext>(Property->GetObjectPropertyValue_InContainer(Page))) {
                PageContexts.Add(Context);
            }
        }
    }

    const FGameplayTag ModalLayer = FGameplayTag::RequestGameplayTag(TEXT("UI.Layer.Modal"), false);
    TestTrue(TEXT("UI.Layer.Modal is a registered tag"), ModalLayer.IsValid());

    for (const UMythicRunePickerWidget *Picker : Pickers) {
        const FString Where = Picker->GetName();
        TestTrue(*FString::Printf(TEXT("%s owns Back while it is the active root"), *Where),
                 IsAuthoredBackHandler(Picker));
        TestTrue(*FString::Printf(TEXT("%s is modal"), *Where), Picker->IsModal());
        TestTrue(*FString::Printf(TEXT("%s is pushed onto UI.Layer.Modal"), *Where),
                 MenuRoute_ReadTag(Picker, TEXT("PickerLayerTag")) == ModalLayer);
        const auto *Tree = CastChecked<UWidgetBlueprintGeneratedClass>(Picker->GetClass())->GetWidgetTreeArchetype();
        const auto *Runes = Tree ? Cast<UTileView>(Tree->FindWidget(TEXT("RuneList"))) : nullptr;
        TestTrue(*FString::Printf(TEXT("%s has an authored rune tile"), *Where), Runes && Runes->GetEntryWidgetClass());
        TestTrue(*FString::Printf(TEXT("%s has a SocketClass"), *Where), MenuRoute_ReadClassIsSet(Picker, TEXT("SocketClass")));
        TestEqual(*FString::Printf(TEXT("%s takes Menu input"), *Where),
                  MenuRoute_ReadEnumValue(Picker, TEXT("InputConfig")), static_cast<int64>(EMythicWidgetInputMode::Menu));

        const TCHAR *ActionNames[] = { TEXT("PrimaryAction"), TEXT("ActionsAction") };
        for (const TCHAR *ActionName : ActionNames) {
            const FSoftObjectPtr Soft = MenuRoute_ReadSoftObject(Picker, ActionName);
            const UObject *Action = Soft.IsNull() ? nullptr : Soft.LoadSynchronous();
            TestNotNull(*FString::Printf(TEXT("%s %s is set"), *Where, ActionName), Action);
            bool bMapped = false;
            for (const UInputMappingContext *Context : PageContexts) {
                bMapped |= MenuRoute_ContextMapsAction(Context, Action);
            }
            TestTrue(*FString::Printf(TEXT("%s %s is mapped in the character page's input context"), *Where,
                                      ActionName),
                     bMapped);
        }
    }

    const int32 MaxSlots = GetDefault<UMythicRuneComponent>()->MaxSlots;
    FGameplayTagContainer Categories = UGameplayTagsManager::Get().RequestGameplayTagChildren(
        FGameplayTag::RequestGameplayTag(TEXT("Rune.Category"), false));
    TestTrue(TEXT("Rune.Category has child tags to name"), Categories.Num() > 0);

    for (const UMythicLoadoutPage *Page : Pages) {
        const FString Where = Page->GetName();
        TestTrue(*FString::Printf(TEXT("%s has a SocketClass"), *Where), MenuRoute_ReadClassIsSet(Page, TEXT("SocketClass")));
        const auto *BP = Cast<UWidgetBlueprintGeneratedClass>(Page->GetClass());
        const auto *Tree = BP ? BP->GetWidgetTreeArchetype() : nullptr;
        if (!TestNotNull(TEXT("The Gear page has a layout"), Tree)) return false;
        const auto *Edit = Tree->FindWidget(TEXT("EditButton"));
        const auto *Overlay = Edit ? Cast<UOverlay>(Edit->GetParent()) : nullptr;
        const auto *Hit = Edit ? Cast<UOverlaySlot>(Edit->Slot) : nullptr;
        const auto *Name = Tree->FindWidget(TEXT("Txt_CharacterName"));
        const auto *Mirror = Cast<UImage>(Tree->FindWidget(TEXT("Mirror")));
        const auto *Level = Tree->FindWidget(TEXT("Txt_Level"));
        const auto *Lane = Overlay ? Cast<UHorizontalBoxSlot>(Overlay->Slot) : nullptr;
        TestTrue(TEXT("The entire name and mark open appearance"), Hit && Overlay && Name && Name->GetParent()
            && Name->GetParent()->GetParent() == Overlay && Mirror && Mirror->GetParent() == Name->GetParent()
            && Hit->GetHorizontalAlignment() == HAlign_Fill && Hit->GetVerticalAlignment() == VAlign_Fill
            && Overlay->GetChildAt(Overlay->GetChildrenCount() - 1) == Edit);
        TestTrue(TEXT("Level stays outside the name hit area"),
            Lane && Lane->GetSize().SizeRule == ESlateSizeRule::Fill && Level && Overlay->GetParent() == Level->GetParent());
        for (const FName Part : {FName("KitPreview"), FName("KitTitle"), FName("KitEffect"), FName("KitSymbol")}) {
            TestNotNull(*FString::Printf(TEXT("%s has %s"), *Where, *Part.ToString()), Tree ? Tree->FindWidget(Part) : nullptr);
        }
        TestTrue(*FString::Printf(TEXT("%s has a RunePickerClass"), *Where),
                 MenuRoute_ReadClassIsSet(Page, TEXT("RunePickerClass")));
        TestEqual(*FString::Printf(TEXT("%s draws one socket per rune slot"), *Where),
                  MenuRoute_ReadInt(Page, TEXT("SocketCount")), MaxSlots);

        // A category with no colour row draws white, which reads as "no category" on every socket that wears it.
        for (const FGameplayTag &Category : Categories) {
            const FMythicRuneCategoryColour *Row = Page->GetRuneCategoryColours().FindByPredicate(
                [&Category](const FMythicRuneCategoryColour &Entry) { return Entry.Category == Category; });
            TestNotNull(*FString::Printf(TEXT("%s colours %s"), *Where, *Category.ToString()), Row);
        }
    }
    return true;
}
