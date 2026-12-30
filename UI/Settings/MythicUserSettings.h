// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameUserSettings.h"
#include "UI/MythicHUDSalience.h"
#include "MythicUserSettings.generated.h"

/** Player-selected ceiling for contextual entity presentation; gameplay safety and information entitlement still win. */
UENUM(BlueprintType)
enum class EMythicNameplatePresentationMode : uint8 {
    /** Hide optional awareness/context plates while retaining mandatory safety and current-target presentation. */
    Minimal,

    /** Use progressive Silent, Whisper, Context, Focus, and Inspect disclosure. */
    Contextual,

    /** Permit additional already-entitled context without exposing secret or off-screen information. */
    Expanded,
};

struct FMythicSubtitleStyle {
    float Scale;
    float Backing;
    bool bShowSpeaker;
    bool bSounds;
};

UCLASS(Config = GameUserSettings, ConfigDoNotCheckDefaults)
class MYTHIC_API UMythicUserSettings : public UGameUserSettings {
    GENERATED_BODY()

public:
    UMythicUserSettings();

    /** Convenience accessor, so callers do not have to cast the engine singleton themselves. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    static UMythicUserSettings *Get();

    UFUNCTION(BlueprintPure, Category="Mythic|Settings")
    bool GetHoldToCrouch() const { return bHoldToCrouch; }

    /** Optional local third-person camera following; never changes hit/target authority. */
    UFUNCTION(BlueprintPure, Category="Mythic|Settings")
    bool GetLockYawAssist() const { return bLockYawAssist; }

    UFUNCTION(BlueprintCallable, Category="Mythic|Settings")
    void SetLockYawAssist(bool bEnabled) { bLockYawAssist=bEnabled; OnInputSettingsChanged.Broadcast(); }

    UFUNCTION(BlueprintCallable, Category="Mythic|Settings")
    void SetHoldToCrouch(bool bHold) { bHoldToCrouch=bHold; OnInputSettingsChanged.Broadcast(); }

    /** Returns the master audio volume in the normalized 0..1 range. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetMasterVolume() const { return MasterVolume; }

    /** Set and apply immediately — a volume slider that only takes effect on Apply feels broken. Clamped to [0,1]. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetMasterVolume(float NewVolume);

    /** Fraction of the authored UI level, from silent to full. Master volume remains independent. */
    UFUNCTION(BlueprintPure, Category = "Audio")
    float GetInterfaceVolume() const;

    bool HasSeenComfort() const { return bSeenComfort; }
    /** Save the committed preferences. A retry never reads the open page or its draft. */
    void SavePreferences(bool bApplyResolution = false);
    void RetryPreferences();
    bool HasSaveError() const;
    FSimpleMulticastDelegate OnPreferenceSaveChanged;

    void ApplyComfort() { ApplyInterfaceSettings(); SavePreferences(); }
    void CompleteComfort() { bSeenComfort = true; SavePreferences(); }

    static FName SubtitleScaleKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, SubtitleScale); }
    static FName SubtitleBackingKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, SubtitleBacking); }
    static FName SpeakersKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, bSpeakerNames); }
    static FName CaptionsKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, bSoundCaptions); }
    FMythicSubtitleStyle SubtitleStyle(const class UMythicSettingAccess *Draft = nullptr) const;
    static FName SignalPaletteKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, SignalPalette); }
    static FName FocusColourKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, FocusColour); }
    static FName InterfaceMotionKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, bReducedInterfaceMotion); }
    static FName MusicVolumeKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, MusicVolume); }
    static FName EffectsVolumeKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, EffectsVolume); }
    static FName DialogueVolumeKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, DialogueVolume); }
    static FName MasterVolumeKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, MasterVolume); }
    static FName InterfaceVolumeKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, InterfaceVolume); }

    /** Invert the vertical look axis. Read by the camera input path. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool GetInvertLookY() const { return bInvertLookY; }

    /** Enables or disables inversion of the vertical look axis. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetInvertLookY(bool bInvert);

    /** Returns the legacy shared look-sensitivity multiplier. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetLookSensitivity() const { return LookSensitivity; }

    /** Clamped to [0.1, 3.0] — a sensitivity of zero would look like a broken controller, not a setting. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetLookSensitivity(float NewSensitivity);


    /** 0 None, 1 FXAA, 2 TAA, 3 MSAA, 4 TSR. Matches r.AntiAliasingMethod exactly. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    int32 GetAntiAliasingMethod() const { return AntiAliasingMethod; }

    /** Sets and applies the renderer anti-aliasing method. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetAntiAliasingMethod(int32 Method);

    /** Post-tonemap sharpening, 0..2. Temporal AA softens; this is how a player gets the edge back. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetSharpness() const { return Sharpness; }

    /** Sets post-tonemap sharpening, clamped to the supported range. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetSharpness(float NewSharpness);


    /** The preset is the common value of the editable groups, or Custom when they differ. */
    static FName HUDPresetKey() { return TEXT("HUDPreset"); }
    static TConstArrayView<FName> HUDKeys();
    EMythicHUDMode HUDMode(EMythicHUDGroup Group) const;

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool GetAlwaysShowHUD() const;

    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetAlwaysShowHUD(bool bAlways);

    /** Add the region, bearing and weather captions when the player reveals the HUD. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool GetNavigationLabels() const { return bNavigationLabels; }

    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetNavigationLabels(bool bShow);

    /**
     * Draw the prompt over a focused harvestable, naming the tool it needs.
     *
     * It is the only thing that says why a node will not yield, so it stays on by default. Players who know the tool
     * rules and want an unbroken view of the world turn it off; focus, tool gating and harvesting are untouched.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool GetShowHarvestPrompts() const { return bShowHarvestPrompts; }

    /** Shows or hides the harvest prompt. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetShowHarvestPrompts(bool bShow);

    /** Camera shake preference stored as the menu option index. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    uint8 GetCameraShakeIntensity() const;

    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetCameraShakeIntensity(uint8 Intensity);

    /** Local multiplier applied to camera shake amplitude. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetCameraShakeScale() const;

    /** The interaction marker setting index in the Accessibility options. */
    uint8 GetInteractionMarkerRange() const;
    void SetInteractionMarkerRange(uint8 Range);

    /** Maximum marker distance from the player, or zero with markers disabled. */
    float GetInteractionMarkerRangeCentimeters() const;

    DECLARE_MULTICAST_DELEGATE(FMythicAccessibilityChanged);
    FMythicAccessibilityChanged OnAccessibilityChanged;


    /**
     * Screen gamma. It lives on UEngine as a config property of its own, so we keep a copy and re-push it on load --
     * otherwise it reverts to 2.2 every boot and reads as "brightness does not save".
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetDisplayGamma() const { return DisplayGamma; }

    /** Sets and immediately applies the display gamma. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetDisplayGamma(float NewGamma);

    /** Frames per second while the window is not focused. 0 = no separate limit. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetBackgroundFrameRateLimit() const { return BackgroundFrameRateLimit; }

    /** Sets the frame-rate limit used while the application is unfocused; zero disables it. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetBackgroundFrameRateLimit(float NewLimit);

    void ApplyFrameRateLimit();


    /** 0 off .. 4 very high. Off by default: motion blur is the commonest motion-sickness trigger. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    int32 GetMotionBlurQuality() const { return MotionBlurQuality; }

    /** Sets motion-blur quality from off through very high. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetMotionBlurQuality(int32 Quality);

    /** Returns whether bloom is enabled. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool GetBloom() const { return bBloom; }

    /** Enables or disables bloom. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetBloom(bool bEnabled);

    /** Texture filtering, 1..16. Both r.MaxAnisotropy and its virtual-texture twin are pushed. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    int32 GetMaxAnisotropy() const { return MaxAnisotropy; }

    /** Sets the anisotropic-filtering sample count. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetMaxAnisotropy(int32 Samples);


    /**
     * Ambient occlusion: 0 off, 1 SSAO, 2 GTAO. GTAO is the newer ground-truth solver - it costs more and is
     * markedly better in interiors and under foliage, which is most of this game.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    int32 GetAmbientOcclusionMode() const { return AmbientOcclusionMode; }

    /** Sets the ambient-occlusion implementation. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetAmbientOcclusionMode(int32 Mode);

    /**
     * How indirect light is traced: 0 software ray tracing, 1 hardware ray tracing, 2 screen space, 3 none.
     *
     * Software and hardware are both Lumen - the difference is whether the traces run against a distance-field
     * approximation of the scene or against the real geometry on RT cores. That is why they are two entries in
     * one list rather than a separate toggle: a player picks how their light is traced, once.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    int32 GetGlobalIlluminationMethod() const { return GlobalIlluminationMethod; }

    /** Sets the global-illumination tracing method. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetGlobalIlluminationMethod(int32 Method);

    /** Reflections: 0 none, 1 Lumen, 2 screen space. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    int32 GetReflectionMethod() const { return ReflectionMethod; }

    /** Sets the reflection method. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetReflectionMethod(int32 Method);

    /** Returns whether virtual shadow maps are enabled. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool GetVirtualShadowMaps() const { return bVirtualShadowMaps; }

    /** Enables or disables virtual shadow maps. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetVirtualShadowMaps(bool bEnabled);

    /** Returns whether Nanite rendering is enabled. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool GetNanite() const { return bNanite; }

    /** Enables or disables Nanite rendering. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetNanite(bool bEnabled);

    /** True on an NVIDIA card. Gates the vendor-specific rows so they grey out rather than lying elsewhere. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    static bool IsNvidiaGpu();

    /** True when Reflex is present AND the driver supports it, so the row can grey out on its own terms. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    static bool IsReflexAvailable();

    /** NVIDIA Reflex low latency: 0 off, 1 on, 2 on plus boost. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    int32 GetReflexMode() const { return ReflexMode; }

    /** Sets NVIDIA Reflex to off, on, or on with boost. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetReflexMode(int32 Mode);

    /** True when the DLSS plugin is compiled in AND this card and driver can actually run it. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    static bool IsDLSSAvailable();

    /** Returns whether DLSS frame generation is available on this machine. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    static bool IsFrameGenerationAvailable();

    /** Returns whether DLSS ray reconstruction is available on this machine. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    static bool IsRayReconstructionAvailable();

    /** True when this machine can actually trace against real geometry. Gates the hardware option away. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    static bool IsHardwareRayTracingAvailable();

    /** 0 off, 1 DLAA, 2 Quality, 3 Balanced, 4 Performance, 5 Ultra Performance. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    int32 GetDLSSMode() const { return DLSSMode; }

    /** Sets the DLSS quality mode. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetDLSSMode(int32 Mode);

    /** 0 off, 1 auto, 2 two frames, 3 three, 4 four. Multi-frame needs a 50-series card. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    int32 GetFrameGenerationMode() const { return FrameGenerationMode; }

    /** Sets the DLSS frame-generation mode. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetFrameGenerationMode(int32 Mode);

    /** Returns whether DLSS ray reconstruction is enabled. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool GetRayReconstruction() const { return bRayReconstruction; }

    /** Enables or disables DLSS ray reconstruction. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetRayReconstruction(bool bEnabled);


    /** Returns whether audio is muted while the application is unfocused. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool GetMuteWhenUnfocused() const { return bMuteWhenUnfocused; }

    /** Enables or disables muting while the application is unfocused. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetMuteWhenUnfocused(bool bMute);


    /** Returns the mouse look-sensitivity multiplier. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetMouseLookSensitivity() const { return MouseLookSensitivity; }

    /** Sets the mouse look-sensitivity multiplier. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetMouseLookSensitivity(float V);

    /** Returns the gamepad look-sensitivity multiplier. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetGamepadLookSensitivity() const { return GamepadLookSensitivity; }

    /** Sets the gamepad look-sensitivity multiplier. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetGamepadLookSensitivity(float V);

    /** Multiplier on the vertical axis only, so a player can slow Y without slowing the turn. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetVerticalLookScale() const { return VerticalLookScale; }

    /** Sets the vertical-axis look multiplier. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetVerticalLookScale(float V);

    /** Returns whether the horizontal look axis is inverted. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool GetInvertLookX() const { return bInvertLookX; }

    /** Enables or disables inversion of the horizontal look axis. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetInvertLookX(bool bInvert);

    /** Returns the left-stick deadzone in the normalized 0..1 range. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetGamepadDeadzoneLeft() const { return GamepadDeadzoneLeft; }

    /** Sets the left-stick deadzone. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetGamepadDeadzoneLeft(float V);

    /** Returns the right-stick deadzone in the normalized 0..1 range. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetGamepadDeadzoneRight() const { return GamepadDeadzoneRight; }

    /** Sets the right-stick deadzone. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetGamepadDeadzoneRight(float V);

    /** Returns the gamepad-vibration strength in the normalized 0..1 range. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetVibrationScale() const { return VibrationScale; }

    /** Sets and applies the gamepad-vibration strength. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetVibrationScale(float Scale);

    void ApplyVibration() const;


    /**
     * The one range every writer of UI scale answers to.
     *
     * The catalog row authors its slider against these and the setter clamps against them, so a player
     * cannot drag to a value the clamp then quietly refuses. 0.75 is the floor because a crowded page has
     * to be shrinkable; above 1.25 the action bar stops fitting.
     */
    static constexpr float MinUIScale = 0.75f;
    static constexpr float MaxUIScale = 1.25f;
    static constexpr float DefaultUIScale = 1.0f;

    /**
     * Slider bounds for a property whose setter clamps, so catalog validation can reject a row that
     * offers values the clamp would refuse. False for a property with no clamp of its own.
     */
    static bool GetClampedPropertyRange(FName PropertyName, float &OutMin, float &OutMax, float &OutDefault);

    /** Returns the user-interface scale multiplier. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetUIScale() const { return UIScale; }

    static FName ScreenInsetKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, ScreenInset); }
    float GetScreenInset() const;
    static FName UIScaleKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, UIScale); }

    /** Sets and applies the user-interface scale multiplier, clamped to the shared UI-scale range. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetUIScale(float Scale);

    /** Returns the global HUD opacity in the normalized 0..1 range. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetHUDOpacity() const { return HUDOpacity; }

    /** Sets and applies the global HUD opacity. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetHUDOpacity(float Opacity);

    /** Returns combat-number visibility: 0 off, 1 damage you deal, 2 damage you deal and receive. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    uint8 GetDamageNumberMode() const { return DamageNumberMode; }

    /** Sets combat-number visibility: 0 off, 1 damage you deal, 2 damage you deal and receive. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetDamageNumberMode(uint8 Mode);

    /** Returns the accessibility scale applied to every combat number. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetDamageNumberScale() const { return DamageNumberScale; }

    /** Sets the accessibility scale applied to every combat number, clamped to the supported UI range. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetDamageNumberScale(float Scale);

    /** Returns whether authored affix roll ranges are visible throughout Item Details. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Item Details")
    bool GetShowItemRollRanges() const { return bShowItemRollRanges; }

    /** Enables or disables authored roll ranges globally in ordinary and comparison Item Details. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings|Item Details")
    void SetShowItemRollRanges(bool bShow);

    /** Returns whether comparison includes affixes present on only one of the two items. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Item Details")
    bool GetCompareAllItemAffixes() const { return bCompareAllItemAffixes; }

    /** Selects all-affix comparison or shared-affixes-only comparison. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings|Item Details")
    void SetCompareAllItemAffixes(bool bCompareAll);

    /** Returns the player's contextual entity-presentation ceiling; it never grants knowledge or reveals secret state. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Nameplates")
    EMythicNameplatePresentationMode GetNameplatePresentationMode() const { return NameplatePresentationMode; }

    /** Sets the entity-presentation ceiling and immediately revises every local-player director projection. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings|Nameplates")
    void SetNameplatePresentationMode(EMythicNameplatePresentationMode Mode);

    /** Returns the accessibility scale applied to overhead plates and the contextual action rail. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Nameplates")
    float GetNameplateScale() const { return NameplateScale; }

    /** Sets nameplate scale, clamps it to 0.75..1.5, and immediately refreshes local presentation. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings|Nameplates")
    void SetNameplateScale(float Scale);

    /** Returns whether Focus/current-target health may include a rounded percentage; exact health integers remain hidden. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Nameplates")
    bool GetShowNameplateHealthPercent() const { return bShowNameplateHealthPercent; }

    /** Enables or disables the rounded Focus/current-target health percentage without changing health-bar entitlement. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings|Nameplates")
    void SetShowNameplateHealthPercent(bool bShow);

    /** Returns whether visible status badges should include short localized text in addition to icon/shape. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Nameplates")
    bool GetShowNameplateStatusText() const { return bShowNameplateStatusText; }

    /** Enables or disables status text while retaining icon, shape, and safety-critical semantics. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings|Nameplates")
    void SetShowNameplateStatusText(bool bShow);

    /** Returns whether nameplate content uses the stronger localized accessibility scrim. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Nameplates")
    bool GetHighContrastNameplates() const { return bHighContrastNameplates || bHighContrastInterface; }

    /** Enables or disables high-contrast nameplate rendering without changing information disclosure. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings|Nameplates")
    void SetHighContrastNameplates(bool bEnabled);

    /** Returns whether plate transitions use reduced motion; state timing remains identical. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Nameplates")
    bool GetReducedNameplateMotion() const { return bReducedNameplateMotion || bReducedInterfaceMotion; }

    /** Keeps useful progress while stopping decorative motion on controls, plates and combat text. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Accessibility")
    bool GetReducedInterfaceMotion() const { return bReducedInterfaceMotion; }

    bool GetQuietFlashes() const { return bQuietFlashes; }
    bool GetOnePressActions() const { return bOnePressActions; }
    static FName OnePressKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, bOnePressActions); }
    static FName QuietFlashesKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, bQuietFlashes); }

    bool UseRescueHeartbeat(const class UMythicSettingAccess *Draft) const;
    bool UseFallenColour(const class UMythicSettingAccess *Draft) const;

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Accessibility")
    bool GetHighContrastInterface() const { return bHighContrastInterface; }

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Accessibility")
    uint8 GetFocusColour() const { return FocusColour; }

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Accessibility")
    uint8 GetSignalPalette() const { return SignalPalette; }

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Camera")
    bool GetFrameMenuSubject() const { return bFrameMenuSubject; }

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|Camera")
    bool GetCameraVignette() const { return bCameraVignette; }

    /** Preview the current shoulder and field of view without writing pending settings to disk. */
    float GetSignedShoulderOffset(const class UMythicSettingAccess &Draft) const;
    float GetThirdPersonDistance(const class UMythicSettingAccess &Draft) const;
    float GetThirdPersonFOV(const class UMythicSettingAccess &Draft) const;
    float GetFirstPersonFOV(const class UMythicSettingAccess &Draft) const;
    static FName FirstPersonLensKey() { return GET_MEMBER_NAME_CHECKED(UMythicUserSettings, FirstPersonFOV); }

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings|HUD")
    bool GetAnnounceSightings() const { return bAnnounceSightings; }

    /** Enables or disables reduced-motion nameplate fades and movement, then refreshes local presentation. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings|Nameplates")
    void SetReducedNameplateMotion(bool bReduced);

    /**
     * The quality preset the eleven scalability groups agree on, or -1 for Custom.
     *
     * NOT GetOverallScalabilityLevel(): that also demands ResolutionQuality match a fixed table, and our
     * render-scale restore guarantees it does not -- so the preset row would read "Custom" the moment it was set.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    int32 GetQualityPresetLevel() const;

    DECLARE_MULTICAST_DELEGATE(FMythicInputSettingsChanged);
    FMythicInputSettingsChanged OnInputSettingsChanged;

    DECLARE_MULTICAST_DELEGATE(FMythicInterfaceChanged);
    FMythicInterfaceChanged OnInterfaceChanged;

    virtual void ApplySettings(bool bCheckForCommandLineOverrides) override;
    virtual void ApplyNonResolutionSettings() override;
    virtual void LoadSettings(bool bForceReload = false) override;
    virtual void SaveSettings() override;
    virtual void SetToDefaults() override;

    virtual void SetOverallScalabilityLevel(int32 Value) override;

    virtual float GetEffectiveFrameRateLimit() override;

    /** Screen percentage, 25-100. Kept separate from the quality preset on purpose. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetRenderScale(float Percent);

    /** Returns the configured render scale as a percentage. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetRenderScale() const;

private:
    bool bCapturingPreferences = false;
    TSharedPtr<struct FMythicPreferenceSave> PreferenceSave;
    void StartPreferenceSave(TSharedRef<FMythicPreferenceSave> Request);
    void ApplyMasterVolume() const;

    UPROPERTY(Config)
    float MasterVolume = 1.0f;

    /** Level for the score before master volume, from silent (0) to full (1). */
    UPROPERTY(Config)
    float MusicVolume = 1.f;

    /** Level for world effects and weather before master volume, from silent (0) to full (1). */
    UPROPERTY(Config)
    float EffectsVolume = 1.f;

    /** Level for spoken dialogue before master volume, from silent (0) to full (1). */
    UPROPERTY(Config)
    float DialogueVolume = 1.f;

    /** Skip the initial comfort page after this player accepts it. Settings remain available from the title. */
    UPROPERTY(Config)
    bool bSeenComfort = false;

    /** Lower this from one to zero to quiet navigation, action hints, feedback and notifications. */
    UPROPERTY(Config)
    float InterfaceVolume = 1.0f;

    UPROPERTY(Config)
    bool bInvertLookY = false;

    UPROPERTY(Config)
    float LookSensitivity = 1.0f;

    void ApplyImageSettings() const;

    /** Pushes the renderer-feature cvars. Separate from image settings because these are the expensive ones. */
    void ApplyRenderingSettings() const;

    void ApplyReflex() const;

    void ApplyDLSS() const;

    UPROPERTY(Config)
    int32 AntiAliasingMethod = 4; // TSR: the engine default for UE5 and the right one for an open world

    UPROPERTY(Config)
    float Sharpness = 0.4f;

    /** Read once from older profiles. Saving writes false so later overrides survive a restart. */
    UPROPERTY(Config)
    bool bAlwaysShowHUD = false;

    void SetHUDGroups(EMythicHUDMode Mode);

    /** Health, ward and stamina outside danger and recovery. */
    UPROPERTY(Config)
    EMythicHUDMode HUDVitals = EMythicHUDMode::Contextual;

    /** Equipped actions between casts and responses to the player. */
    UPROPERTY(Config)
    EMythicHUDMode HUDSkills = EMythicHUDMode::Contextual;

    /** Show the bearing strip and destinations this player knows. */
    UPROPERTY(Config)
    EMythicHUDMode HUDCompass = EMythicHUDMode::Contextual;

    /** Show the local sky, weather and time of day. */
    UPROPERTY(Config)
    EMythicHUDMode HUDClock = EMythicHUDMode::Contextual;

    /** Show the current task the player follows in the Journal. */
    UPROPERTY(Config)
    EMythicHUDMode HUDTasks = EMythicHUDMode::Contextual;

    /** Ordinary party marks. Rescue and danger calls remain available. */
    UPROPERTY(Config)
    EMythicHUDMode HUDParty = EMythicHUDMode::Contextual;

    /** Item and coin pickups. Explicit trade receipts remain available. */
    UPROPERTY(Config)
    EMythicHUDMode HUDPickups = EMythicHUDMode::Contextual;

    /** Nearby discovery marks inside the chosen range. Action reach is unchanged. */
    UPROPERTY(Config)
    EMythicHUDMode HUDMarkers = EMythicHUDMode::Contextual;

    /** Off leaves just the compass marks, sky and time. On adds degrees, region, season and weather when the HUD is visible. */
    UPROPERTY(Config, Getter = GetNavigationLabels, Setter = SetNavigationLabels)
    bool bNavigationLabels = false;

    UPROPERTY(Config, Getter = GetShowHarvestPrompts, Setter = SetShowHarvestPrompts)
    bool bShowHarvestPrompts = true;

    enum class EMarkerRange : uint8 { Off, Near, Standard, Far };
    /** Local discovery ring distance from Off through Far. A higher choice reveals more objects without increasing action reach. */
    UPROPERTY(Config, Getter = GetInteractionMarkerRange, Setter = SetInteractionMarkerRange)
    uint8 InteractionMarkerRange = static_cast<uint8>(EMarkerRange::Standard);

    static constexpr uint8 DefaultCameraShakeIntensity = 1;

    UPROPERTY(Config, Getter = GetCameraShakeIntensity, Setter = SetCameraShakeIntensity)
    uint8 CameraShakeIntensity = DefaultCameraShakeIntensity;

    // ---- Display ----
    UPROPERTY(Config)
    float DisplayGamma = 2.2f;

    UPROPERTY(Config)
    float BackgroundFrameRateLimit = 30.0f;

    void ApplyDisplayGamma() const;

    // ---- Image ----
    UPROPERTY(Config)
    int32 MotionBlurQuality = 0;

    UPROPERTY(Config)
    bool bBloom = true;

    UPROPERTY(Config)
    int32 AmbientOcclusionMode = 2;

    UPROPERTY(Config)
    int32 GlobalIlluminationMethod = 0;

    UPROPERTY(Config)
    int32 ReflectionMethod = 1;

    UPROPERTY(Config)
    bool bVirtualShadowMaps = true;

    UPROPERTY(Config)
    bool bNanite = true;

    UPROPERTY(Config)
    int32 ReflexMode = 1;

    UPROPERTY(Config)
    int32 DLSSMode = 0;

    UPROPERTY(Config)
    int32 FrameGenerationMode = 0;

    UPROPERTY(Config)
    bool bRayReconstruction = false;

    UPROPERTY(Config)
    int32 MaxAnisotropy = 8;

    // ---- Audio ----
    UPROPERTY(Config)
    bool bMuteWhenUnfocused = true;

    void ApplyAudioSettings() const;

    // ---- Controls ----
    UPROPERTY(Config, Getter = GetHoldToCrouch, Setter = SetHoldToCrouch)
    bool bHoldToCrouch = false;

    UPROPERTY(Config, Getter = GetLockYawAssist, Setter = SetLockYawAssist)
    bool bLockYawAssist = false;

    UPROPERTY(Config, Getter = GetMouseLookSensitivity, Setter = SetMouseLookSensitivity)
    float MouseLookSensitivity = 1.0f;

    UPROPERTY(Config, Getter = GetGamepadLookSensitivity, Setter = SetGamepadLookSensitivity)
    float GamepadLookSensitivity = 1.0f;

    UPROPERTY(Config, Getter = GetVerticalLookScale, Setter = SetVerticalLookScale)
    float VerticalLookScale = 1.0f;

    UPROPERTY(Config, Getter = GetInvertLookX, Setter = SetInvertLookX)
    bool bInvertLookX = false;

    UPROPERTY(Config, Getter = GetGamepadDeadzoneLeft, Setter = SetGamepadDeadzoneLeft)
    float GamepadDeadzoneLeft = 0.15f;

    UPROPERTY(Config, Getter = GetGamepadDeadzoneRight, Setter = SetGamepadDeadzoneRight)
    float GamepadDeadzoneRight = 0.15f;

    UPROPERTY(Config)
    float VibrationScale = 1.0f;

    // ---- Interface ----
    UPROPERTY(Config)
    float UIScale = DefaultUIScale;

    /** Fraction of each edge reserved by the player, in addition to platform safe zones. */
    UPROPERTY(Config)
    float ScreenInset = 0.f;

    UPROPERTY(Config, Getter = GetHUDOpacity, Setter = SetHUDOpacity)
    float HUDOpacity = 1.0f;

    UPROPERTY(Config, Getter = GetDamageNumberMode, Setter = SetDamageNumberMode)
    uint8 DamageNumberMode = 1;

    UPROPERTY(Config)
    float DamageNumberScale = 1.0f;

    /** Saved global preference for showing authored roll ranges throughout Item Details. */
    UPROPERTY(Config)
    bool bShowItemRollRanges = false;

    /** Saved preference for comparing one-sided affixes instead of only stats present on both items. */
    UPROPERTY(Config)
    bool bCompareAllItemAffixes = false;

    /** Saved presentation ceiling; private config is read through documented Blueprint getters. */
    UPROPERTY(Config)
    EMythicNameplatePresentationMode NameplatePresentationMode = EMythicNameplatePresentationMode::Contextual;

    /** Saved overhead/action-rail scale in the inclusive 0.75..1.5 accessibility range. */
    UPROPERTY(Config)
    float NameplateScale = 1.0f;

    /** Saved opt-in for rounded health percentage on an already-entitled Focus/current target. */
    UPROPERTY(Config)
    bool bShowNameplateHealthPercent = false;

    /** Saved opt-in for localized text accompanying visible status badge shapes/icons. */
    UPROPERTY(Config)
    bool bShowNameplateStatusText = false;

    /** Saved opt-in for the stronger content-local nameplate accessibility scrim. */
    UPROPERTY(Config)
    bool bHighContrastNameplates = false;

    /** Saved reduced-motion preference for plate transitions and anchor interpolation. */
    UPROPERTY(Config)
    bool bReducedNameplateMotion = false;

    /** Enable to settle cloth, suppress animated hit text and limit plate movement. Timed holds still show progress. */
    UPROPERTY(Config)
    bool bReducedInterfaceMotion = false;

    /** Suppress bright interface pulses while preserving amounts, symbols and timing. */
    UPROPERTY(Config)
    bool bQuietFlashes = false;

    /** Start a sustained world action with one press and cancel it with another. */
    UPROPERTY(Config)
    bool bOnePressActions = false;

    /** Enable a slowing beat while waiting for rescue. UI volume controls the level. */
    UPROPERTY(Config)
    bool bRescueHeartbeat = true;

    /** Disable to preserve world colour and brightness while downed or dead. The rescue clock stays visible. */
    UPROPERTY(Config)
    bool bFallenColour = true;

    /** Multiplier for spoken lines and sound captions, independent of the menu scale. */
    UPROPERTY(Config)
    float SubtitleScale = 1.f;

    /** Opacity of the extra wash immediately behind a line, from zero to one. */
    UPROPERTY(Config)
    float SubtitleBacking;

    /** Name a speaker only if the conversation supplies a visible name. */
    UPROPERTY(Config)
    bool bSpeakerNames = true;

    /** Include sound cues even when playing without audio. */
    UPROPERTY(Config)
    bool bSoundCaptions = false;

    /** Enable stronger backing for names and interface text in bright light. Off preserves the normal weave. */
    UPROPERTY(Config)
    bool bHighContrastInterface = false;

    /** Index into the focus dyes, starting at zero for the original scarf. A different dye changes selection marks only. */
    UPROPERTY(Config)
    uint8 FocusColour = 0;

    /** Selects the local set of danger, recovery and item colours. Zero uses the authored colours. */
    UPROPERTY(Config)
    uint8 SignalPalette = 0;

    /** Keep the subject in sight during safe interactions. Off keeps the current camera. Reduced motion skips the move. */
    UPROPERTY(Config)
    bool bFrameMenuSubject = true;

    /** Allow the current scene to darken the edges of the local view. Off keeps peripheral detail clear. */
    UPROPERTY(Config)
    bool bCameraVignette = false;

    /** Choose which shoulder the third-person camera looks over. Only affects the local camera. */
    UPROPERTY(Config)
    bool bLeftShoulder = false;

    struct FCameraRange {
        float Min, Max, Default;
        float Clamp(float Value) const { return FMath::IsFinite(Value) ? FMath::Clamp(Value, Min, Max) : Default; }
    };

    static constexpr FCameraRange ShoulderOffsetRange{0.f, 100.f, 55.f};

    /** Shoulder displacement in centimetres. Zero centres the camera, larger values leave aim clear. */
    UPROPERTY(Config)
    float ShoulderOffset = ShoulderOffsetRange.Default;

    static constexpr FCameraRange ThirdPersonDistanceRange{0.65f, 1.6f, 1.f};

    /** Multiplier for the third-person rig length. Larger values bring more surroundings into view. */
    UPROPERTY(Config)
    float ThirdPersonDistance = ThirdPersonDistanceRange.Default;

    static constexpr FCameraRange ThirdPersonFOVRange{60.f, 110.f, 80.f};

    /** Horizontal field of view in degrees for play over the shoulder. */
    UPROPERTY(Config)
    float ThirdPersonFOV = ThirdPersonFOVRange.Default;

    static constexpr FCameraRange FirstPersonFOVRange{70.f, 115.f, 100.f};

    /** Horizontal field of view in degrees when looking through the character's eyes. */
    UPROPERTY(Config)
    float FirstPersonFOV = FirstPersonFOVRange.Default;

    /** Announce the first sighting of each kind with a banner and a page sound. The journal records it either way. */
    UPROPERTY(Config)
    bool bAnnounceSightings = false;

    void ApplyInterfaceSettings();

    static void PushCVar(const TCHAR *Name, int32 Value);
    static void PushCVar(const TCHAR *Name, float Value);
};
