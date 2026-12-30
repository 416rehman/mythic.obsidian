// Copyright Stellar Games. All Rights Reserved.

#include "UI/Settings/MythicUserSettings.h"

#include "Async/Async.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Tasks/Task.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace MythicPreferences {
    static bool Replace(const FString& Target, const FString& Contents) {
        IFileManager& Files = IFileManager::Get();
        const FString Folder = FPaths::GetPath(Target);
        if (!Files.MakeDirectory(*Folder, true) || (Files.FileExists(*Target) && Files.IsReadOnly(*Target))) return false;

        const FString Temp = FPaths::CreateTempFilename(*Folder, TEXT("MythicPreferences"));
        bool bSaved = FFileHelper::SaveStringToFile(Contents, *Temp,
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        if (bSaved) {
            // The generic file manager deletes the last good copy before attempting the move.
#if PLATFORM_WINDOWS
            bSaved = ::MoveFileExW(*Files.ConvertToAbsolutePathForExternalAppForWrite(*Temp),
                *Files.ConvertToAbsolutePathForExternalAppForWrite(*Target),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
            bSaved = FPlatformFileManager::Get().GetPlatformFile().MoveFile(*Target, *Temp);
#endif
        }
        if (!bSaved) Files.Delete(*Temp, false, false, true);
        return bSaved;
    }
}

struct FMythicPreferenceSave {
    FString File;
    FString Text;
    UE::Tasks::FTask Write;
    bool bFailed = false;
};

bool UMythicUserSettings::HasSaveError() const {
    return PreferenceSave && PreferenceSave->bFailed;
}

void UMythicUserSettings::SaveSettings() {
    // A queued menu write must never arrive after the engine's final save on exit.
    if (!bCapturingPreferences && PreferenceSave && PreferenceSave->Write.IsValid()) {
        PreferenceSave->Write.Wait();
    }
    Super::SaveSettings();
}

void UMythicUserSettings::SavePreferences(bool bApplyResolution) {
    // Engine serialization includes the live window position and scalability settings.
    const auto Save = [this, bApplyResolution]() {
        if (bApplyResolution) ApplySettings(false);
        else SaveSettings();
    };
    const IConsoleVariable* CanDefer = IConsoleManager::Get().FindConsoleVariable(TEXT("ini.SkipSaveIfPreSaveSucceeded"));
    if (!CanDefer || !CanDefer->GetBool() || OnUpdateCloudDataFromGameUserSettings.IsBound()) {
        Save();
        return;
    }

    const FString Target = FConfigCacheIni::GetDestIniFilename(*GGameUserSettingsIni, nullptr, *FPaths::GeneratedConfigDir());
    auto Request = MakeShared<FMythicPreferenceSave>();
    auto& Saving = FCoreDelegates::TSPreSaveConfigFileDelegate();
    const FDelegateHandle Capture = Saving.AddLambda([Target, Request](const TCHAR* File, const FString& Text, int32& Saved) {
        if (IsInGameThread() && Saved == 0 && FPaths::IsSamePath(Target, File)) {
            Request->File = File;
            Request->Text = Text;
            ++Saved;
        }
    });
    {
        TGuardValue<bool> CaptureGuard(bCapturingPreferences, true);
        Save();
    }
    Saving.Remove(Capture);
    // Automation and multi-process editor sessions can deliberately suppress all config writes.
    if (Request->File.IsEmpty()) return;
    StartPreferenceSave(Request);
}

void UMythicUserSettings::RetryPreferences() {
    if (HasSaveError()) StartPreferenceSave(PreferenceSave.ToSharedRef());
}

void UMythicUserSettings::StartPreferenceSave(TSharedRef<FMythicPreferenceSave> Request) {
    UE::Tasks::FTask Previous;
    if (PreferenceSave) Previous = PreferenceSave->Write;
    PreferenceSave = Request;
    Request->bFailed = false;
    auto Publish = [Owner = TWeakObjectPtr<UMythicUserSettings>(this), Request] {
        const bool bSaved = MythicPreferences::Replace(Request->File, Request->Text);
        AsyncTask(ENamedThreads::GameThread, [Owner, Request, bSaved] {
            if (!Owner.IsValid() || Owner->PreferenceSave != Request) return;
            if (bSaved) Owner->PreferenceSave.Reset();
            else Request->bFailed = true;
            Owner->OnPreferenceSaveChanged.Broadcast();
        });
    };
    Request->Write = Previous.IsValid()
        ? UE::Tasks::Launch(UE_SOURCE_LOCATION, MoveTemp(Publish), Previous)
        : UE::Tasks::Launch(UE_SOURCE_LOCATION, MoveTemp(Publish));
    OnPreferenceSaveChanged.Broadcast();
}
