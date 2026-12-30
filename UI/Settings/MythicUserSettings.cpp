// Copyright Stellar Games. All Rights Reserved.

#include "MythicUserSettings.h"

#include "AudioDevice.h"
#include "UI/MythicUIStyle.h"
#include "Engine/Engine.h"
#include "Engine/UserInterfaceSettings.h"
#include "UI/Settings/MythicSettingAccess.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "Performance/MaxTickRateHandlerModule.h"
#include "Features/IModularFeatures.h"
#include "RHI.h"
#include "RenderUtils.h"
#if MYTHIC_WITH_DLSS
#include "DLSSLibrary.h"
#include "StreamlineLibraryDLSSG.h"
#endif
#include "Misc/App.h"
#include "Scalability.h"

namespace {
constexpr float CameraShakeScales[] = {0.0f, 0.25f, 0.5f, 1.0f};
}

UMythicUserSettings::UMythicUserSettings() : SubtitleBacking(FMythicUIStyle::Get().SubtitleBackingDefault) {}

UMythicUserSettings *UMythicUserSettings::Get() {
    return GEngine ? Cast<UMythicUserSettings>(GEngine->GetGameUserSettings()) : nullptr;
}

float UMythicUserSettings::GetInterfaceVolume() const {
    return FMath::Clamp(InterfaceVolume, 0.f, 1.f);
}

void UMythicUserSettings::SetMasterVolume(float NewVolume) {
    MasterVolume = FMath::Clamp(NewVolume, 0.0f, 1.0f);
    ApplyMasterVolume();
}

void UMythicUserSettings::SetInvertLookY(bool bInvert) {
    bInvertLookY = bInvert;
}

void UMythicUserSettings::SetLookSensitivity(float NewSensitivity) {
    LookSensitivity = FMath::Clamp(NewSensitivity, 0.1f, 3.0f);
}

void UMythicUserSettings::SetAntiAliasingMethod(int32 Method) {
    AntiAliasingMethod = FMath::Clamp(Method, 0, 5);
    ApplyImageSettings();
    ApplyRenderingSettings();
}

void UMythicUserSettings::SetSharpness(float NewSharpness) {
    Sharpness = NewSharpness < 0.0f ? -1.0f : FMath::Clamp(NewSharpness, 0.0f, 1.0f);
    ApplyImageSettings();
    ApplyRenderingSettings();
}

TConstArrayView<FName> UMythicUserSettings::HUDKeys() {
    static const TArray<FName> Names = {
        GET_MEMBER_NAME_CHECKED(UMythicUserSettings, HUDVitals),
        GET_MEMBER_NAME_CHECKED(UMythicUserSettings, HUDSkills),
        GET_MEMBER_NAME_CHECKED(UMythicUserSettings, HUDCompass),
        GET_MEMBER_NAME_CHECKED(UMythicUserSettings, HUDClock),
        GET_MEMBER_NAME_CHECKED(UMythicUserSettings, HUDTasks),
        GET_MEMBER_NAME_CHECKED(UMythicUserSettings, HUDParty),
        GET_MEMBER_NAME_CHECKED(UMythicUserSettings, HUDPickups),
        GET_MEMBER_NAME_CHECKED(UMythicUserSettings, HUDMarkers),
    };
    return Names;
}

EMythicHUDMode UMythicUserSettings::HUDMode(EMythicHUDGroup Group) const {
    switch (Group) {
    case EMythicHUDGroup::Vitals: return HUDVitals;
    case EMythicHUDGroup::Skills: return HUDSkills;
    case EMythicHUDGroup::Compass: return HUDCompass;
    case EMythicHUDGroup::Clock: return HUDClock;
    case EMythicHUDGroup::Tasks: return HUDTasks;
    case EMythicHUDGroup::Party: return HUDParty;
    case EMythicHUDGroup::Pickups: return HUDPickups;
    case EMythicHUDGroup::Markers: return HUDMarkers;
    default: return EMythicHUDMode::Contextual;
    }
}

void UMythicUserSettings::SetHUDGroups(EMythicHUDMode Mode) {
    bAlwaysShowHUD = false;
    HUDVitals = HUDSkills = HUDCompass = HUDClock = Mode;
    HUDTasks = HUDParty = HUDPickups = HUDMarkers = Mode;
}

bool UMythicUserSettings::GetAlwaysShowHUD() const {
    return HUDVitals == EMythicHUDMode::Always && HUDSkills == HUDVitals && HUDCompass == HUDVitals && HUDClock == HUDVitals
        && HUDTasks == HUDVitals && HUDParty == HUDVitals && HUDPickups == HUDVitals && HUDMarkers == HUDVitals;
}

void UMythicUserSettings::SetAlwaysShowHUD(bool bAlways) {
    SetHUDGroups(bAlways ? EMythicHUDMode::Always : EMythicHUDMode::Contextual);
    OnAccessibilityChanged.Broadcast();
    OnInterfaceChanged.Broadcast();
}

void UMythicUserSettings::SetNavigationLabels(bool bShow) {
    if (bNavigationLabels == bShow) return;
    bNavigationLabels = bShow;
    OnAccessibilityChanged.Broadcast();
}

void UMythicUserSettings::SetShowHarvestPrompts(bool bShow) {
    if (bShowHarvestPrompts == bShow) {
        return;
    }
    bShowHarvestPrompts = bShow;
    OnAccessibilityChanged.Broadcast();
}

uint8 UMythicUserSettings::GetInteractionMarkerRange() const {
    return FMath::Min(InteractionMarkerRange, static_cast<uint8>(EMarkerRange::Far));
}

void UMythicUserSettings::SetInteractionMarkerRange(uint8 Range) {
    const uint8 Previous = GetInteractionMarkerRange();
    InteractionMarkerRange = FMath::Min(Range, static_cast<uint8>(EMarkerRange::Far));
    if (InteractionMarkerRange != Previous) {
        OnInterfaceChanged.Broadcast();
    }
}

float UMythicUserSettings::GetInteractionMarkerRangeCentimeters() const {
    if (HUDMarkers == EMythicHUDMode::Off) return 0.f;
    const auto &Style = FMythicUIStyle::Get();
    switch (static_cast<EMarkerRange>(GetInteractionMarkerRange())) {
    case EMarkerRange::Near: return Style.MarkerNear;
    case EMarkerRange::Standard: return Style.MarkerStandard;
    case EMarkerRange::Far: return Style.MarkerFar;
    default: return 0.0f;
    }
}

uint8 UMythicUserSettings::GetCameraShakeIntensity() const {
    return CameraShakeIntensity < UE_ARRAY_COUNT(CameraShakeScales) ? CameraShakeIntensity : DefaultCameraShakeIntensity;
}

void UMythicUserSettings::SetCameraShakeIntensity(uint8 Intensity) {
    CameraShakeIntensity = Intensity < UE_ARRAY_COUNT(CameraShakeScales) ? Intensity : DefaultCameraShakeIntensity;
}

float UMythicUserSettings::GetCameraShakeScale() const {
    return CameraShakeScales[GetCameraShakeIntensity()];
}

void UMythicUserSettings::ApplyImageSettings() const {
    PushCVar(TEXT("r.AntiAliasingMethod"), AntiAliasingMethod == 3 ? 4 : AntiAliasingMethod);
    PushCVar(TEXT("r.Tonemapper.Sharpen"), Sharpness);
    PushCVar(TEXT("r.MotionBlurQuality"), MotionBlurQuality);
    PushCVar(TEXT("r.BloomQuality"), bBloom ? 5 : 0);
    PushCVar(TEXT("r.MaxAnisotropy"), MaxAnisotropy);
    PushCVar(TEXT("r.VT.MaxAnisotropy"), MaxAnisotropy);
}

namespace {
// Reflex reaches the engine as a modular feature, not a cvar, so the lookup is by feature name and returns
// nothing at all when the plugin is absent. That is the honest availability check.
IMaxTickRateHandlerModule *FindReflexHandler() {
    const FName FeatureName = IMaxTickRateHandlerModule::GetModularFeatureName();
    IModularFeatures &Features = IModularFeatures::Get();
    const int32 Count = Features.GetModularFeatureImplementationCount(FeatureName);
    for (int32 i = 0; i < Count; ++i) {
        if (IMaxTickRateHandlerModule *Handler = static_cast<IMaxTickRateHandlerModule *>(
                Features.GetModularFeatureImplementation(FeatureName, i))) {
            return Handler;
        }
    }
    return nullptr;
}
}

#if MYTHIC_WITH_DLSS
namespace {
// The quality ladder we expose, in the order the player steps through it. Auto and UltraQuality are left out:
// Auto is not a real mode (the plugin says so in its own tooltip) and UltraQuality is unsupported on most cards.
const UDLSSMode GDLSSModes[] = {
    UDLSSMode::Off, UDLSSMode::DLAA, UDLSSMode::Quality,
    UDLSSMode::Balanced, UDLSSMode::Performance, UDLSSMode::UltraPerformance,
};

const EStreamlineDLSSGMode GFrameGenModes[] = {
    EStreamlineDLSSGMode::Off, EStreamlineDLSSGMode::Auto,
    EStreamlineDLSSGMode::On2X, EStreamlineDLSSGMode::On3X, EStreamlineDLSSGMode::On4X,
};
}
#endif

namespace {
/**
 * The DLSS plugin refuses every query until PostEngineInit and logs an error for each one. Settings are
 * applied during engine init, so without this every launch printed errors and answered nothing useful.
 */
bool IsDLSSQueryable() {
    return GIsRunning;
}
}

bool UMythicUserSettings::IsDLSSAvailable() {
#if MYTHIC_WITH_DLSS
    if (!IsDLSSQueryable()) {
        return false;
    }
    // Asks the plugin, not the vendor: an NVIDIA card too old for DLSS, or one with a stale driver, says no
    // here and the row greys out rather than offering a mode that silently does nothing.
    return UDLSSLibrary::IsDLSSSupported();
#else
    return false;
#endif
}

bool UMythicUserSettings::IsFrameGenerationAvailable() {
#if MYTHIC_WITH_DLSS
    if (!IsDLSSQueryable()) {
        return false;
    }
    // Separate from IsDLSSAvailable on purpose - frame generation needs a 40-series card or newer, so a 30-series
    // player gets upscaling but not this.
    return UStreamlineLibraryDLSSG::IsDLSSGSupported();
#else
    return false;
#endif
}

bool UMythicUserSettings::IsHardwareRayTracingAvailable() {
    // Covers both halves: the project must have ray tracing compiled in, and the card must support it.
    // Offering the option without this check gives a row that looks live and changes nothing.
    return IsRayTracingEnabled();
}

bool UMythicUserSettings::IsRayReconstructionAvailable() {
#if MYTHIC_WITH_DLSS
    if (!IsDLSSQueryable()) {
        return false;
    }
    return UDLSSLibrary::IsDLSSRRSupported();
#else
    return false;
#endif
}

void UMythicUserSettings::ApplyDLSS() const {
#if MYTHIC_WITH_DLSS
    // Deferred rather than dropped: the settings the player saved must still take effect on this launch.
    if (!IsDLSSQueryable()) {
        static bool bDeferred = false;
        if (!bDeferred) {
            bDeferred = true;
            FCoreDelegates::GetOnPostEngineInit().AddLambda([]() {
                if (UMythicUserSettings *Settings = UMythicUserSettings::Get()) {
                    Settings->ApplyDLSS();
                }
            });
        }
        return;
    }
    if (UDLSSLibrary::IsDLSSSupported()) {
        const int32 Index = FMath::Clamp(DLSSMode, 0, UE_ARRAY_COUNT(GDLSSModes) - 1);
        const UDLSSMode Mode = GDLSSModes[Index];
        if (Mode == UDLSSMode::Off || UDLSSLibrary::IsDLSSModeSupported(Mode)) {
            UDLSSLibrary::SetDLSSMode(GEngine ? GEngine->GetCurrentPlayWorld() : nullptr, Mode);
        }
    }
    if (UDLSSLibrary::IsDLSSRRSupported()) {
        UDLSSLibrary::EnableDLSSRR(bRayReconstruction);
    }
    if (UStreamlineLibraryDLSSG::IsDLSSGSupported()) {
        const int32 Index = FMath::Clamp(FrameGenerationMode, 0, UE_ARRAY_COUNT(GFrameGenModes) - 1);
        const EStreamlineDLSSGMode Mode = GFrameGenModes[Index];
        if (Mode == EStreamlineDLSSGMode::Off || UStreamlineLibraryDLSSG::IsDLSSGModeSupported(Mode)) {
            UStreamlineLibraryDLSSG::SetDLSSGMode(Mode);
        }
    }
#endif
}

void UMythicUserSettings::SetDLSSMode(int32 Mode) {
    DLSSMode = FMath::Clamp(Mode, 0, 5);
    ApplyDLSS();
}

void UMythicUserSettings::SetFrameGenerationMode(int32 Mode) {
    FrameGenerationMode = FMath::Clamp(Mode, 0, 4);
    ApplyDLSS();
}

void UMythicUserSettings::SetRayReconstruction(bool bEnabled) {
    bRayReconstruction = bEnabled;
    ApplyDLSS();
}

bool UMythicUserSettings::IsNvidiaGpu() {
    return IsRHIDeviceNVIDIA();
}

bool UMythicUserSettings::IsReflexAvailable() {
    IMaxTickRateHandlerModule *Handler = FindReflexHandler();
    // GetAvailable() also covers the driver version, so a card old enough to lack Reflex reports false here
    // rather than silently accepting a mode it cannot honour.
    return Handler && Handler->GetAvailable();
}

void UMythicUserSettings::ApplyReflex() const {
    IMaxTickRateHandlerModule *Handler = FindReflexHandler();
    if (!Handler || !Handler->GetAvailable()) {
        return;
    }
    const bool bOn = ReflexMode > 0;
    Handler->SetEnabled(bOn);
    // Bit 0 is low latency, bit 1 is boost.
    Handler->SetFlags(bOn ? (ReflexMode >= 2 ? 3u : 1u) : 0u);
}

void UMythicUserSettings::SetReflexMode(int32 Mode) {
    ReflexMode = FMath::Clamp(Mode, 0, 2);
    ApplyReflex();
}

void UMythicUserSettings::ApplyRenderingSettings() const {
    // 0 off, 1 SSAO, 2 GTAO. Levels is the actual off switch; the method only picks the solver.
    PushCVar(TEXT("r.AmbientOcclusionLevels"), AmbientOcclusionMode == 0 ? 0 : -1);
    PushCVar(TEXT("r.AmbientOcclusion.Method"), AmbientOcclusionMode == 2 ? 1 : 0);
    if (AmbientOcclusionMode == 2) {
        // The owner's authored GTAO profile. Normals on and four angles is the quality/cost point they chose;
        // the spatial filter is off deliberately, so do not "fix" it back on.
        PushCVar(TEXT("r.GTAO.UseNormals"), 1);
        PushCVar(TEXT("r.GTAO.NumAngles"), 4);
        PushCVar(TEXT("r.GTAO.SpatialFilter"), 0);
    }

    // Software and hardware ray tracing are both Lumen; only the tracing backend differs. Anything past
    // hardware is a different method entirely.
    const bool bLumen = GlobalIlluminationMethod <= 1;
    const bool bHardware = GlobalIlluminationMethod == 1 && IsHardwareRayTracingAvailable();
    PushCVar(TEXT("r.DynamicGlobalIlluminationMethod"),
             bLumen ? 1 : (GlobalIlluminationMethod == 2 ? 2 : 0));
    PushCVar(TEXT("r.Lumen.HardwareRayTracing"), bHardware ? 1 : 0);

    // Lumen reflections follow the same tracing backend as Lumen GI, so reflections only choose the method.
    PushCVar(TEXT("r.ReflectionMethod"), ReflectionMethod);
    PushCVar(TEXT("r.Shadow.Virtual.Enable"), bVirtualShadowMaps ? 1 : 0);
    PushCVar(TEXT("r.Nanite"), bNanite ? 1 : 0);
}

void UMythicUserSettings::SetAmbientOcclusionMode(int32 Mode) {
    AmbientOcclusionMode = FMath::Clamp(Mode, 0, 2);
    ApplyRenderingSettings();
}

void UMythicUserSettings::SetGlobalIlluminationMethod(int32 Method) {
    GlobalIlluminationMethod = FMath::Clamp(Method, 0, 3);
    ApplyRenderingSettings();
}

void UMythicUserSettings::SetReflectionMethod(int32 Method) {
    ReflectionMethod = FMath::Clamp(Method, 0, 2);
    ApplyRenderingSettings();
}

void UMythicUserSettings::SetVirtualShadowMaps(bool bEnabled) {
    bVirtualShadowMaps = bEnabled;
    ApplyRenderingSettings();
}

void UMythicUserSettings::SetNanite(bool bEnabled) {
    bNanite = bEnabled;
    ApplyRenderingSettings();
}

void UMythicUserSettings::ApplyMasterVolume() const {
    if (!GEngine) {
        return;
    }
    if (FAudioDeviceHandle Device = GEngine->GetMainAudioDevice()) {
        Device->SetTransientPrimaryVolume(MasterVolume);
    }
}


void UMythicUserSettings::PushCVar(const TCHAR *Name, int32 Value) {
    if (IConsoleVariable *CVar = IConsoleManager::Get().FindConsoleVariable(Name)) {
        CVar->Set(Value, ECVF_SetByGameOverride);
    }
}

void UMythicUserSettings::PushCVar(const TCHAR *Name, float Value) {
    if (IConsoleVariable *CVar = IConsoleManager::Get().FindConsoleVariable(Name)) {
        CVar->Set(Value, ECVF_SetByGameOverride);
    }
}


void UMythicUserSettings::SetDisplayGamma(float NewGamma) {
    DisplayGamma = FMath::Clamp(NewGamma, 0.5f, 5.0f);
    ApplyDisplayGamma();
}

void UMythicUserSettings::ApplyDisplayGamma() const {
    if (GEngine) {
        GEngine->DisplayGamma = DisplayGamma;
    }
}

void UMythicUserSettings::SetBackgroundFrameRateLimit(float NewLimit) {
    BackgroundFrameRateLimit = FMath::Clamp(NewLimit, 0.0f, 240.0f);
    ApplyFrameRateLimit();
}

float UMythicUserSettings::GetEffectiveFrameRateLimit() {
    if (BackgroundFrameRateLimit > 0.0f && FApp::IsGame() && !FApp::HasFocus()) {
        const float Foreground = Super::GetEffectiveFrameRateLimit();
        return Foreground > 0.0f ? FMath::Min(Foreground, BackgroundFrameRateLimit) : BackgroundFrameRateLimit;
    }
    return Super::GetEffectiveFrameRateLimit();
}

void UMythicUserSettings::ApplyFrameRateLimit() {
    UGameUserSettings::SetFrameRateLimitCVar(GetEffectiveFrameRateLimit());
}


void UMythicUserSettings::SetMotionBlurQuality(int32 Quality) {
    MotionBlurQuality = FMath::Clamp(Quality, 0, 4);
    ApplyImageSettings();
}

void UMythicUserSettings::SetBloom(bool bEnabled) {
    bBloom = bEnabled;
    ApplyImageSettings();
}

void UMythicUserSettings::SetMaxAnisotropy(int32 Samples) {
    MaxAnisotropy = FMath::Clamp(Samples, 1, 16);
    ApplyImageSettings();
}


void UMythicUserSettings::SetMuteWhenUnfocused(bool bMute) {
    bMuteWhenUnfocused = bMute;
    ApplyAudioSettings();
}

void UMythicUserSettings::ApplyAudioSettings() const {
    ApplyMasterVolume();
    FApp::SetUnfocusedVolumeMultiplier(bMuteWhenUnfocused ? 0.0f : 1.0f);
}


void UMythicUserSettings::SetMouseLookSensitivity(float V) {
    MouseLookSensitivity = FMath::Clamp(V, 0.1f, 3.0f);
    OnInputSettingsChanged.Broadcast();
}

void UMythicUserSettings::SetGamepadLookSensitivity(float V) {
    GamepadLookSensitivity = FMath::Clamp(V, 0.1f, 3.0f);
    OnInputSettingsChanged.Broadcast();
}

void UMythicUserSettings::SetVerticalLookScale(float V) {
    VerticalLookScale = FMath::Clamp(V, 0.5f, 1.5f);
    OnInputSettingsChanged.Broadcast();
}

void UMythicUserSettings::SetInvertLookX(bool bInvert) {
    bInvertLookX = bInvert;
    OnInputSettingsChanged.Broadcast();
}

void UMythicUserSettings::SetGamepadDeadzoneLeft(float V) {
    GamepadDeadzoneLeft = FMath::Clamp(V, 0.0f, 0.4f);
    OnInputSettingsChanged.Broadcast();
}

void UMythicUserSettings::SetGamepadDeadzoneRight(float V) {
    GamepadDeadzoneRight = FMath::Clamp(V, 0.0f, 0.4f);
    OnInputSettingsChanged.Broadcast();
}

void UMythicUserSettings::SetVibrationScale(float Scale) {
    VibrationScale = FMath::Clamp(Scale, 0.0f, 1.0f);
    ApplyVibration();
}

void UMythicUserSettings::ApplyVibration() const {
    if (!GEngine) {
        return;
    }
    for (const FWorldContext &Ctx : GEngine->GetWorldContexts()) {
        if (const UWorld *World = Ctx.World()) {
            if (APlayerController *PC = World->GetFirstPlayerController()) {
                PC->bForceFeedbackEnabled = VibrationScale > 0.0f;
                PC->ForceFeedbackScale = VibrationScale;
            }
        }
    }
}


bool UMythicUserSettings::UseRescueHeartbeat(const UMythicSettingAccess *Draft) const {
    return Draft ? Draft->ReadPreview(GET_MEMBER_NAME_CHECKED(UMythicUserSettings, bRescueHeartbeat), bRescueHeartbeat) > .5f : bRescueHeartbeat;
}

FMythicSubtitleStyle UMythicUserSettings::SubtitleStyle(const UMythicSettingAccess *Draft) const {
    const auto Read = [Draft](FName Name, float Value) {
        return Draft ? Draft->ReadPreview(Name, Value) : Value;
    };
    const float Scale = Read(SubtitleScaleKey(), SubtitleScale);
    const float Backing = Read(SubtitleBackingKey(), SubtitleBacking);
    return {
        FMath::IsFinite(Scale) ? FMath::Clamp(Scale, FMythicUIStyle::Get().SubtitleSizes.X, FMythicUIStyle::Get().SubtitleSizes.Y) : 1.f,
        FMath::IsFinite(Backing) ? FMath::Clamp(Backing, 0.f, 1.f) : FMythicUIStyle::Get().SubtitleBackingDefault,
        Read(SpeakersKey(), bSpeakerNames) > .5f,
        Read(CaptionsKey(), bSoundCaptions) > .5f
    };
}

bool UMythicUserSettings::UseFallenColour(const UMythicSettingAccess *Draft) const {
    return Draft ? Draft->ReadPreview(GET_MEMBER_NAME_CHECKED(UMythicUserSettings, bFallenColour), bFallenColour) > .5f : bFallenColour;
}

float UMythicUserSettings::GetSignedShoulderOffset(const UMythicSettingAccess &Draft) const {
    const bool bLeft = Draft.ReadPreview(GET_MEMBER_NAME_CHECKED(UMythicUserSettings, bLeftShoulder), bLeftShoulder) > .5f;
    const float Offset = ShoulderOffsetRange.Clamp(Draft.ReadPreview(
        GET_MEMBER_NAME_CHECKED(UMythicUserSettings, ShoulderOffset), ShoulderOffset));
    return bLeft ? -Offset : Offset;
}

float UMythicUserSettings::GetThirdPersonDistance(const UMythicSettingAccess &Draft) const {
    return ThirdPersonDistanceRange.Clamp(Draft.ReadPreview(
        GET_MEMBER_NAME_CHECKED(UMythicUserSettings, ThirdPersonDistance), ThirdPersonDistance));
}

float UMythicUserSettings::GetThirdPersonFOV(const UMythicSettingAccess &Draft) const {
    return ThirdPersonFOVRange.Clamp(Draft.ReadPreview(
        GET_MEMBER_NAME_CHECKED(UMythicUserSettings, ThirdPersonFOV), ThirdPersonFOV));
}

float UMythicUserSettings::GetFirstPersonFOV(const UMythicSettingAccess &Draft) const {
    return FirstPersonFOVRange.Clamp(Draft.ReadPreview(
        GET_MEMBER_NAME_CHECKED(UMythicUserSettings, FirstPersonFOV), FirstPersonFOV));
}

bool UMythicUserSettings::GetClampedPropertyRange(const FName PropertyName, float &OutMin, float &OutMax,
                                                 float &OutDefault) {
    const auto SetRange = [&](FCameraRange Range) {
        OutMin = Range.Min;
        OutMax = Range.Max;
        OutDefault = Range.Default;
        return true;
    };
    if (PropertyName == GET_MEMBER_NAME_CHECKED(UMythicUserSettings, ShoulderOffset)) return SetRange(ShoulderOffsetRange);
    if (PropertyName == GET_MEMBER_NAME_CHECKED(UMythicUserSettings, ThirdPersonDistance)) return SetRange(ThirdPersonDistanceRange);
    if (PropertyName == GET_MEMBER_NAME_CHECKED(UMythicUserSettings, ThirdPersonFOV)) return SetRange(ThirdPersonFOVRange);
    if (PropertyName == GET_MEMBER_NAME_CHECKED(UMythicUserSettings, FirstPersonFOV)) return SetRange(FirstPersonFOVRange);
    if (PropertyName == MasterVolumeKey() || PropertyName == InterfaceVolumeKey() || PropertyName == MusicVolumeKey()
        || PropertyName == EffectsVolumeKey() || PropertyName == DialogueVolumeKey()) {
        OutMin = 0.f;
        OutMax = 1.f;
        OutDefault = 1.f;
        return true;
    }
    if (PropertyName == SubtitleScaleKey()) {
        OutMin = FMythicUIStyle::Get().SubtitleSizes.X;
        OutMax = FMythicUIStyle::Get().SubtitleSizes.Y;
        OutDefault = 1.f;
        return true;
    }
    if (PropertyName == SubtitleBackingKey()) {
        OutMin = 0.f;
        OutMax = 1.f;
        OutDefault = FMythicUIStyle::Get().SubtitleBackingDefault;
        return true;
    }
    if (PropertyName == ScreenInsetKey()) {
        OutMin = OutDefault = 0.f;
        OutMax = FMythicUIStyle::Get().ScreenInsetLimit;
        return true;
    }
    if (PropertyName == GET_MEMBER_NAME_CHECKED(UMythicUserSettings, UIScale)) {
        OutMin = MinUIScale;
        OutMax = MaxUIScale;
        OutDefault = DefaultUIScale;
        return true;
    }
    return false;
}

float UMythicUserSettings::GetScreenInset() const {
    return FMath::IsFinite(ScreenInset) ? FMath::Clamp(ScreenInset, 0.f, FMythicUIStyle::Get().ScreenInsetLimit) : 0.f;
}

void UMythicUserSettings::SetUIScale(float Scale) {
    UIScale = FMath::Clamp(Scale, MinUIScale, MaxUIScale);
    ApplyInterfaceSettings();
}

void UMythicUserSettings::ApplyInterfaceSettings() {
    // Clamped here rather than only in the setter: the settings catalog reaches this property through
    // reflection, which never passes SetUIScale, and a stale ini can hold anything at all.
    UIScale = FMath::Clamp(UIScale, MinUIScale, MaxUIScale);
    ScreenInset = GetScreenInset();
    const auto Reading = SubtitleStyle();
    SubtitleScale = Reading.Scale;
    SubtitleBacking = Reading.Backing;
    GetMutableDefault<UUserInterfaceSettings>()->ApplicationScale = UIScale;
    OnAccessibilityChanged.Broadcast();
    OnInterfaceChanged.Broadcast();
}

void UMythicUserSettings::SetHUDOpacity(float Opacity) {
    HUDOpacity = FMath::Clamp(Opacity, 0.4f, 1.0f);
    OnAccessibilityChanged.Broadcast();
}

void UMythicUserSettings::SetDamageNumberMode(uint8 Mode) {
    DamageNumberMode = FMath::Min<uint8>(Mode, 2);
    OnInterfaceChanged.Broadcast();
}

void UMythicUserSettings::SetDamageNumberScale(float Scale) {
    DamageNumberScale = FMath::Clamp(Scale, 0.75f, 1.5f);
    OnInterfaceChanged.Broadcast();
}

void UMythicUserSettings::SetShowItemRollRanges(const bool bShow) {
    if (bShowItemRollRanges == bShow) {
        return;
    }
    bShowItemRollRanges = bShow;
    OnInterfaceChanged.Broadcast();
}

void UMythicUserSettings::SetCompareAllItemAffixes(const bool bCompareAll) {
    if (bCompareAllItemAffixes == bCompareAll) {
        return;
    }
    bCompareAllItemAffixes = bCompareAll;
    OnInterfaceChanged.Broadcast();
}

void UMythicUserSettings::SetNameplatePresentationMode(const EMythicNameplatePresentationMode Mode) {
    if (NameplatePresentationMode == Mode) {
        return;
    }
    NameplatePresentationMode = Mode;
    OnInterfaceChanged.Broadcast();
}

void UMythicUserSettings::SetNameplateScale(const float Scale) {
    const float Clamped = FMath::Clamp(Scale, 0.75f, 1.5f);
    if (FMath::IsNearlyEqual(NameplateScale, Clamped)) {
        return;
    }
    NameplateScale = Clamped;
    OnInterfaceChanged.Broadcast();
}

void UMythicUserSettings::SetShowNameplateHealthPercent(const bool bShow) {
    if (bShowNameplateHealthPercent == bShow) {
        return;
    }
    bShowNameplateHealthPercent = bShow;
    OnInterfaceChanged.Broadcast();
}

void UMythicUserSettings::SetShowNameplateStatusText(const bool bShow) {
    if (bShowNameplateStatusText == bShow) {
        return;
    }
    bShowNameplateStatusText = bShow;
    OnInterfaceChanged.Broadcast();
}

void UMythicUserSettings::SetHighContrastNameplates(
    const bool bEnabled) {
    if (bHighContrastNameplates == bEnabled) {
        return;
    }
    bHighContrastNameplates = bEnabled;
    OnInterfaceChanged.Broadcast();
}

void UMythicUserSettings::SetReducedNameplateMotion(const bool bReduced) {
    if (bReducedNameplateMotion == bReduced) {
        return;
    }
    bReducedNameplateMotion = bReduced;
    OnInterfaceChanged.Broadcast();
}

int32 UMythicUserSettings::GetQualityPresetLevel() const {
    const Scalability::FQualityLevels &Q = ScalabilityQuality;
    const int32 Level = Q.ViewDistanceQuality;
    const int32 Groups[] = {
        Q.AntiAliasingQuality, Q.ShadowQuality, Q.GlobalIlluminationQuality, Q.ReflectionQuality,
        Q.PostProcessQuality, Q.TextureQuality, Q.EffectsQuality, Q.FoliageQuality, Q.ShadingQuality,
    };
    for (const int32 G : Groups) {
        if (G != Level) {
            return -1;
        }
    }
    return Level;
}

void UMythicUserSettings::SetOverallScalabilityLevel(int32 Value) {
    const float KeptRenderScale = GetRenderScale();
    Super::SetOverallScalabilityLevel(Value);
    ScalabilityQuality.ResolutionQuality = KeptRenderScale;
}

void UMythicUserSettings::SetRenderScale(float Percent) {
    ScalabilityQuality.ResolutionQuality = FMath::Clamp(Percent, 50.0f, 100.0f);
}

float UMythicUserSettings::GetRenderScale() const {
    const float Current = ScalabilityQuality.ResolutionQuality;
    return Current > 0.0f ? FMath::Clamp(Current, 50.0f, 100.0f) : 100.0f;
}

void UMythicUserSettings::ApplySettings(bool bCheckForCommandLineOverrides) {
    ScalabilityQuality.ResolutionQuality = GetRenderScale();
    Super::ApplySettings(bCheckForCommandLineOverrides);
}

/**
 * All the custom pushes live here, not in ApplySettings: the engine's boot path applies loaded settings through
 * this virtual, so a method chosen last session (anti-aliasing, ambient occlusion, global illumination...) only
 * reaches the renderer on the next launch if this override carries it. With them in ApplySettings alone the game
 * booted on renderer defaults while the ini held the player's choices - the settings screen then read that gap as
 * permanently "unapplied changes". ApplySettings still covers the in-session path: its Super calls back into this.
 */
void UMythicUserSettings::ApplyNonResolutionSettings() {
    Super::ApplyNonResolutionSettings();
    ApplyAudioSettings();
    ApplyImageSettings();
    ApplyRenderingSettings();
    ApplyReflex();
    ApplyDLSS();
    ApplyDisplayGamma();
    ApplyInterfaceSettings();
    ApplyVibration();
    ApplyFrameRateLimit();
}

void UMythicUserSettings::LoadSettings(bool bForceReload) {
    CameraShakeIntensity = DefaultCameraShakeIntensity;
    Super::LoadSettings(bForceReload);
    if (bAlwaysShowHUD) SetHUDGroups(EMythicHUDMode::Always);
    // Config values arrive without going through a setter.
    for (float *Level : {&MasterVolume, &InterfaceVolume, &MusicVolume, &EffectsVolume, &DialogueVolume}) {
        *Level = FMath::IsFinite(*Level) ? FMath::Clamp(*Level, 0.f, 1.f) : 1.f;
    }
    InteractionMarkerRange = GetInteractionMarkerRange();
    CameraShakeIntensity = GetCameraShakeIntensity();
    ShoulderOffset = ShoulderOffsetRange.Clamp(ShoulderOffset);
    ThirdPersonDistance = ThirdPersonDistanceRange.Clamp(ThirdPersonDistance);
    ThirdPersonFOV = ThirdPersonFOVRange.Clamp(ThirdPersonFOV);
    FirstPersonFOV = FirstPersonFOVRange.Clamp(FirstPersonFOV);
}

void UMythicUserSettings::SetToDefaults() {
    Super::SetToDefaults();
    MasterVolume = 1.0f;
    InterfaceVolume = 1.0f;
    MusicVolume = 1.f;
    EffectsVolume = 1.f;
    DialogueVolume = 1.f;
    bInvertLookY = false;
    LookSensitivity = 1.0f;
    AntiAliasingMethod = 4;
    Sharpness = 0.4f;
    SetHUDGroups(EMythicHUDMode::Contextual);
    bNavigationLabels = false;
    bShowHarvestPrompts = true;
    InteractionMarkerRange = static_cast<uint8>(EMarkerRange::Standard);
    CameraShakeIntensity = DefaultCameraShakeIntensity;
    DisplayGamma = 2.2f;
    BackgroundFrameRateLimit = 30.0f;
    MotionBlurQuality = 0;
    bBloom = true;
    MaxAnisotropy = 8;
    bMuteWhenUnfocused = true;
    MouseLookSensitivity = 1.0f;
    bHoldToCrouch = false;
    bLockYawAssist = false;
    GamepadLookSensitivity = 1.0f;
    VerticalLookScale = 1.0f;
    bInvertLookX = false;
    GamepadDeadzoneLeft = 0.15f;
    GamepadDeadzoneRight = 0.15f;
    VibrationScale = 1.0f;
    UIScale = DefaultUIScale;
    ScreenInset = 0.f;
    HUDOpacity = 1.0f;
    DamageNumberMode = 1;
    DamageNumberScale = 1.0f;
    bShowItemRollRanges = false;
    bCompareAllItemAffixes = false;
    NameplatePresentationMode = EMythicNameplatePresentationMode::Contextual;
    NameplateScale = 1.0f;
    bShowNameplateHealthPercent = false;
    bShowNameplateStatusText = false;
    bHighContrastNameplates = false;
    bReducedNameplateMotion = false;
    bReducedInterfaceMotion = false;
    bQuietFlashes = false;
    bOnePressActions = false;
    bRescueHeartbeat = true;
    bFallenColour = true;
    SubtitleScale = 1.f;
    SubtitleBacking = FMythicUIStyle::Get().SubtitleBackingDefault;
    bSpeakerNames = true;
    bSoundCaptions = false;
    bHighContrastInterface = false;
    FocusColour = 0;
    SignalPalette = 0;
    bFrameMenuSubject = true;
    bCameraVignette = false;
    bLeftShoulder = false;
    ShoulderOffset = ShoulderOffsetRange.Default;
    ThirdPersonDistance = ThirdPersonDistanceRange.Default;
    ThirdPersonFOV = ThirdPersonFOVRange.Default;
    FirstPersonFOV = FirstPersonFOVRange.Default;
    bAnnounceSightings = false;
    ScalabilityQuality.ResolutionQuality = 100.0f;
}
