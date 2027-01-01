#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "CommonButtonBase.h"
#include "CommonTextBlock.h"
#include "Components/Button.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/EditableText.h"
#include "Components/ListView.h"
#include "Components/NamedSlot.h"
#include "Components/ScrollBox.h"
#include "Engine/Texture2D.h"
#include "Components/VerticalBoxSlot.h"
#include "Materials/MaterialInterface.h"
#if WITH_EDITOR
#include "AssetRegistry/AssetRegistryModule.h"
#include "Materials/Material.h"
#include "Engine/Blueprint.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Materials/MaterialExpressionCustom.h"
#include "UObject/TextProperty.h"
#include "Materials/MaterialFunctionInterface.h"
#include "MaterialShared.h"
#include "Misc/App.h"
#include "RHIGlobals.h"
#endif
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicIdentitySettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UI/FrontEnd/MythicArrivalScreen.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIKit.h"
#include "UI/Widgets/MythicTextEntry.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundWave.h"
#include "UI/Settings/MythicUserSettings.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundNodeRandom.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Widgets/MythicButtonFeedback.h"
#include "UI/Controls/MythicControlGlyph.h"
#include "UObject/SoftObjectPath.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMythicLoadingScreenConfigurationTest,
	"Mythic.UI.LoadingScreen.Configuration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicLoadingScreenConfigurationTest::RunTest(const FString& Parameters)
{
	static const TCHAR* SettingsSection = TEXT("/Script/CommonLoadingScreen.CommonLoadingScreenSettings");
	static const TCHAR* ExpectedWidgetClass =
		TEXT("/Game/Mythic/UI/Widgets/LoadingScreen/WBP_LoadingScreen.WBP_LoadingScreen_C");

	FString ConfiguredWidgetClass;
	const bool bHasConfiguredWidget = GConfig != nullptr
		&& GConfig->GetString(SettingsSection, TEXT("LoadingScreenWidget"), ConfiguredWidgetClass, GGameIni);

	TestTrue(TEXT("CommonLoadingScreen has an explicit widget class in game configuration"), bHasConfiguredWidget);
	if (!bHasConfiguredWidget)
	{
		return false;
	}

	TestEqual(TEXT("The configured loading screen is the project-owned presentation"), ConfiguredWidgetClass,
		FString(ExpectedWidgetClass));

	int32 RedrawDuringPause = 1;
	TestTrue(TEXT("A blocking cell request preserves the painted viewport"), GConfig->GetInt(
		TEXT("ConsoleVariables"), TEXT("r.StreamingPauseWhenWorldRenderingDisabled"), RedrawDuringPause, GEngineIni)
		&& RedrawDuringPause == 0);

	const FSoftClassPath ConfiguredClassPath(ConfiguredWidgetClass);
	UClass* LoadedWidgetClass = ConfiguredClassPath.TryLoadClass<UUserWidget>();
	TestNotNull(TEXT("The configured loading-screen class resolves"), LoadedWidgetClass);
	if (LoadedWidgetClass)
	{
		TestTrue(TEXT("The configured class derives from UUserWidget"), LoadedWidgetClass->IsChildOf(UUserWidget::StaticClass()));
	}

	TArray<FString> AlwaysCookDirectories;
	const bool bHasPackagingSettings = GConfig->GetArray(
		TEXT("/Script/UnrealEd.ProjectPackagingSettings"),
		TEXT("DirectoriesToAlwaysCook"),
		AlwaysCookDirectories,
		GGameIni) > 0;
	const bool bLoadingPresentationAlwaysCooks = bHasPackagingSettings && AlwaysCookDirectories.ContainsByPredicate(
		[](const FString& DirectoryEntry)
		{
			return DirectoryEntry.Contains(TEXT("/Game/Mythic/UI/Widgets/LoadingScreen"));
		});
	TestTrue(TEXT("The config-selected widget and its soft presentation assets are always cooked"),
		bLoadingPresentationAlwaysCooks);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicButtonStateContract,
    "Mythic.Arch.UI.ButtonStateAndTravel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicButtonStateContract::RunTest(const FString &) {
    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
    const auto TreeOf = [](UClass *Type) -> const UWidgetTree * {
        const auto *Class = Cast<UWidgetBlueprintGeneratedClass>(Type);
        return Class ? Class->GetWidgetTreeArchetype() : nullptr;
    };
    const auto CheckButton = [&](UClass *Type) {
        const UWidgetTree *Tree = TreeOf(Type);
        if (!TestNotNull(TEXT("configured button is designer-authored"), Tree)) return;
        int32 Marks = 0;
        Tree->ForEachWidget([&](UWidget *Child) {
            const auto *Effect = Cast<UMythicButtonFeedback>(Child);
            if (!Effect) return;
            ++Marks;
            if (!Effect->FocusMark.IsNone()) {
                TestNotNull(TEXT("the focus mark resolves"), Tree->FindWidget(Effect->FocusMark));
            }
            if (Type->IsChildOf(UMythicBoundActionButton::StaticClass())) {
                TestTrue(TEXT("the action binding keeps its typeface on press"), Effect->ChoiceLabel.IsNone());
            } else if (!Effect->ChoiceLabel.IsNone()) {
                TestNotNull(TEXT("the choice label resolves"), Cast<UCommonTextBlock>(Tree->FindWidget(Effect->ChoiceLabel)));
            }
            const auto *Material = Cast<UMaterialInterface>(Effect->GetBrush().GetResourceObject());
            if (!TestNotNull(TEXT("button feedback has a material"), Material)) return;
            FLinearColor State;
            float Value;
            TestTrue(TEXT("focus, pointer and selection have separate channels"),
                Material->GetVectorParameterValue(Style.ButtonStateParameter, State));
            for (const FName Parameter : {Style.ClothPressParameter, Style.ButtonActivationParameter,
                    Style.ClothMotionParameter, Style.ClothFocusParameter}) {
                TestTrue(Parameter.ToString(), Material->GetScalarParameterValue(Parameter, Value));
            }
        });
        TestEqual(GetNameSafe(Type), Marks, 1);
    };
    CheckButton(Style.MenuButtonClass.LoadSynchronous());
    CheckButton(Style.ActionButtonClass.LoadSynchronous());

    FString Path;
    if (!GConfig->GetString(TEXT("/Script/CommonLoadingScreen.CommonLoadingScreenSettings"),
        TEXT("LoadingScreenWidget"), Path, GGameIni)) return false;
    auto *Type = FSoftClassPath(Path).TryLoadClass<UMythicTravelScreen>();
    if (!TestNotNull(TEXT("the travel layer receives changes from the loader"), Type)) return false;
    const UWidgetTree *Travel = TreeOf(Type);
    if (!TestNotNull(TEXT("travel has a widget tree"), Travel)) return false;
    const auto *Status = Cast<UCommonTextBlock>(Travel->FindWidget(TEXT("TravelState")));
    const auto *Destination = Cast<UCommonTextBlock>(Travel->FindWidget(TEXT("TravelDestination")));
    TestTrue(TEXT("travel has a fallback before a phase is known"), Status && !Status->GetText().IsEmpty());
    if (!Status || !TestNotNull(TEXT("the destination has its own line"), Destination)) return false;
    const auto *Block = Status->GetParent();
    const auto *Column = Block ? Cast<UHorizontalBoxSlot>(Block->Slot) : nullptr;
    TestTrue(TEXT("the label keeps its width across stage changes"), Column
        && Column->GetSize().SizeRule == ESlateSizeRule::Fill && Column->GetHorizontalAlignment() == HAlign_Fill);
    for (const UCommonTextBlock *Line : {Status, Destination}) {
        const auto *Slot = Cast<UVerticalBoxSlot>(Line->Slot);
        TestTrue(TEXT("a short stage cannot squeeze the next one"), Slot && Slot->GetHorizontalAlignment() == HAlign_Fill);
    }
    const auto *Socket = Cast<UNamedSlot>(Travel->FindWidget(TEXT("ConnectionSlot")));
    TestTrue(TEXT("The handshake command has an empty slot during a blocking load"), Socket && !Socket->HasAnyChildren());
    const auto *Command = Cast<UPanelWidget>(Travel->FindWidget(TEXT("ConnectionArea")));
    const auto *Wash = Cast<UImage>(Travel->FindWidget(TEXT("ConnectionWash")));
    TestTrue(TEXT("Only a pending handshake reveals the local wash and its command together"),
        Command && Command->GetVisibility() == ESlateVisibility::Collapsed && Socket && Wash
        && Wash->GetBrush().GetResourceObject() && Wash->GetParent() == Command && Socket->GetParent() == Command);
    const auto *Base = Cast<UImage>(Travel->FindWidget(TEXT("FirstLight")));
    TestTrue(TEXT("The first frame has a resident solid colour"),
        Base && !Base->GetBrush().GetResourceObject() && Base->GetColorAndOpacity().A == 1.f);
    const auto *Road = Cast<UImage>(Travel->FindWidget(TEXT("Crossing")));
    const UWidget *Motes = Travel->FindWidget(TEXT("Motes"));
    TestTrue(TEXT("The current and arrival mark move separately"), Road && Motes && Road != Motes);
    const auto *Marker = Travel->FindWidget(TEXT("Marker"));
    TestTrue(TEXT("Arrival dots leave with the caption without taking the cancel command"),
        Marker && Motes && Block && Motes->GetParent() && Motes->GetParent() == Block->GetParent()
        && Block->GetParent()->GetParent() == Marker && Command && Command->GetParent() != Marker);
    const auto *Light = Cast<UImage>(Motes);
    const auto *Source = Light ? Cast<UMaterialInterface>(Light->GetBrush().GetResourceObject()) : nullptr;
    float Rate = 0.f;
    float Depth = 0.f;
    TestTrue(TEXT("Reduced motion has a separate, adjustable change in light"),
        Source && Source->GetScalarParameterValue(FMaterialParameterInfo(TEXT("QuietLightRate")), Rate)
        && Source->GetScalarParameterValue(FMaterialParameterInfo(TEXT("QuietLightDepth")), Depth)
        && Rate >= 0.f && Rate <= .5f && Depth >= 0.f && Depth < 1.f);
    int32 Layers = 0;
    Travel->ForEachWidget([&](UWidget *Child) {
        TestFalse(TEXT("The blocking view has no user widget ticks or commands"),
            Child->IsA<UUserWidget>() || Child->IsA<UButton>());
        if (const auto *Text = Cast<UTextBlock>(Child)) {
            TestTrue(TEXT("only a destination and a phase"), Text == Status || Text == Destination);
        }
        const auto *Image = Cast<UImage>(Child);
        if (!Image) return;
        TestFalse(TEXT("No static art in the travel cover"), IsValid(Cast<UTexture2D>(Image->GetBrush().GetResourceObject())));
        const auto *Material = Cast<UMaterialInterface>(Image->GetBrush().GetResourceObject());
        if (!Material) return;
        FLinearColor Wind;
        TestFalse(TEXT("a travel status never carries a wind-driven hanging panel or ribbon"),
            Material->GetVectorParameterValue(Style.ClothWindViewParameter, Wind));
        float Motion;
        if (Child == Road || Child == Motes) {
            TestTrue(TEXT("Each moving layer honours reduced motion"),
                Material->GetScalarParameterValue(Style.ClothMotionParameter, Motion));
            ++Layers;
        }
    });
    TestEqual(TEXT("both layers are material images"), Layers, 2);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicArrivalScreenTest,
    "Mythic.Arch.UI.Arrival", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicArrivalScreenTest::RunTest(const FString &) {
    FMythicAbilityTestWorld Fixture;
    if (!Fixture.Start(*this)) return false;
    UWorld *World = Fixture.World;
    if (!World->AreActorsInitialized()) World->InitializeActorsForPlay(FURL());
    auto *Player = World->SpawnActor<AMythicPlayerController>();
    auto *State = World->SpawnActor<AMythicPlayerState>();
    auto *Body = World->SpawnActor<AMythicCharacter_Player>();
    if (!TestNotNull(TEXT("local controller"), Player) || !TestNotNull(TEXT("player state"), State)
        || !TestNotNull(TEXT("character"), Body)) return false;
    State->SetOwner(Player);
    Player->PlayerState = State;
    auto *Arrival = NewObject<UMythicArrivalScreen>(Player);
    Arrival->RegisterComponent();
    FString Reason;
    FText Status;
    const auto Waiting = [&] { return ILoadingProcessInterface::ShouldShowLoadingScreen(Arrival, Reason, Status); };
    TestTrue(TEXT("restoring the character"), Waiting());
    TestTrue(TEXT("a public status is separate from diagnostics"), !Status.IsEmpty() && Status.ToString() != Reason);
    const FText Restoring = Status;
    const double Allowance = GetDefault<UMythicAppearanceSettings>()->ArrivalOutfitSeconds;
    World->RealTimeSeconds += UMythicIdentitySettings::Get().ArrivalWarningSeconds + Allowance;
    TestTrue(TEXT("a slow join warning cannot admit a player without a body"), Waiting());
    Player->SetPawn(Body);
    TestEqual(TEXT("the outfit still has its own allowance"), Waiting(), Allowance > 0);
    if (Allowance > 0) TestFalse(TEXT("gear uses its own status"), Restoring.EqualTo(Status));
    World->RealTimeSeconds += Allowance;
    TestFalse(TEXT("missing clothes eventually let the player through"), Waiting());
    Player->SetPawn(nullptr);
    TestFalse(TEXT("later unpossession cannot reopen first arrival"), Waiting());

    State->SetIsOnlyASpectator(true);
    Arrival = NewObject<UMythicArrivalScreen>(Player);
    Arrival->RegisterComponent();
    TestFalse(TEXT("a refused login can show the reason without a pawn"), Waiting());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicInterfaceSoundTest,
    "Mythic.Arch.UI.InterfaceSound", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicInterfaceSoundTest::RunTest(const FString &Parameters) {
    const auto *Kit = UMythicUIKit::Get();
    if (!TestNotNull(TEXT("interface kit"), Kit)) return false;

    const auto &Bank = Kit->Audio;
    const auto *Gestures = StaticEnum<EMythicInterfaceSound>();
    const USoundClass *Channel = nullptr;
    const auto CheckTap = [this](const USoundWave &Wave) {
        TestTrue(Wave.GetName() + TEXT(" preserves the stereo recording without lossy compression"),
                 Wave.NumChannels == 2 && Wave.GetSoundAssetCompressionType() == ESoundAssetCompressionType::PCM);
    };
    TSet<const USoundBase *> Recordings;
    for (int32 Index = 0; Index < Gestures->NumEnums() - 1; ++Index) {
        const auto Gesture = static_cast<EMythicInterfaceSound>(Gestures->GetValueByIndex(Index));
        if (Gesture == EMythicInterfaceSound::Silent) continue;
        const USoundBase *Sound = Bank.Cues.FindRef(Gesture);
        if (!TestNotNull(*Gestures->GetNameStringByIndex(Index), Sound)) continue;
        TestFalse(TEXT("each gesture uses a distinct recording"), Recordings.Contains(Sound));
        Recordings.Add(Sound);
        TestTrue(TEXT("recording has a finite end"), Sound->GetDuration() > 0.f && !Sound->IsLooping());
        TestTrue(TEXT("voice count is bounded"), !Sound->ConcurrencySet.IsEmpty());
        if (!Channel) Channel = Sound->SoundClassObject;
        TestTrue(TEXT("same local interface channel"), Channel && Channel == Sound->SoundClassObject);
        if (Gesture == EMythicInterfaceSound::HoldBrief || Gesture == EMythicInterfaceSound::Hold ||
            Gesture == EMythicInterfaceSound::HoldLong) {
            TestTrue(TEXT("sound rises before its tail"), Sound->GetDuration() > Bank.Tail);
        } else {
            TestTrue(Gestures->GetNameStringByIndex(Index) + TEXT(" finishes promptly"), Sound->GetDuration() <= .25f);
            if (const auto *Wave = Cast<USoundWave>(Sound)) CheckTap(*Wave);
        }
    }
    TestNotNull(TEXT("Personal audio mix"), Bank.PlayerMix.Get());
    TSet<const USoundClass *> Mixed;
    for (const auto Key : {UMythicUserSettings::MusicVolumeKey(), UMythicUserSettings::EffectsVolumeKey(),
                           UMythicUserSettings::DialogueVolumeKey()}) {
        const auto *Route = Bank.Channels.Find(Key);
        if (!TestNotNull(Key.ToString(), Route)) continue;
        const USoundWave *Tap = Route->Sample;
        TestTrue(TEXT("A level previews one short interface effect"),
            Tap && Tap->GetPathName().StartsWith(TEXT("/Game/Mythic/Audio/UI/Feedback/S_UI_"))
            && !Tap->IsLooping() && Tap->GetDuration() > 0.f && Tap->GetDuration() <= .22f);
        TestTrue(TEXT("Each tap has its own sound"), Tap && !Recordings.Contains(Tap));
        TestTrue(TEXT("Preview follows the menu mute"), Tap && Channel && Tap->SoundClassObject == Channel);
        if (Tap) CheckTap(*Tap);
        Recordings.Add(Tap);
        TestFalse(TEXT("A level requires an output"), Route->Classes.IsEmpty());
        for (const USoundClass *Output : Route->Classes) {
            TestTrue(TEXT("Levels do not control each other"), Output && Output != Channel && !Mixed.Contains(Output));
            Mixed.Add(Output);
        }
    }
    TestTrue(TEXT("the heartbeat belongs to the interface mix"), Bank.Heartbeat && Bank.Heartbeat->SoundClassObject == Channel
        && !Bank.Heartbeat->ConcurrencySet.IsEmpty() && !Recordings.Contains(Bank.Heartbeat));
    TestTrue(TEXT("the beat slows and the tails never overlap"), Bank.Heartbeat && Bank.PulseInterval.X >= Bank.Heartbeat->GetDuration()
        && Bank.PulseInterval.Y > Bank.PulseInterval.X);
    const auto *Turn = Cast<USoundCue>(Bank.Cues.FindRef(EMythicInterfaceSound::LeafBack));
    const auto *Takes = Turn ? Cast<USoundNodeRandom>(Turn->FirstNode) : nullptr;
    TestTrue(TEXT("Page turns use different takes before repeating"),
        Takes && Takes->bRandomizeWithoutReplacement && Takes->ChildNodes.Num() > 1);
    TestTrue(TEXT("interface survives pause without world reverb"),
        Channel && Channel->Properties.bIsUISound && !Channel->Properties.bReverb);
    TestTrue(TEXT("movement and restoration have quiet intervals"),
        Bank.MovementInterval > 0.f && Bank.RestoreInterval >= Bank.MovementInterval);
    TestTrue(TEXT("hold allows natural playback speed and cancellation"),
        Bank.RateRange.X > 0 && Bank.RateRange.X <= 1 && Bank.RateRange.Y >= 1 &&
        Bank.Attack > 0 && Bank.Release > 0 && Bank.Tail > 0);
    return true;
}

#if WITH_EDITOR
static TArray<FAssetData> InterfaceWidgets() {
    auto &Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    FARFilter Filter;
    Filter.PackagePaths = {TEXT("/Game/Mythic/UI"), TEXT("/Game/Mythic/Levels/MainMenu")};
    Filter.ClassPaths.Add(FTopLevelAssetPath(TEXT("/Script/UMGEditor"), TEXT("WidgetBlueprint")));
    Filter.bRecursivePaths = true;
    Filter.bRecursiveClasses = true;
    TArray<FAssetData> Widgets;
    Registry.GetAssets(Filter, Widgets);
    return Widgets;
}

static void ForEachScreenControl(const FAssetData &Asset,
    TFunctionRef<void(UWidget *, const UWidgetBlueprintGeneratedClass *)> Visit) {
    const auto *BP = Cast<UBlueprint>(Asset.GetAsset());
    const auto *Type = BP ? Cast<UWidgetBlueprintGeneratedClass>(BP->GeneratedClass) : nullptr;
    const auto *Tree = Type ? Type->GetWidgetTreeArchetype() : nullptr;
    if (Tree) Tree->ForEachWidget([&](UWidget *Element) { Visit(Element, Type); });
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicScrollCuesTest, "Mythic.Arch.UI.ScrollCues",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicScrollCuesTest::RunTest(const FString &) {
    const auto *ListStyle = FindFProperty<FStructProperty>(UListView::StaticClass(), TEXT("ScrollBarStyle"));
    if (!TestNotNull(TEXT("List scroll style"), ListStyle)) return false;
    int32 Count = 0;
    for (const auto &Asset : InterfaceWidgets()) {
        ForEachScreenControl(Asset, [&](UWidget *Element, const UWidgetBlueprintGeneratedClass *) {
            const FScrollBarStyle *Style = nullptr;
            if (auto *Box = Cast<UScrollBox>(Element)) Style = &Box->GetWidgetBarStyle();
            else if (auto *List = Cast<UListView>(Element)) Style = ListStyle->ContainerPtrToValuePtr<FScrollBarStyle>(List);
            if (!Style) return;
            ++Count;
            const auto *Rest = Cast<UMaterialInterface>(Style->NormalThumbImage.GetResourceObject());
            const auto *Hover = Cast<UMaterialInterface>(Style->HoveredThumbImage.GetResourceObject());
            const auto *Drag = Cast<UMaterialInterface>(Style->DraggedThumbImage.GetResourceObject());
            TestTrue(Element->GetPathName() + TEXT(" has distinct material cues at rest, hover and drag"),
                Rest && Hover && Drag && Rest != Hover && Hover != Drag && Rest != Drag);
        });
    }
    AddInfo(FString::Printf(TEXT("Checked %d scroll cues"), Count));
    return TestTrue(TEXT("Checked scrolling screens"), Count > 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicVisibleWordsTest, "Mythic.Arch.UI.VisibleWords",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicVisibleWordsTest::RunTest(const FString &) {
    auto &Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    const auto Check = [this](const UObject &Owner, FName Field, const FText &Value) {
        if (Value.IsEmptyOrWhitespace() || Value.IsFromStringTable() || Value.ShouldGatherForLocalization()) return;
        if (Value.ToString().IsNumeric()) return;
        AddError(Owner.GetPathName() + TEXT(".") + Field.ToString() + TEXT(" has no translation identity"));
    };

    const auto Widgets = InterfaceWidgets();
    if (!TestFalse(TEXT("Found the authored screens"), Widgets.IsEmpty())) return false;
    for (const auto &Asset : Widgets) {
        ForEachScreenControl(Asset, [&](UWidget *Element, const UWidgetBlueprintGeneratedClass *Type) {
            if (const auto *Text = Cast<UEditableText>(Element)) {
                TestTrue(Text->GetPathName() + TEXT(" uses the shared writing field"),
                    Type->IsChildOf(UMythicTextEntry::StaticClass()));
                const auto Hint = Text->WidgetStyle.HintColorAndOpacity;
                TestTrue(Text->GetPathName() + TEXT(" has a legible hint separate from typed text"),
                    Hint.IsColorSpecified() && Hint.GetSpecifiedColor().A >= .75f);
            }
            if (const auto *Key = Cast<UMythicControlGlyph>(Element)) {
                TestTrue(Key->GetPathName(), Cast<UWidgetBlueprintGeneratedClass>(Key->GetClass()) && Key->GlyphHeight > 0.f);
            }
            for (const FName Field : {FName(TEXT("Text")), FName(TEXT("HintText")), FName(TEXT("ToolTipText")),
                    FName(TEXT("AccessibleText")), FName(TEXT("AccessibleSummaryText"))}) {
                const auto *Property = FindFProperty<FTextProperty>(Element->GetClass(), Field);
                if (!Property) continue;
                // Timed readings in the designer are replaced by the live countdown or queue on first use.
                if (Field == TEXT("Text") && (Element->GetFName() == TEXT("RescueTime")
                    || (Element->GetFName() == TEXT("Txt_Detail") && (Asset.AssetName == TEXT("WBP_StationRow")
                        || Asset.AssetName == TEXT("WBP_StationTile"))))) continue;
                Check(*Element, Field, Property->GetPropertyValue_InContainer(Element));
            }
        });
    }

    TArray<FAssetData> Goods;
    Registry.GetAssetsByClass(UItemDefinition::StaticClass()->GetClassPathName(), Goods, true);
    int32 Read = 0;
    for (const auto &Asset : Goods) {
        if (!Asset.PackageName.ToString().StartsWith(TEXT("/Game/Mythic/"))) continue;
        const auto *Item = Cast<UItemDefinition>(Asset.GetAsset());
        if (!TestNotNull(Asset.PackageName.ToString(), Item)) continue;
        Check(*Item, TEXT("Name"), Item->Name);
        Check(*Item, TEXT("Description"), Item->Description);
        ++Read;
    }
    return TestTrue(TEXT("Checked game item copy"), Read > 0);
}

static TArray<FAssetData> InterfaceMaterials() {
    FARFilter Filter;
    Filter.PackagePaths.Add(TEXT("/Game/Mythic/UI"));
    Filter.ClassPaths.Add(UMaterialInterface::StaticClass()->GetClassPathName());
    Filter.bRecursivePaths = true;
    Filter.bRecursiveClasses = true;
    TArray<FAssetData> Assets;
    FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssets(Filter, Assets);
    return Assets;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDesignerBrushTest, "Mythic.Arch.UI.DesignerBrushes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicDesignerBrushTest::RunTest(const FString &) {
    // The map uses a separate set of brushes for territory and parchment.
    const TSet<FName> Map = {TEXT("M_UI_MapMark"), TEXT("M_UI_MapPaper"), TEXT("M_UI_MapTerritory"),
        TEXT("M_UI_Parchment"), TEXT("M_UI_Sheet"), TEXT("M_UI_Sigil")};
    TSet<const UObject *> Checked;
    const auto Inspect = [this, &Checked](const auto *Graph) {
        if (Checked.Contains(Graph)) return;
        Checked.Add(Graph);
        for (const auto &Node : Graph->GetExpressions()) {
            if (IsValid(Node.Get()) && Node->IsA<UMaterialExpressionCustom>()) {
                AddError(Graph->GetPathName() + TEXT(" hides brush controls inside ") + Node->GetName());
            }
        }
    };
    for (const auto &Entry : InterfaceMaterials()) {
        auto *Style = Cast<UMaterialInterface>(Entry.GetAsset());
        const auto *Base = Style ? Style->GetMaterial() : nullptr;
        if (!TestNotNull(Entry.PackageName.ToString(), Base) || Map.Contains(Base->GetFName())) continue;
        Inspect(Base);
        TArray<UMaterialFunctionInterface *> Functions;
        Style->GetDependentFunctions(Functions);
        for (const auto *Function : Functions) {
            if (Function && Function->GetPackage()->GetName().StartsWith(TEXT("/Game/Mythic/"))) Inspect(Function);
        }
    }
    AddInfo(FString::Printf(TEXT("Inspected %d material and function graphs"), Checked.Num()));
    return TestFalse(TEXT("Found designer brushes"), Checked.IsEmpty());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicInterfaceMaterialsTest, "Mythic.UI.Rendering.AuthoredMaterials",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicInterfaceMaterialsTest::RunTest(const FString &) {
    if (!FApp::CanEverRender() || GUsingNullRHI) {
        AddInfo(TEXT("No rendering device. Run this test in a rendering editor to check Slate shaders."));
        return true;
    }

    const auto Assets = InterfaceMaterials();
    int32 Checked = 0;
    for (const FAssetData &Asset : Assets) {
        const FString Name = Asset.PackageName.ToString();
        auto *Interface = Cast<UMaterialInterface>(Asset.GetAsset());
        if (!TestNotNull(Name, Interface)) continue;
        const UMaterial *Base = Interface->GetMaterial();
        if (!TestNotNull(Name, Base) || Base->MaterialDomain != MD_UI) continue;

        // A good graph can still fail to compile a Slate permutation and silently show a still image.
        Interface->EnsureIsComplete();
        auto *Resource = Interface->GetMaterialResource(GMaxRHIShaderPlatform);
        if (!TestNotNull(Name, Resource)) continue;
        Resource->FinishCompilation();
        for (const FString &Error : Resource->GetCompileErrors()) AddError(Name + TEXT("  ") + Error);
        TestTrue(Name + TEXT(" has a complete shader map"), Resource->IsGameThreadShaderMapComplete());
        ++Checked;
    }
    AddInfo(FString::Printf(TEXT("Checked %d interface materials on the current device"), Checked));
    return TestTrue(TEXT("Found authored interface materials"), Checked > 0);
}
#endif

#endif // WITH_DEV_AUTOMATION_TESTS
