#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "InputCoreTypes.h"
#include "UObject/SoftObjectPtr.h"
#include "MythicControlsSettings.generated.h"

class UInputAction;
class UMythicAbilityCameraDefinition;

UENUM(BlueprintType)
enum class EMythicControl : uint8 {
    MoveForward, MoveBackward, MoveLeft, MoveRight,
    Primary, Secondary, Jump, Dash, Crouch, Interact,
    SkillQ, SkillE, SkillR, SkillT, AbilityLayer,
    Heal, Utility UMETA(Hidden), LockTarget, Ping, Inspect, CameraMode, CharacterMenu, SystemMenu, Whistle,
    Count UMETA(Hidden)
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicControlBinding {
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadOnly) EMythicControl Control = EMythicControl::Primary;
    UPROPERTY(EditAnywhere, BlueprintReadOnly) FText Label;
    UPROPERTY(EditAnywhere, BlueprintReadOnly) FKey Keyboard;
    UPROPERTY(EditAnywhere, BlueprintReadOnly) FKey Gamepad;
    UPROPERTY(EditAnywhere, BlueprintReadOnly) bool bGamepadAbilityLayer = false;
};

/** Defaults are authored once; effective keys and persistence belong to Enhanced Input user profiles. */
UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Mythic Combat Controls"))
class MYTHIC_API UMythicControlsSettings : public UDeveloperSettings {
    GENERATED_BODY()
public:
    UMythicControlsSettings();
    UPROPERTY(Config, EditAnywhere, Category="Controls") TArray<FMythicControlBinding> Bindings;
    UPROPERTY(Config, EditAnywhere, Category="Controls") TSoftObjectPtr<UInputAction> InteractAction;
    /** Width and height in pixels, at least one per axis. A larger prompt leaves room for longer actions but covers more of the scene. */
    UPROPERTY(Config, EditAnywhere, Category="Controls", meta=(ClampMin="1"))
    FVector2D InteractionPromptSize = FVector2D::ZeroVector;
    UPROPERTY(Config, EditAnywhere, Category="Wheels", meta=(ClampMin="0.15",ClampMax="0.6")) float WheelHoldSeconds = 0.30f;
    UPROPERTY(Config, EditAnywhere, Category="Traversal", meta=(ClampMin="40",ClampMax="600")) float DashDistance = 400;
    UPROPERTY(Config, EditAnywhere, Category="Traversal", meta=(ClampMin="0.1",ClampMax="0.6")) float DashDuration = 0.20f;
    UPROPERTY(Config, EditAnywhere, Category="Traversal", meta=(ClampMin="0",ClampMax="100")) float DashStaminaCost = 10;
    UPROPERTY(Config, EditAnywhere, Category="Traversal", meta=(ClampMin="0.2",ClampMax="5")) float DashCooldown = 0.60f;
    /** Maximum number of visible candidates in a single target lock request. */
    UPROPERTY(Config, EditAnywhere, Category="Targeting", meta=(ClampMin="1")) int32 LockCandidatesPerRequest = 0;
    UPROPERTY(Config, EditAnywhere, Category="Targeting") float LockRange = 2000;
    UPROPERTY(Config, EditAnywhere, Category="Targeting") float LockBreakRange = 2400;
    UPROPERTY(Config, EditAnywhere, Category="Targeting") float LockAngleDegrees = 20;
    UPROPERTY(Config, EditAnywhere, Category="Targeting") float LockOcclusionGrace = 0.75f;
    /** Raw viewport pixels around the actual WorldCursor/virtual reticle. Server validates nominations separately. */
    UPROPERTY(Config, EditAnywhere, Category="Targeting", meta=(ClampMin="1", ToolTip="Acquisition radius around the cursor in viewport pixels.")) float LockCursorRadius = 250;
    UPROPERTY(Config, EditAnywhere, Category="Communication") float PingRange = 10000;
    UPROPERTY(Config, EditAnywhere, Category="Communication") float PingLifetime = 8;
    /** Ability camera transition, FOV, and offset data asset preloaded by MythicAssetManager at startup. Leave unset until authored to use default player camera behaviour. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Input|Camera")
    TSoftObjectPtr<UMythicAbilityCameraDefinition> AbilityCameraDefinition;
    /** Camera shake package names sharing a single hit-impact playback slot in AMythicPlayerCameraManager. Add or remove package names to control overlap clamping. */
    UPROPERTY(Config, EditAnywhere, Category="Combat|Camera")
    TArray<FName> ImpactShakePackages;
    /** Global scale multiplier from 0 to 1 applied to authored hit camera shakes before the user preference slider. Raise for stronger impact recoil or set 0 to silence hit shakes. */
    UPROPERTY(Config, EditAnywhere, Category="Combat|Camera", meta=(ClampMin="0.0", ClampMax="1.0"))
    float ImpactShakeScale = 0.5f;
    void GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const;
    const FMythicControlBinding* Find(EMythicControl Control) const;
    // Keep retired enum ordinals and saved mapping names stable, but never register or route them.
    static bool IsAvailable(EMythicControl Control) { return Control < EMythicControl::Count && Control != EMythicControl::Utility; }
    static FName MappingName(EMythicControl Control, bool bGamepad);
};
