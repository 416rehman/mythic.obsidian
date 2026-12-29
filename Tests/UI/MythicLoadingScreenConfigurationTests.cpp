#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "CommonButtonBase.h"
#include "CommonTextBlock.h"
#include "Components/Button.h"
#include "Materials/MaterialInterface.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIKit.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundNodeRandom.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Widgets/MythicButtonFeedback.h"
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
    const UWidgetTree *Travel = TreeOf(FSoftClassPath(Path).TryLoadClass<UUserWidget>());
    if (!TestNotNull(TEXT("travel has a widget tree"), Travel)) return false;
    int32 StatusCount = 0;
    int32 Lights = 0;
    Travel->ForEachWidget([&](UWidget *Child) {
        TestFalse(TEXT("loading offers no commands"), Child->IsA<UCommonButtonBase>() || Child->IsA<UButton>());
        if (const auto *Text = Cast<UTextBlock>(Child)) {
            ++StatusCount;
            TestFalse(TEXT("status has a fallback"), Text->GetText().IsEmpty());
        }
        const auto *Image = Cast<UImage>(Child);
        if (!Image) return;
        const auto *Material = Cast<UMaterialInterface>(Image->GetBrush().GetResourceObject());
        if (!Material) return;
        FLinearColor Wind;
        TestFalse(TEXT("a travel status never carries a wind-driven hanging panel or ribbon"),
            Material->GetVectorParameterValue(Style.ClothWindViewParameter, Wind));
        float Motion;
        if (Material->GetScalarParameterValue(Style.ClothMotionParameter, Motion)) ++Lights;
    });
    TestEqual(TEXT("a single status"), StatusCount, 1);
    TestEqual(TEXT("a single motion-aware loading mark"), Lights, 1);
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
        }
    }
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

#endif // WITH_DEV_AUTOMATION_TESTS
