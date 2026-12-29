#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "InputCoreTypes.h"
#include "UObject/SoftObjectPtr.h"
#include "MythicControlsSettings.generated.h"

class UInputAction;
class UInputMappingContext;
class UMythicAbilityCameraDefinition;

UENUM(BlueprintType)
enum class EMythicControl : uint8 {
    MoveForward, MoveBackward, MoveLeft, MoveRight,
    Primary, Secondary, Jump, Dash, Crouch, Interact,
    SkillQ, SkillE, SkillR, SkillT, AbilityLayer,
    Heal, Utility UMETA(Hidden), LockTarget, Ping, Inspect, CameraMode, CharacterMenu, SystemMenu, Whistle, ShowHUD, WorldMap, Journal,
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

USTRUCT()
struct FMythicWheelPageKeys {
    GENERATED_BODY()

    /** A button that turns back one page. Match the device of Next. */
    UPROPERTY(EditAnywhere, Category="Wheels") FKey Previous;

    /** A different button on the same device to turn forward one page. */
    UPROPERTY(EditAnywhere, Category="Wheels") FKey Next;
};

USTRUCT()
struct FMythicMovementAxis {
    GENERATED_BODY()

    /** Movement action in the navigation context. Settings follows its controller mapping in the active profile. */
    UPROPERTY(EditAnywhere, Category = "Controls")
    TSoftObjectPtr<UInputAction> Action;

    /** Action shown for positive input on this axis. */
    UPROPERTY(EditAnywhere, Category = "Controls")
    EMythicControl Positive = EMythicControl::Count;

    /** Action shown for negative input on this axis. */
    UPROPERTY(EditAnywhere, Category = "Controls")
    EMythicControl Negative = EMythicControl::Count;
};

/** Defaults are authored once; effective keys and persistence belong to Enhanced Input user profiles. */
UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Mythic Combat Controls"))
class MYTHIC_API UMythicControlsSettings : public UDeveloperSettings {
    GENERATED_BODY()
public:
    UMythicControlsSettings();
    UPROPERTY(Config, EditAnywhere, Category="Controls") TArray<FMythicControlBinding> Bindings;
    UPROPERTY(Config, EditAnywhere, Category="Controls") TSoftObjectPtr<UInputAction> InteractAction;
    UPROPERTY(Config, EditAnywhere, Category="Wheels", meta=(ClampMin="0.15",ClampMax="0.6")) float WheelHoldSeconds = 0.30f;
    /** First free pair on each device wins. Put the most comfortable pair first. Preserve movement, escape and the held key. */
    UPROPERTY(Config, EditAnywhere, Category="Wheels")
    TArray<FMythicWheelPageKeys> WheelPageKeys;
    /** Smallest share of the designed wheel diameter, from 0 to 1. Raise it for larger marks in a small safe area. */
    UPROPERTY(Config, EditAnywhere, Category="Wheels", meta=(ClampMin="0", ClampMax="1"))
    float WheelMinimumScale = .65f;
    /** Radius of the neutral pointer area as a fraction of the wheel radius, from 0 to 1. Higher makes cancelling easier. */
    UPROPERTY(Config, EditAnywhere, Category="Wheels", meta=(ClampMin="0", ClampMax="1"))
    float WheelNeutralRadius = .30f;
    /** Normalised travel after the user's dead zone. X clears, Y selects. Keep 0 <= X < Y <= 1. Raise Y to ignore drift. */
    UPROPERTY(Config, EditAnywhere, Category="Wheels", meta=(ClampMin="0", ClampMax="1"))
    FVector2D WheelStickRange = FVector2D(.22, .30);
    /** Change in filtered travel needed after turning a page, from 0 to 1. Raise to ignore a resting thumb. */
    UPROPERTY(Config, EditAnywhere, Category="Wheels", meta=(ClampMin="0", ClampMax="1"))
    float WheelFreshTravel = .1f;
    /** Degrees past a dividing direction required to change selection. Higher favours steady selection over fast turns. */
    UPROPERTY(Config, EditAnywhere, Category="Wheels", meta=(ClampMin="0", Units="deg"))
    float WheelStickMargin = 5.f;
    /** Strength of the small controller motor at selection, from 0 to 1. Scales with the user's vibration level. */
    UPROPERTY(Config, EditAnywhere, Category="Wheels", meta=(ClampMin="0", ClampMax="1"))
    float WheelPulseStrength = .17f;
    /** Seconds of feedback on a new choice. Zero disables the pulse. Keep it shorter than a movement cue. */
    UPROPERTY(Config, EditAnywhere, Category="Wheels", meta=(ClampMin="0", Units="s"))
    float WheelPulseSeconds = .032f;

    /** Horizontal travel in cm, at least MinimumDashDistance. Longer moves reach farther and cost more sweep work. */
    UPROPERTY(Config, EditAnywhere, Category="Traversal", meta=(Units="cm"))
    float DashDistance = 0;

    /** Shortest useful dash in cm, positive and at most DashDistance. Raising it rejects more obstructed moves before payment. */
    UPROPERTY(Config, EditAnywhere, Category="Traversal", meta=(Units="cm"))
    float MinimumDashDistance = 0;

    /** Seconds of motion, above zero. A longer dash covers the same distance more slowly. */
    UPROPERTY(Config, EditAnywhere, Category="Traversal", meta=(Units="s"))
    float DashDuration = 0;

    /** Stamina per dash before the character's cost reduction. Zero makes it free. Higher prices leave less for attacks. */
    UPROPERTY(Config, EditAnywhere, Category="Traversal", meta=(ClampMin="0"))
    float DashStaminaCost = 0;

    /** Seconds before another dash, before cooldown reduction. Zero allows a new dash as soon as movement ends. */
    UPROPERTY(Config, EditAnywhere, Category="Traversal", meta=(ClampMin="0", Units="s"))
    float DashCooldown = 0;
    /** Maximum number of visible candidates in a single target lock request. */
    UPROPERTY(Config, EditAnywhere, Category="Targeting", meta=(ClampMin="1")) int32 LockCandidatesPerRequest = 0;
    UPROPERTY(Config, EditAnywhere, Category="Targeting") float LockRange = 2000;
    UPROPERTY(Config, EditAnywhere, Category="Targeting") float LockBreakRange = 2400;
    UPROPERTY(Config, EditAnywhere, Category="Targeting") float LockAngleDegrees = 20;
    UPROPERTY(Config, EditAnywhere, Category="Targeting") float LockOcclusionGrace = 0.75f;
    /** Raw viewport pixels around the actual WorldCursor/virtual reticle. Server validates nominations separately. */
    UPROPERTY(Config, EditAnywhere, Category="Targeting", meta=(ClampMin="1", ToolTip="Acquisition radius around the cursor in viewport pixels.")) float LockCursorRadius = 250;
    /** Maximum delivery difference in seconds between press and release, zero to disable. Higher absorbs more jitter. The server still waits for the full hold and checks the action again. */
    UPROPERTY(Config, EditAnywhere, Category="Interaction", meta=(ClampMin="0", Units="s"))
    float HoldDeliveryWindow = .2f;

    /** Signal range in centimetres, 100 to 10000. Raising it lets the player point companions at more distant targets. */
    UPROPERTY(Config, EditAnywhere, Category="Communication", meta=(ClampMin="100", ClampMax="10000", Units="cm"))
    float PingRange = 10000;
    /** Signal lifetime in seconds, 1 to 8. Raising it keeps the mark, direction and receipt visible for longer. */
    UPROPERTY(Config, EditAnywhere, Category="Communication", meta=(ClampMin="1", ClampMax="8", Units="s"))
    float PingLifetime = 8;
    /** Requests per player in a rolling second, at least one. Increase to allow faster changes of orders and more frequent sounds. */
    UPROPERTY(Config, EditAnywhere, Category="Communication", meta=(ClampMin="1"))
    int32 PingRequestsPerSecond = 2;
    /** Seconds between server checks on moving subjects, zero for every frame. Raise to trade accuracy for fewer traces and updates. */
    UPROPERTY(Config, EditAnywhere, Category="Communication", meta=(ClampMin="0", UIMin="0.1", Units="s"))
    float PingFollowSeconds = .5f;

    /** Ability camera transition, FOV, and offset data asset preloaded by MythicAssetManager at startup. Leave unset until authored to use default player camera behaviour. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Input|Camera")
    TSoftObjectPtr<UMythicAbilityCameraDefinition> AbilityCameraDefinition;
    /** Camera shake package names sharing a single hit-impact playback slot in AMythicPlayerCameraManager. Add or remove package names to control overlap clamping. */
    UPROPERTY(Config, EditAnywhere, Category="Combat|Camera")
    TArray<FName> ImpactShakePackages;
    /** Global scale multiplier from 0 to 1 applied to authored hit camera shakes before the user preference slider. Raise for stronger impact recoil or set 0 to silence hit shakes. */
    UPROPERTY(Config, EditAnywhere, Category="Combat|Camera", meta=(ClampMin="0.0", ClampMax="1.0"))
    float ImpactShakeScale = 0.5f;
    /** Enhanced Input context used by the player controller for analog movement. Settings reads it without installing it. */
    UPROPERTY(Config, EditAnywhere, Category = "Controls")
    TSoftObjectPtr<UInputMappingContext> MovementContext;

    /** Which actions the ends of each stick axis represent. Changing the assigned stick updates both direction marks. */
    UPROPERTY(Config, EditAnywhere, Category = "Controls")
    TArray<FMythicMovementAxis> MovementAxes;

    bool CanAssign(EMythicControl Control, bool bGamepad) const;
    FKey GetStickDirection(EMythicControl Control, const FString &ProfileId) const;
    void GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const;
    const FMythicControlBinding* Find(EMythicControl Control) const;
    // Keep retired enum ordinals and saved mapping names stable, but never register or route them.
    static bool UsesModifier(EMythicControl Control) {
        const auto *Binding = GetDefault<UMythicControlsSettings>()->Find(Control);
        return Binding && Binding->bGamepadAbilityLayer;
    }
    static bool IsAvailable(EMythicControl Control) { return Control < EMythicControl::Count && Control != EMythicControl::Utility; }
    static FName MappingName(EMythicControl Control, bool bGamepad);
};
