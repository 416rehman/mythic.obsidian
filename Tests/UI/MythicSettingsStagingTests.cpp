#include "Misc/AutomationTest.h"

#include "HAL/IConsoleManager.h"
#include "CommonUITypes.h"
#include "InputAction.h"
#include "Misc/ScopeExit.h"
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

    UMythicSettingAccess::BeginStaging();
    TestFalse(TEXT("a fresh screen has nothing pending"), UMythicSettingAccess::HasStagedChanges());

    const float Proposed = Before + 0.25f;
    UMythicSettingAccess::WriteValue(Def, Proposed);

    TestTrue(TEXT("the change is now pending"), UMythicSettingAccess::HasStagedChanges());
    TestEqual(TEXT("the row shows what the player asked for"),
              UMythicSettingAccess::ReadValue(Def), Proposed);
    // The whole point: the game has not heard about it.
    TestEqual(TEXT("the live cvar is untouched before Apply"), LiveCVar(Name), Before);

    // Dirty means different, not merely touched. Returning a control to its opening value must turn Apply
    // back off and restore the footer's plain Back action without requiring a screen reopen.
    UMythicSettingAccess::WriteValue(Def, Before);
    TestFalse(TEXT("returning to the committed value clears dirty state"),
              UMythicSettingAccess::HasStagedChanges());
    TestEqual(TEXT("the row reads the committed value after undoing the edit"),
              UMythicSettingAccess::ReadValue(Def), Before);
    TestEqual(TEXT("undoing a staged edit still does not touch the live cvar"), LiveCVar(Name), Before);

    UMythicSettingAccess::WriteValue(Def, Proposed);

    // Backing out discards, and because nothing was applied there is no restore pass to get wrong.
    UMythicSettingAccess::RevertStaged();
    TestFalse(TEXT("discarding clears the buffer"), UMythicSettingAccess::HasStagedChanges());
    TestEqual(TEXT("and the cvar is still what it always was"), LiveCVar(Name), Before);
    TestEqual(TEXT("the row reads the live value again"), UMythicSettingAccess::ReadValue(Def), Before);

    // Apply is the only thing that reaches the renderer.
    UMythicSettingAccess::BeginStaging();
    UMythicSettingAccess::WriteValue(Def, Proposed);
    UMythicSettingAccess::CommitStaged();
    TestEqual(TEXT("Apply writes the value for real"), LiveCVar(Name), Proposed);
    TestFalse(TEXT("and nothing is left pending"), UMythicSettingAccess::HasStagedChanges());

    // Leave the machine as we found it.
    UMythicSettingAccess::BeginStaging();
    UMythicSettingAccess::WriteValue(Def, Before);
    UMythicSettingAccess::CommitStaged();

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsRestoreDefaultsStageTest,
    "Mythic.UI.SettingsRestoreDefaultsStaging",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsRestoreDefaultsStageTest::RunTest(const FString &Parameters) {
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

    UMythicSettingAccess::BeginStaging();
    UMythicSettingAccess::RestoreDefaults(Catalog);

    TestTrue(TEXT("Reset Defaults creates a pending proposal"),
             UMythicSettingAccess::HasStagedChanges());
    TestEqual(TEXT("the row previews its authored default"),
              UMythicSettingAccess::ReadValue(Def), Def.DefaultValue);
    TestEqual(TEXT("Reset Defaults does not mutate the running game before Apply"),
              LiveCVar(Name), Before);

    UMythicSettingAccess::RevertStaged();
    TestFalse(TEXT("Cancel clears a staged reset"), UMythicSettingAccess::HasStagedChanges());
    TestEqual(TEXT("Cancel restores the row to its committed value"),
              UMythicSettingAccess::ReadValue(Def), Before);
    TestEqual(TEXT("Cancel after Reset Defaults leaves the live cvar unchanged"),
              LiveCVar(Name), Before);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsOptionStageTest,
    "Mythic.UI.SettingsOptionStaging",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsOptionStageTest::RunTest(const FString &Parameters) {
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

    UMythicSettingAccess::BeginStaging();
    UMythicSettingAccess::WriteOptionIndex(Def, 1);

    TestEqual(TEXT("the second option stays chosen even though it shares a value"),
              UMythicSettingAccess::ReadOptionIndex(Def), 1);
    TestEqual(TEXT("and still nothing reached the cvar"), LiveCVar(Name), Before);

    UMythicSettingAccess::RevertStaged();
    UMythicSettingAccess::BeginStaging();
    UMythicSettingAccess::WriteValue(Def, Before);
    UMythicSettingAccess::CommitStaged();

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsProfileDefaultTest,
    "Mythic.UI.SettingsProfileDefaultStaging",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsProfileDefaultTest::RunTest(const FString &Parameters) {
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

    UMythicSettingAccess::BeginStaging();
    TestFalse(TEXT("a matching primary value does not hide companion-profile drift"),
              UMythicSettingAccess::IsAtDefault(Def));

    UMythicSettingAccess::StageDefault(Def);
    TestTrue(TEXT("the explicit default profile is staged"), UMythicSettingAccess::HasStagedChanges());
    TestEqual(TEXT("staging preserves the explicit profile identity"),
              UMythicSettingAccess::ReadOptionIndex(Def), 0);
    TestTrue(TEXT("the staged default profile reads as default"), UMythicSettingAccess::IsAtDefault(Def));
    TestEqual(TEXT("staging a profile does not mutate its companion cvar"),
              Companion->GetFloat(), LiveProfile.ExtraCVars[CompanionName]);

    UMythicSettingAccess::RevertStaged();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCameraShakeSettingTest,
    "Mythic.UI.SettingsCameraShakeStaging",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCameraShakeSettingTest::RunTest(const FString &) {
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
        UMythicSettingAccess::RevertStaged();
        Settings->SetCameraShakeIntensity(InitialIntensity);
        Settings->SaveSettings();
    };

    TestEqual(TEXT("Camera shake uses a select row"), Def->Control, EMythicSettingControl::Select);
    TestEqual(TEXT("Camera shake offers four choices"), Def->Options.Num(), 4);
    TestEqual(TEXT("Light is the authored default"), Def->DefaultValue, 1.0f);

    Settings->SetCameraShakeIntensity(1);
    UMythicSettingAccess::BeginStaging();
    UMythicSettingAccess::WriteOptionIndex(*Def, 0);
    TestEqual(TEXT("The row previews Off"), UMythicSettingAccess::ReadOptionIndex(*Def), 0);
    TestEqual(TEXT("The active scale stays Light until Apply"), Settings->GetCameraShakeScale(), 0.25f);
    UMythicSettingAccess::RevertStaged();
    TestEqual(TEXT("Cancel returns the row to Light"), UMythicSettingAccess::ReadOptionIndex(*Def), 1);

    constexpr float Scales[] = {0.0f, 0.25f, 0.5f, 1.0f};
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Scales); ++Index) {
        UMythicSettingAccess::BeginStaging();
        UMythicSettingAccess::WriteOptionIndex(*Def, Index);
        UMythicSettingAccess::CommitStaged();
        TestEqual(TEXT("Apply sets the selected scale"), Settings->GetCameraShakeScale(), Scales[Index]);
    }

    UMythicSettingAccess::BeginStaging();
    UMythicSettingAccess::StageDefault(*Def);
    TestEqual(TEXT("The default proposal leaves Strong active until Apply"), Settings->GetCameraShakeScale(), 1.0f);
    UMythicSettingAccess::CommitStaged();
    TestEqual(TEXT("Restore Defaults applies Light"), Settings->GetCameraShakeScale(), 0.25f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSettingsCommandsTest, "Mythic.UI.SettingsMenuActions",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsCommandsTest::RunTest(const FString &) {
    for (const TCHAR *Name : {TEXT("IA_UI_Apply"), TEXT("IA_UI_RestoreDefaults")}) {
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicViewPreferencesTest, "Mythic.UI.CameraPreferences",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicViewPreferencesTest::RunTest(const FString &) {
    using Access = UMythicSettingAccess;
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
    Access::BeginStaging();
    for (auto *Row : {Left, Side, Distance, Third, First}) Originals.Add(Row, Access::ReadCommittedValue(*Row));
    ON_SCOPE_EXIT {
        Access::RevertStaged();
        for (const auto &Entry : Originals) Access::WriteValue(*Entry.Key, Entry.Value);
        Access::CommitStaged();
    };
    for (auto *Row : {Side, Distance, Third, First}) {
        float Low = 0, High = 0, Default = 0;
        TestTrue(TEXT("The camera has a bounded slider"),
            UMythicUserSettings::GetClampedPropertyRange(Row->SourceName, Low, High, Default));
        TestEqual(TEXT("Slider floor agrees with the camera"), Row->MinValue, Low);
        TestEqual(TEXT("Slider ceiling agrees with the camera"), Row->MaxValue, High);
        TestEqual(TEXT("Reset matches the authored camera"), Row->DefaultValue, Default);
    }
    Access::WriteValue(*Left, Originals[Left] > 0.f ? 0.f : 1.f);
    TestTrue(TEXT("Shoulder changes leave the display alone"), Access::OnlyCameraAndScaleChanged());
    const auto *Scale = Find(UMythicUserSettings::UIScaleKey());
    const auto *Audio = Find(UMythicUserSettings::InterfaceVolumeKey());
    if (!Scale || !Audio) return false;
    const auto StageAnotherValue = [](const FMythicSettingDefinition &Row) {
        Access::WriteValue(Row, Access::ReadCommittedValue(Row) == Row.MinValue ? Row.MaxValue : Row.MinValue);
    };
    StageAnotherValue(*Scale);
    TestTrue(TEXT("Changing scale and shoulder together avoids a display reset"), Access::OnlyCameraAndScaleChanged());
    Access::WriteValue(*Left, Originals[Left]);
    TestTrue(TEXT("Scale alone avoids a display reset"), Access::OnlyCameraAndScaleChanged());
    StageAnotherValue(*Audio);
    TestFalse(TEXT("Mixed changes still apply audio"), Access::OnlyCameraAndScaleChanged());
    Access::RevertStaged();
    Access::WriteValue(*Left, 1.f);
    Access::WriteValue(*Side, Side->MaxValue);
    Access::WriteValue(*Distance, Distance->MinValue);
    Access::WriteValue(*First, First->MaxValue);
    Access::WriteValue(*Third, Third->MinValue);
    TestEqual(TEXT("Left shoulder previews on the other side"), Settings->GetSignedShoulderOffset(), -Side->MaxValue);
    TestEqual(TEXT("Preview does not overwrite saved zoom"), Access::ReadCommittedValue(*Distance), Originals[Distance]);
    TestEqual(TEXT("Zoom previews live"), Settings->GetThirdPersonDistance(), Distance->MinValue);
    TestEqual(TEXT("First-person angle previews independently"), Settings->GetFirstPersonFOV(), First->MaxValue);
    TestEqual(TEXT("Third-person angle previews independently"), Settings->GetThirdPersonFOV(), Third->MinValue);
    Access::RevertStaged();
    TestEqual(TEXT("Cancel restores zoom"), Settings->GetThirdPersonDistance(), Originals[Distance]);
    TestEqual(TEXT("Cancel restores the angle"), Settings->GetFirstPersonFOV(), Originals[First]);

    Access::WriteValue(*Left, 0.f);
    Access::WriteValue(*Side, Side->MaxValue);
    Access::CommitStaged();
    TestEqual(TEXT("Apply commits the right shoulder"), Settings->GetSignedShoulderOffset(), Side->MaxValue);
    for (const auto &Entry : Originals) Access::StageDefault(*Entry.Key);
    Access::CommitStaged();
    TestTrue(TEXT("Default camera leaves the centre clear"), Settings->GetSignedShoulderOffset() > 0.f);
    TestEqual(TEXT("Reset lets the authored zoom work"), Settings->GetThirdPersonDistance(), 1.f);
    return true;
}
