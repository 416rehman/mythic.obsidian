#include "Misc/AutomationTest.h"

#include "HAL/IConsoleManager.h"
#include "CommonUITypes.h"
#include "InputAction.h"
#include "Misc/ScopeExit.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "UI/Settings/MythicDisplayMode.h"
#include "UI/Settings/MythicSettingAccess.h"
#include "UI/Settings/MythicSettingDefinition.h"
#include "UI/Settings/MythicUserSettings.h"

namespace {
/** A cvar-backed setting pointed at a real engine cvar with a harmless value. */
FMythicSettingDefinition MakeCVarSetting(const TCHAR *CVarName) {
    FMythicSettingDefinition Def;
    Def.Source = EMythicSettingSource::CVar;
    Def.SourceName = FName(CVarName);
    Def.Control = EMythicSettingControl::Slider;
    Def.MinValue = 0.0f;
    Def.MaxValue = 1.0f;
    return Def;
}

float LiveCVar(const TCHAR *Name) {
    const IConsoleVariable *CVar = IConsoleManager::Get().FindConsoleVariable(Name);
    return CVar ? CVar->GetFloat() : TNumericLimits<float>::Lowest();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsStageTest,
    "Mythic.UI.SettingsStaging",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsStageTest::RunTest(const FString &Parameters) {
    auto *Draft = NewObject<UMythicSettingAccess>(NewObject<ULocalPlayer>(GEngine));
    // THE BEHAVIOUR THIS EXISTS FOR: a settings screen must be a proposal. Changing a row may not touch
    // the running game - it is what makes the screen safe to explore, and it is why stepping through five
    // quality levels costs five map writes instead of five renderer rebuilds.
    const TCHAR *Name = TEXT("r.Tonemapper.Sharpen");
    if (!IConsoleManager::Get().FindConsoleVariable(Name)) {
        AddWarning(TEXT("r.Tonemapper.Sharpen is not registered in this build; staging untested"));
        return true;
    }

    const FMythicSettingDefinition Def = MakeCVarSetting(Name);
    const float Before = LiveCVar(Name);

    TestFalse(TEXT("a fresh screen has nothing pending"), Draft->HasStagedChanges());

    const float Proposed = Before + 0.25f;
    Draft->WriteValue(Def, Proposed);

    TestTrue(TEXT("the change is now pending"), Draft->HasStagedChanges());
    TestEqual(TEXT("the row shows what the player asked for"),
              Draft->ReadValue(Def), Proposed);
    // The whole point: the game has not heard about it.
    TestEqual(TEXT("the live cvar is untouched before Apply"), LiveCVar(Name), Before);

    // Dirty means different, not merely touched. Returning a control to its opening value must turn Apply
    // back off and restore the footer's plain Back action without requiring a screen reopen.
    Draft->WriteValue(Def, Before);
    TestFalse(TEXT("returning to the committed value clears dirty state"),
              Draft->HasStagedChanges());
    TestEqual(TEXT("the row reads the committed value after undoing the edit"),
              Draft->ReadValue(Def), Before);
    TestEqual(TEXT("undoing a staged edit still does not touch the live cvar"), LiveCVar(Name), Before);

    Draft->WriteValue(Def, Proposed);

    // Backing out discards, and because nothing was applied there is no restore pass to get wrong.
    Draft->RevertStaged();
    TestFalse(TEXT("discarding clears the buffer"), Draft->HasStagedChanges());
    TestEqual(TEXT("and the cvar is still what it always was"), LiveCVar(Name), Before);
    TestEqual(TEXT("the row reads the live value again"), Draft->ReadValue(Def), Before);

    // Apply is the only thing that reaches the renderer.

    Draft->WriteValue(Def, Proposed);
    Draft->CommitStaged();
    TestEqual(TEXT("Apply writes the value for real"), LiveCVar(Name), Proposed);
    TestFalse(TEXT("and nothing is left pending"), Draft->HasStagedChanges());

    // Leave the machine as we found it.

    Draft->WriteValue(Def, Before);
    Draft->CommitStaged();

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsRestoreDefaultsStageTest,
    "Mythic.UI.SettingsRestoreDefaultsStaging",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsRestoreDefaultsStageTest::RunTest(const FString &Parameters) {
    auto *Draft = NewObject<UMythicSettingAccess>(NewObject<ULocalPlayer>(GEngine));
    const TCHAR *Name = TEXT("r.Tonemapper.Sharpen");
    if (!IConsoleManager::Get().FindConsoleVariable(Name)) {
        AddWarning(TEXT("r.Tonemapper.Sharpen is not registered in this build; staged defaults untested"));
        return true;
    }

    const float Before = LiveCVar(Name);
    FMythicSettingDefinition Def = MakeCVarSetting(Name);
    Def.DefaultValue = Before < 0.5f ? 0.75f : 0.25f;

    UMythicSettingsCatalog *Catalog = NewObject<UMythicSettingsCatalog>(GetTransientPackage());
    Catalog->Settings.Add(Def);

    auto Other = MakeCVarSetting(TEXT("r.ScreenPercentage"));
    Other.Group = INVTEXT("Other");
    Other.DefaultValue = 100.f;
    Catalog->Settings.Add(Other);
    const float OtherValue = Draft->ReadValue(Other) + 1.f;
    Draft->WriteValue(Other, OtherValue);
    auto Sibling = MakeCVarSetting(TEXT("r.ViewDistanceScale"));
    Sibling.DefaultValue = .8f;
    Catalog->Settings.Add(Sibling);
    Draft->WriteValue(Sibling, .2f);
    using Scope = EMythicDefaultScope;
    TestEqual(TEXT("There is one field to restore"), Draft->ChangedDefaults(Catalog, Def, Scope::Field).Num(), 1);
    TestEqual(TEXT("Two values share a section"), Draft->ChangedDefaults(Catalog, Def, Scope::Section).Num(), 2);
    TestEqual(TEXT("The page counts all three"), Draft->ChangedDefaults(Catalog, Def, Scope::Page).Num(), 3);
    Draft->RestoreDefaults(Catalog, Def, Scope::Field);
    TestEqual(TEXT("Only this field previews its default"), Draft->ReadValue(Def), Def.DefaultValue);
    TestEqual(TEXT("A sibling on the same page keeps its edit"), Draft->ReadValue(Sibling), .2f);
    Draft->RestoreDefaults(Catalog, Def);

    TestEqual(TEXT("Section reset also restores the sibling"), Draft->ReadValue(Sibling), Sibling.DefaultValue);
    TestEqual(TEXT("Reset preserves a draft outside the selected section"), Draft->ReadValue(Other), OtherValue);
    TestFalse(TEXT("The selected group is now at its default"), Draft->HasNonDefaultValues(Catalog, Def));
    TestTrue(TEXT("Another section still offers a page reset"), Draft->HasNonDefaultValues(Catalog, Def, Scope::Page));
    Draft->RestoreDefaults(Catalog, Def, Scope::Page);
    TestEqual(TEXT("The page restores the other section too"), Draft->ReadValue(Other), Other.DefaultValue);
    TestFalse(TEXT("No page reset remains"), Draft->HasNonDefaultValues(Catalog, Def, Scope::Page));

    TestTrue(TEXT("Reset Defaults creates a pending proposal"),
             Draft->HasStagedChanges());
    TestEqual(TEXT("the row previews its authored default"),
              Draft->ReadValue(Def), Def.DefaultValue);
    TestEqual(TEXT("Reset Defaults does not mutate the running game before Apply"),
              LiveCVar(Name), Before);

    Draft->RevertStaged();
    TestFalse(TEXT("Cancel clears a staged reset"), Draft->HasStagedChanges());
    TestEqual(TEXT("Cancel restores the row to its committed value"),
              Draft->ReadValue(Def), Before);
    TestEqual(TEXT("Cancel after Reset Defaults leaves the live cvar unchanged"),
              LiveCVar(Name), Before);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsOptionStageTest,
    "Mythic.UI.SettingsOptionStaging",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsOptionStageTest::RunTest(const FString &Parameters) {
    auto *Draft = NewObject<UMythicSettingAccess>(NewObject<ULocalPlayer>(GEngine));
    // Two options can share a primary value and differ only by the profile riding them - Software and
    // Hardware Ray Tracing are both r.DynamicGlobalIlluminationMethod 1. Staging has to remember WHICH
    // option was chosen, or Apply replays the wrong extras and the setting silently reverts.
    const TCHAR *Name = TEXT("r.Tonemapper.Sharpen");
    if (!IConsoleManager::Get().FindConsoleVariable(Name)) {
        return true;
    }

    FMythicSettingDefinition Def = MakeCVarSetting(Name);
    Def.Control = EMythicSettingControl::Select;

    FMythicSettingOption A;
    A.Label = INVTEXT("Shared A");
    A.Value = 0.5f;
    A.ExtraCVars.Add(TEXT("r.MotionBlurQuality"), 0.0f);
    FMythicSettingOption B;
    B.Label = INVTEXT("Shared B");
    B.Value = 0.5f;   // deliberately the same primary value
    B.ExtraCVars.Add(TEXT("r.MotionBlurQuality"), 1.0f);
    Def.Options = {A, B};

    const float Before = LiveCVar(Name);

    Draft->WriteOptionIndex(Def, 1);

    TestEqual(TEXT("the second option stays chosen even though it shares a value"),
              Draft->ReadOptionIndex(Def), 1);
    TestEqual(TEXT("and still nothing reached the cvar"), LiveCVar(Name), Before);

    Draft->RevertStaged();

    Draft->WriteValue(Def, Before);
    Draft->CommitStaged();

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsProfileDefaultTest,
    "Mythic.UI.SettingsProfileDefaultStaging",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsProfileDefaultTest::RunTest(const FString &Parameters) {
    auto *Draft = NewObject<UMythicSettingAccess>(NewObject<ULocalPlayer>(GEngine));
    const FName PrimaryName(TEXT("r.Tonemapper.Sharpen"));
    const FName CompanionName(TEXT("r.MotionBlurQuality"));
    IConsoleVariable *Primary = IConsoleManager::Get().FindConsoleVariable(*PrimaryName.ToString());
    IConsoleVariable *Companion = IConsoleManager::Get().FindConsoleVariable(*CompanionName.ToString());
    if (!Primary || !Companion) {
        AddWarning(TEXT("Profile-default cvars are not registered in this build"));
        return true;
    }

    FMythicSettingDefinition Def = MakeCVarSetting(*PrimaryName.ToString());
    Def.Control = EMythicSettingControl::Select;
    Def.DefaultValue = Primary->GetFloat();

    FMythicSettingOption DefaultProfile;
    DefaultProfile.Label = INVTEXT("Default profile");
    DefaultProfile.Value = Def.DefaultValue;
    DefaultProfile.ExtraCVars.Add(CompanionName, Companion->GetFloat() + 100.0f);
    DefaultProfile.bIsDefault = true;

    FMythicSettingOption LiveProfile;
    LiveProfile.Label = INVTEXT("Live profile");
    LiveProfile.Value = Def.DefaultValue;
    LiveProfile.ExtraCVars.Add(CompanionName, Companion->GetFloat());
    Def.Options = {DefaultProfile, LiveProfile};

    TestFalse(TEXT("a matching primary value does not hide companion-profile drift"),
              Draft->IsAtDefault(Def));

    Draft->StageDefault(Def);
    TestTrue(TEXT("the explicit default profile is staged"), Draft->HasStagedChanges());
    TestEqual(TEXT("staging preserves the explicit profile identity"),
              Draft->ReadOptionIndex(Def), 0);
    TestTrue(TEXT("the staged default profile reads as default"), Draft->IsAtDefault(Def));
    TestEqual(TEXT("staging a profile does not mutate its companion cvar"),
              Companion->GetFloat(), LiveProfile.ExtraCVars[CompanionName]);

    Draft->RevertStaged();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCameraShakeSettingTest,
    "Mythic.UI.SettingsCameraShakeStaging",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCameraShakeSettingTest::RunTest(const FString &) {
    auto *Draft = NewObject<UMythicSettingAccess>(NewObject<ULocalPlayer>(GEngine));
    UMythicUserSettings *Settings = UMythicUserSettings::Get();
    const auto *Catalog = LoadObject<UMythicSettingsCatalog>(nullptr,
        TEXT("/Game/Mythic/UI/Settings/DA_SettingsCatalog.DA_SettingsCatalog"));
    if (!TestNotNull(TEXT("The local user settings are available"), Settings)
        || !TestNotNull(TEXT("The menu catalog is available"), Catalog)) {
        return false;
    }

    const FMythicSettingDefinition *Def = Catalog->Settings.FindByPredicate([](const FMythicSettingDefinition &Row) {
        return Row.Source == EMythicSettingSource::Property && Row.SourceName == TEXT("CameraShakeIntensity");
    });
    if (!TestNotNull(TEXT("The menu exposes camera shake intensity"), Def)) {
        return false;
    }
    const uint8 InitialIntensity = Settings->GetCameraShakeIntensity();
    ON_SCOPE_EXIT {
        Draft->RevertStaged();
        Settings->SetCameraShakeIntensity(InitialIntensity);
        Settings->SaveSettings();
    };

    TestEqual(TEXT("Camera shake uses a select row"), Def->Control, EMythicSettingControl::Select);
    TestEqual(TEXT("Camera shake offers four choices"), Def->Options.Num(), 4);
    TestEqual(TEXT("Light is the authored default"), Def->DefaultValue, 1.0f);

    Settings->SetCameraShakeIntensity(1);

    Draft->WriteOptionIndex(*Def, 0);
    TestEqual(TEXT("The row previews Off"), Draft->ReadOptionIndex(*Def), 0);
    TestEqual(TEXT("The active scale stays Light until Apply"), Settings->GetCameraShakeScale(), 0.25f);
    Draft->RevertStaged();
    TestEqual(TEXT("Cancel returns the row to Light"), Draft->ReadOptionIndex(*Def), 1);

    constexpr float Scales[] = {0.0f, 0.25f, 0.5f, 1.0f};
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Scales); ++Index) {

        Draft->WriteOptionIndex(*Def, Index);
        Draft->CommitStaged();
        TestEqual(TEXT("Apply sets the selected scale"), Settings->GetCameraShakeScale(), Scales[Index]);
    }

    Draft->StageDefault(*Def);
    TestEqual(TEXT("The default proposal leaves Strong active until Apply"), Settings->GetCameraShakeScale(), 1.0f);
    Draft->CommitStaged();
    TestEqual(TEXT("Restore Defaults applies Light"), Settings->GetCameraShakeScale(), 0.25f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSettingsCommandsTest, "Mythic.UI.SettingsMenuActions",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsCommandsTest::RunTest(const FString &) {
    for (const TCHAR *Name : {TEXT("IA_UI_Apply"), TEXT("IA_UI_RestoreDefaults"), TEXT("IA_UI_FocusSection"),
                              TEXT("IA_UI_PreviousCategory"), TEXT("IA_UI_NextCategory")}) {
        const auto Path = FString::Printf(TEXT("/Game/Mythic/Player/Input/Actions/UI/%s.%s"), Name, Name);
        const auto *Action = LoadObject<UInputAction>(nullptr, *Path);
        if (!TestNotNull(Name, Action)) return false;
        // A non-generic action silently injects gameplay input in place of the bound menu callback.
        const auto Metadata = CommonUI::GetEnhancedInputActionMetadata(Action);
        TestTrue(FString::Printf(TEXT("%s reaches CommonUI while paused"), Name),
            Action->bTriggerWhenPaused && (!Metadata || Metadata->bIsGenericInputAction));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSettingsAudioPreviewTest, "Mythic.UI.SettingsAudioPreview",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsAudioPreviewTest::RunTest(const FString &) {
    const auto *Settings = UMythicUserSettings::Get();
    if (!TestNotNull(TEXT("The player has audio preferences"), Settings)) return false;
    auto *Draft = NewObject<UMythicSettingAccess>(NewObject<ULocalPlayer>(GEngine));
    for (const FName Name : {UMythicUserSettings::MasterVolumeKey(), UMythicUserSettings::InterfaceVolumeKey(),
                             UMythicUserSettings::MusicVolumeKey(), UMythicUserSettings::EffectsVolumeKey(),
                             UMythicUserSettings::DialogueVolumeKey()}) {
        FMythicSettingDefinition Volume;
        Volume.Control = EMythicSettingControl::Slider;
        Volume.Source = EMythicSettingSource::Property;
        Volume.SourceName = Name;
        const float Saved = Draft->ReadCommittedValue(Volume);
        const float Staged = Saved > .5f ? .25f : .75f;
        Draft->WriteValue(Volume, Staged);
        Draft->PreviewDrag(Name, 0.f);
        TestEqual(TEXT("The preview level reaches zero during a drag"), Draft->ReadPreview(Name, Saved), 0.f);
        TestEqual(TEXT("A drag never changes the saved volume"), Draft->ReadCommittedValue(Volume), Saved);
        Draft->FinishDrag(Name);
        TestEqual(TEXT("Capture loss restores the previous proposal"), Draft->ReadPreview(Name, Saved), Staged);
        Draft->PreviewDrag(Name, .2f);
        Draft->RevertStaged();
        TestEqual(TEXT("Discard ends even a held preview"), Draft->ReadPreview(Name, Saved), Saved);
        TestFalse(TEXT("No edit survives discard"), Draft->HasStagedChanges());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicViewPreferencesTest, "Mythic.UI.CameraPreferences",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicViewPreferencesTest::RunTest(const FString &) {
    auto *Draft = NewObject<UMythicSettingAccess>(NewObject<ULocalPlayer>(GEngine));
    auto *Settings = UMythicUserSettings::Get();
    const auto *Catalog = LoadObject<UMythicSettingsCatalog>(nullptr,
        TEXT("/Game/Mythic/UI/Settings/DA_SettingsCatalog.DA_SettingsCatalog"));
    if (!TestNotNull(TEXT("User settings"), Settings) || !TestNotNull(TEXT("Menu catalog"), Catalog)) return false;

    const auto Find = [this, Catalog](FName Name) {
        const auto *Entry = Catalog->Settings.FindByPredicate([Name](const FMythicSettingDefinition &Row) {
            return Row.Source == EMythicSettingSource::Property && Row.SourceName == Name;
        });
        TestNotNull(*FString::Printf(TEXT("Setting %s is visible"), *Name.ToString()), Entry);
        return Entry;
    };
    const auto *Left = Find(TEXT("bLeftShoulder"));
    const auto *Side = Find(TEXT("ShoulderOffset"));
    const auto *Distance = Find(TEXT("ThirdPersonDistance"));
    const auto *Third = Find(TEXT("ThirdPersonFOV"));
    const auto *First = Find(TEXT("FirstPersonFOV"));
    if (!Left || !Side || !Distance || !Third || !First) return false;

    TMap<const FMythicSettingDefinition *, float> Originals;

    for (auto *Row : {Left, Side, Distance, Third, First}) Originals.Add(Row, Draft->ReadCommittedValue(*Row));
    ON_SCOPE_EXIT {
        Draft->RevertStaged();
        for (const auto &Entry : Originals) Draft->WriteValue(*Entry.Key, Entry.Value);
        Draft->CommitStaged();
    };
    for (auto *Row : {Side, Distance, Third, First}) {
        float Low = 0, High = 0, Default = 0;
        TestTrue(TEXT("The camera has a bounded slider"),
            UMythicUserSettings::GetClampedPropertyRange(Row->SourceName, Low, High, Default));
        TestEqual(TEXT("Slider floor agrees with the camera"), Row->MinValue, Low);
        TestEqual(TEXT("Slider ceiling agrees with the camera"), Row->MaxValue, High);
        TestEqual(TEXT("Reset matches the authored camera"), Row->DefaultValue, Default);
    }
    Draft->WriteValue(*Left, Originals[Left] > 0.f ? 0.f : 1.f);
    TestTrue(TEXT("Shoulder changes leave the display alone"), Draft->OnlyCameraAndScaleChanged());
    const auto *Scale = Find(UMythicUserSettings::UIScaleKey());
    const auto *Audio = Find(UMythicUserSettings::InterfaceVolumeKey());
    const auto *Margin = Find(UMythicUserSettings::ScreenInsetKey());
    if (!Scale || !Audio || !Margin) return false;
    float Minimum, Maximum, Reset;
    if (!TestTrue(TEXT("Margin has the same limits in the menu and after restart"),
        UMythicUserSettings::GetClampedPropertyRange(Margin->SourceName, Minimum, Maximum, Reset))) return false;
    TestTrue(TEXT("The two extreme margins and default are reachable"), Margin->Control == EMythicSettingControl::Slider
        && Margin->MinValue == Minimum && Margin->MaxValue == Maximum && Margin->DefaultValue == Reset
        && Margin->StepSize > 0.f && Margin->StepSize < Maximum - Minimum);
    const auto StageAnotherValue = [Draft](const FMythicSettingDefinition &Row) {
        Draft->WriteValue(Row, Draft->ReadCommittedValue(Row) == Row.MinValue ? Row.MaxValue : Row.MinValue);
    };
    StageAnotherValue(*Scale);
    TestTrue(TEXT("Changing scale and shoulder together avoids a display reset"), Draft->OnlyCameraAndScaleChanged());
    Draft->WriteValue(*Left, Originals[Left]);
    TestTrue(TEXT("Scale alone avoids a display reset"), Draft->OnlyCameraAndScaleChanged());
    Draft->RevertStaged();
    const float CurrentMargin = Settings->GetScreenInset();
    StageAnotherValue(*Margin);
    TestTrue(TEXT("Moving commands alone avoids a display reset"), Draft->OnlyCameraAndScaleChanged());
    TestEqual(TEXT("Adjusting the margin leaves the current slider in place"), Settings->GetScreenInset(), CurrentMargin);
    StageAnotherValue(*Audio);
    TestFalse(TEXT("Mixed changes still apply audio"), Draft->OnlyCameraAndScaleChanged());
    Draft->RevertStaged();
    Draft->WriteValue(*Left, 1.f);
    Draft->WriteValue(*Side, Side->MaxValue);
    Draft->WriteValue(*Distance, Distance->MinValue);
    Draft->WriteValue(*First, First->MaxValue);
    Draft->WriteValue(*Third, Third->MinValue);
    TestEqual(TEXT("Left shoulder previews on the other side"), Settings->GetSignedShoulderOffset(*Draft), -Side->MaxValue);
    TestEqual(TEXT("Preview does not overwrite saved zoom"), Draft->ReadCommittedValue(*Distance), Originals[Distance]);
    TestEqual(TEXT("Zoom previews live"), Settings->GetThirdPersonDistance(*Draft), Distance->MinValue);
    auto *Other = NewObject<UMythicSettingAccess>(NewObject<ULocalPlayer>(GEngine));
    Other->PreviewDrag(Distance->SourceName, Distance->MaxValue);
    TestEqual(TEXT("A drag shows the current lens"), Settings->GetThirdPersonDistance(*Other), Distance->MaxValue);
    TestFalse(TEXT("A drag by itself cannot enable Apply"), Other->HasStagedChanges());
    TestEqual(TEXT("A second player's drag leaves our zoom alone"), Settings->GetThirdPersonDistance(*Draft), Distance->MinValue);
    Other->FinishDrag(Distance->SourceName);
    TestEqual(TEXT("Losing capture restores the second lens"), Settings->GetThirdPersonDistance(*Other), Originals[Distance]);
    Other->WriteValue(*Distance, Distance->MaxValue);
    Other->RevertStaged();
    TestEqual(TEXT("Back on the other page keeps our staged value"), Draft->ReadValue(*Distance), Distance->MinValue);
    TestEqual(TEXT("First-person angle previews independently"), Settings->GetFirstPersonFOV(*Draft), First->MaxValue);
    TestEqual(TEXT("Third-person angle previews independently"), Settings->GetThirdPersonFOV(*Draft), Third->MinValue);
    Draft->RevertStaged();
    TestEqual(TEXT("Cancel restores zoom"), Settings->GetThirdPersonDistance(*Draft), Originals[Distance]);
    TestEqual(TEXT("Cancel restores the angle"), Settings->GetFirstPersonFOV(*Draft), Originals[First]);

    Draft->WriteValue(*Left, 0.f);
    Draft->WriteValue(*Side, Side->MaxValue);
    Draft->CommitStaged();
    TestEqual(TEXT("Apply commits the right shoulder"), Settings->GetSignedShoulderOffset(*Draft), Side->MaxValue);
    for (const auto &Entry : Originals) Draft->StageDefault(*Entry.Key);
    Draft->CommitStaged();
    TestTrue(TEXT("Default camera leaves the centre clear"), Settings->GetSignedShoulderOffset(*Draft) > 0.f);
    TestEqual(TEXT("Reset lets the authored zoom work"), Settings->GetThirdPersonDistance(*Draft), 1.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDisplayChoicesTest,
    "Mythic.UI.DisplayChoices",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDisplayChoicesTest::RunTest(const FString &Parameters) {
    using Mode = FMythicDisplayMode;
    const FIntPoint Desktop(1920, 1080);
    const FIntPoint Window(1171, 800);
    auto Choices = Mode::Resolutions(Desktop, Window, {Desktop, {2560, 1440}, {0, 1}, Window,
                                                     {1280, 720}, {2560, 1440}, {1, -2}});
    if (!TestEqual(TEXT("Refresh rates and invalid dimensions do not multiply entries"), Choices.Num(), 4)) return false;
    TestEqual(TEXT("The desktop is the default even when a higher mode exists"), Choices[0], Desktop);
    TestEqual(TEXT("A custom window size remains available"), Choices.Last(), Window);
    TestTrue(TEXT("Missing display data offers no bogus size"),
             Mode::Resolutions(FIntPoint::ZeroValue, FIntPoint::ZeroValue, {}).IsEmpty());
    TestFalse(TEXT("An editor without a game cannot change the display"), Mode::CanChange(nullptr));
    TestFalse(TEXT("The width uses ungrouped digits"), Mode::Dimensions(Desktop).ToString().Contains(TEXT(",")));
    TestFalse(TEXT("A large resolution stays together"), Mode::Dimensions({5120, 2880}).ToString().Contains(TEXT(" ")));

    auto *Settings = UMythicUserSettings::Get();
    if (!TestNotNull(TEXT("Settings are available"), Settings)) return false;
    const float Before = Settings->GetFrameRateLimit();
    ON_SCOPE_EXIT { Settings->SetFrameRateLimit(Before); };
    Settings->SetFrameRateLimit(73.f);
    auto *Draft = NewObject<UMythicSettingAccess>(NewObject<ULocalPlayer>(GEngine));
    const auto *Catalog = LoadObject<UMythicSettingsCatalog>(nullptr,
        TEXT("/Game/Mythic/UI/Settings/DA_SettingsCatalog.DA_SettingsCatalog"));
    if (!TestNotNull(TEXT("The shipped frame controls exist"), Catalog)) return false;
    const auto FindLimit = [Catalog](FName Name) {
        return Catalog->Settings.FindByPredicate([Name](const auto &Row) {
            return Row.Source == EMythicSettingSource::Property && Row.SourceName == Name;
        });
    };
    const auto *Play = FindLimit(TEXT("FrameRateLimit"));
    const auto *Background = FindLimit(TEXT("BackgroundFrameRateLimit"));
    using Access = UMythicSettingAccess;
    for (const auto *Row : {Play, Background}) {
        if (!TestNotNull(TEXT("Both limits are in the actual catalogue"), Row)) return false;
        TestTrue(TEXT("A frame cap always uses the slider"), Row->Control == EMythicSettingControl::Slider
            && Row->DisplayUnit == EMythicSettingUnit::FramesPerSecond && Row->StepSize == 1.f);
        TestTrue(TEXT("A cap never needs a list"), Row->Options.IsEmpty() && Draft->GetAvailableOptions(*Row).IsEmpty());
        TestTrue(TEXT("The finite interval leaves zero free"), Row->MinValue > 0.f && Row->MinValue < Row->MaxValue);
        TestEqual(TEXT("The last step removes the cap"), Row->StepValue(Row->MaxValue, 1), 0.f);
        TestEqual(TEXT("Left from the end sets the highest cap"), Row->StepValue(0.f, -1), Row->MaxValue);
        TestEqual(TEXT("Entering zero removes the cap"), Access::ParseNumber(*Row, TEXT("0")).Get(-1.f), 0.f);
        TestFalse(TEXT("The end stop tells the player what a zero limit means"), Row->UncappedLabel.IsEmpty());
        TestEqual(TEXT("A tap from the first rate steps by one"), Row->StepValue(Row->MinValue, 1), Row->MinValue + 1.f);
        TestTrue(TEXT("Holding accelerates a large adjustment"),
            Row->StepValue(Row->MinValue, 1, Row->LongStep) > Row->StepValue(Row->MinValue, 1, Row->QuickStep));
        for (int32 Rate = FMath::CeilToInt(Row->MinValue); Rate <= Row->MaxValue; ++Rate) {
            if (!TestEqual(TEXT("Every finite rate survives a drag round trip"),
                    Row->SliderValue(Row->SliderPosition(Rate)), float(Rate))) break;
        }
        TestEqual(TEXT("The default round-trips"), Row->SliderValue(Row->SliderPosition(Row->DefaultValue)), Row->DefaultValue);
    }
    const auto &Limit = *Play;
    TestEqual(TEXT("Dragging beyond the start gives the minimum"), Limit.SliderValue(-.2f), Limit.MinValue);
    TestEqual(TEXT("The right stop removes the cap"), Limit.SliderValue(1.f), 0.f);
    TestEqual(TEXT("Unlimited lives at the end"), Limit.SliderPosition(0.f), 1.f);
    TestFalse(TEXT("Negative values are rejected"), Access::ParseNumber(Limit, TEXT("-5")).IsSet());
    TestEqual(TEXT("A typed fraction rounds to a single frame"), Access::ParseNumber(Limit, FText::AsNumber(73.8).ToString()).Get(-1.f), 74.f);
    for (float Rate : {0.f, Limit.MinValue, 30.f, 60.f, 73.f, 120.f, 144.f, Limit.MaxValue}) {
        const FText Label = Access::FormatNumber(Limit, Rate);
        TestEqual(TEXT("Re-entering the displayed value preserves the rate"), Access::ParseNumber(Limit, Label.ToString()).Get(-1.f), Rate);
    }
    Draft->WriteValue(Limit, Limit.StepValue(Draft->ReadValue(Limit), 1));
    TestEqual(TEXT("One tap from a custom rate advances one frame"), Draft->ReadValue(Limit), 74.f);
    TestFalse(TEXT("No display preview for a simple cap"), Draft->TryDisplay().IsSet());
    Draft->RevertStaged();
    TestEqual(TEXT("Discard returns to the exact custom cap"), Draft->ReadValue(Limit), 73.f);
    return true;
}
