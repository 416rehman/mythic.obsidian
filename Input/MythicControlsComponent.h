#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "MythicControlsSettings.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "World/Harvesting/MythicHarvestTypes.h"
#include "Itemization/Placeable/MythicPlacementPreview.h"
#include "MythicControlsComponent.generated.h"

class UInputAction;
class UInputMappingContext;
class UEnhancedInputComponent;
class UEnhancedInputLocalPlayerSubsystem;
class UEnhancedInputUserSettings;
class UMythicGameplayWheel;
class UMythicControlsPage;
class UMythicCombatComponent;
class UMythicTraversalComponent;
class UMythicNameplateDirector;
class AMythicPlayerController;
class ACharacter;
class APawn;
struct FInputActionInstance;
struct FMythicNameplateActionRailProjection;

/** The action selected on a real physical press never changes until that press is released. */
struct MYTHIC_API FMythicControlPress {
    EMythicControl Control = EMythicControl::Count;
    double StartedAt = 0;
    bool bWheelOpened = false;

    // When two actions share a key, an assisted secondary tap belongs to the offer present at press time.
    FMythicEntityPresentationInstance Subject;
    FGameplayTag Alternate;
    uint32 Revision = 0;
};

/** Exact local physical owner captured before any wheel-opening callback. */
struct FMythicWheelOpenToken {
    uint64 InputEpoch=0;
    FKey Key;
    double StartedAt=0;
    EMythicControl Control=EMythicControl::Count;
    TWeakObjectPtr<APawn> Pawn;
    FMythicEntityPresentationInstance Subject;
    TOptional<FVector> Point;
};

DECLARE_MULTICAST_DELEGATE(FMythicControlsChanged);
DECLARE_MULTICAST_DELEGATE_TwoParams(FMythicGiveInProgress, float, float);
DECLARE_MULTICAST_DELEGATE_OneParam(FMythicCameraAdjustmentChanged,bool);
DECLARE_MULTICAST_DELEGATE_FourParams(
    FMythicInteractionHoldProgress, const FMythicEntityPresentationInstance &, FGameplayTag, float, float);

/** Local input ownership resolved from Enhanced Input's persisted effective key profile. No gameplay RPCs here. */
UCLASS(ClassGroup=(Input), meta=(BlueprintSpawnableComponent))
class MYTHIC_API UMythicControlsComponent : public UActorComponent {
    GENERATED_BODY()
public:
    UMythicControlsComponent();
    void InitializeLocalInput();
    bool HandleKey(FKey Key, EInputEvent Event);
    /** Forget only a cancelled press when CommonUI receives its physical release. */
    bool ReleaseCancelledKey(FKey Key) { return SuppressedKeys.Remove(Key) != 0; }
    void AdvanceInput(float DeltaSeconds);
    void CancelHeldInput();
    bool IsGameplayWheelOpen() const;
    bool IsWheelOpenCurrent(const FMythicWheelOpenToken& Token) const;
    bool IsCameraAdjustmentOpen() const { return bCameraAdjustment; }
    UFUNCTION(BlueprintPure, Category = "Controls")
    FName GetLastPrimaryInputRoute() const { return LastPrimaryInputRoute; }
    static bool ShouldRoutePrimaryToHarvest(bool bCombatTarget, bool bRecentCombat, bool bExactResource, bool bFocusedResource);
    bool BeginPlacement(UMythicInventoryComponent& From, int32 Slot);
    FKey GetEffectiveKey(EMythicControl Control, bool bGamepad) const;
    FText DescribeKey(FKey Key) const;
    FText GetBindingLabel(EMythicControl Control, bool bGamepad) const;
    const UInputAction* GetInputAction(EMythicControl Control) const;
    FGameplayTag GetAbilityInputTag(EMythicControl Control) const;
    /** Empty on success. Swap names the other action only when both replacement keys are legal. */
    FText ReviewBinding(EMythicControl Control, bool bGamepad, FKey Key, EMythicControl &Swap) const;
    bool RemapControl(EMythicControl Control, bool bGamepad, FKey Key, FText& OutError);
    bool SwapControls(EMythicControl First, EMythicControl Second, bool bGamepad, FText& OutError);
    void ResetMappings();
    void OpenControlsPage();
    void BeginCameraAdjustment();
    void EndCameraAdjustment();
    void CloseWheel(bool bCommit);
    bool CanUseRoadAction(EMythicControl Control) const;
    void UseRoadAction(EMythicControl Control);
    /** Only the synchronous overlay-close flush may preserve a pending physical traversal press. */
    bool IsClosingForTraversalInput() const { return bTraversalCloseHandoff; }
    bool KeepsKeyOnWheel(FKey Key) const;
    bool IsControlKey(FKey Key, EMythicControl Control) const;
    FVector GetMovementIntent() const;
    FMythicControlsChanged OnControlsChanged;
    FMythicGiveInProgress OnGiveInProgress;
    FMythicCameraAdjustmentChanged OnCameraAdjustmentChanged;
    FMythicInteractionHoldProgress OnInteractionHoldProgress;
    bool SplitsInteraction(const FMythicNameplateActionRailProjection &Rail) const;
    bool IsContinuingAction(FGameplayTag Action) const { return AssistedStart.IsSet() && Action.IsValid() && Action == HoldInteractionAction; }
    bool IsContinuingGiveIn() const { return AssistedStart.IsSet() && FallDeadline > 0.; }
    bool InterruptInteraction(const FMythicEntityPresentationInstance &Subject, FGameplayTag Action, uint32 Revision);
    static bool IsSkill(EMythicControl Control);
    static bool IsMovement(EMythicControl Control);
    static bool IsWheel(EMythicControl Control);
    static EMythicControl ResolvePress(const TArray<FMythicControlBinding>& Bindings, FKey Key);

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicControlsInteractionTestAccess;
    friend struct FMythicControlsJumpHandoffTestAccess;
    friend struct FMythicControlsProfileStartupTestAccess;
    friend struct FMythicControlsWheelMappingTestAccess;
#endif
    bool CloseOverlayForTraversal(FKey Key);
    FMythicPlacementPreview Placement;
    AMythicPlayerController* Player() const;
    UMythicCombatComponent* AbilitySystem() const;
    void DispatchPress(EMythicControl Control);
    void DispatchPrimaryAttack(UMythicCombatComponent &ASC);
    bool BeginWeaponInput(bool bSecondary, FGuid Tool = {});
    void RepeatWeaponInput(AMythicPlayerController &PC);
    void DispatchRelease(EMythicControl Control, bool bCanceled);
    void AdvanceHoldActions();
    void StartWheel(FKey OpenerKey);
    void BindInteractionInput();
    void BeginInteraction(const FInputActionInstance &Instance);
    void SetHoldTiming(const FInputActionInstance &Instance, float FirstFrameHoldSeconds);
    class UMythicLifeComponent *DownedOwner() const;
    void FinishGivingIn(bool bCompleted);
    void UpdateInteraction(const FInputActionInstance &Instance);
    void TriggerInteraction(const FInputActionInstance &Instance);
    void ReleaseInteraction();
    void CancelInteraction();
    void ReportInteraction(float HeldSeconds);
    void FinishAction(bool bHeld);
    void CaptureAlternate(FMythicControlPress &Press) const;
    void StartAlternate(const FMythicControlPress &Press);
    void AdvanceAssistance();
    void AskToGiveIn(UMythicLifeComponent &Life);
    void BeginGivingIn(UMythicLifeComponent *Life);
    UMythicNameplateDirector *GetNameplateDirector() const;
    bool IsCapturedContextActionCurrent(const FMythicNameplateActionRailProjection &Rail) const;
    void RefreshMappings();
    UFUNCTION() void HandleMappingsRebuilt();
    UFUNCTION() void HandlePawnChanged(APawn* OldPawn, APawn* NewPawn);
    UPROPERTY(Transient) TObjectPtr<UInputMappingContext> MappingContext;
    UPROPERTY(Transient) TMap<EMythicControl,TObjectPtr<UInputAction>> Actions;
    UPROPERTY(Transient) TObjectPtr<UMythicGameplayWheel> Wheel;
    UPROPERTY(Transient) TObjectPtr<UMythicControlsPage> ControlsPage;
    TWeakObjectPtr<UEnhancedInputLocalPlayerSubsystem> InputSubsystem;
    TWeakObjectPtr<UEnhancedInputComponent> InteractionInputComponent;
    TWeakObjectPtr<UEnhancedInputUserSettings> UserSettings;
    TArray<FMythicControlBinding> EffectiveBindings;
    TMap<FKey,FMythicControlPress> Presses;
    TMap<EMythicControl,int32> HeldActions;
    TWeakObjectPtr<class UMythicSkillComponent> HeldSkills;
    FGuid HeldPrimary;
    FGuid HeldHeavy;
    TWeakObjectPtr<class AMythicCharacter_Player> HeldDefense;
    FMythicHarvestNodeId PrimaryHarvestNode;
    FName LastPrimaryInputRoute;
    bool bExplicitPrimaryHarvestAim = false;
    TWeakObjectPtr<ACharacter> HeldCrouchCharacter;
    TWeakObjectPtr<ACharacter> HeldJumpCharacter;
    TWeakObjectPtr<UMythicTraversalComponent> HeldDash;
    TSet<FKey> SuppressedKeys;
    FTimerHandle HoldTimer;
    TOptional<double> AssistedStart;
    TWeakObjectPtr<class UMythicConfirmPromptWidget> GiveInQuestion;
    TWeakObjectPtr<UMythicLifeComponent> AskedLife;
    double AskedDeadline = 0.;
    FMythicEntityPresentationInstance InteractionSubject;
    FGameplayTag TapInteractionAction;
    FGameplayTag HoldInteractionAction;
    uint32 TapInteractionRevision = 0;
    uint32 HoldInteractionRevision = 0;
    bool bInteractionHoldStarted = false;
    TOptional<float> InteractionTapReleaseElapsedTime;
    float InteractionElapsedAtStart = 0.0f;
    float InteractionHoldSeconds = 0;
    TWeakObjectPtr<UMythicLifeComponent> GivingIn;
    double FallDeadline = 0.;
    bool bInitialized = false;
    bool bCameraAdjustment = false;
    bool bOpeningWheel = false;
    uint64 InputEpoch=1;
    bool bClosingWheel = false;
    bool bCancelingInput = false;
    bool bTraversalCloseHandoff = false;
    bool bTraversalCloseReleased = false;
    FKey TraversalCloseKey;
    bool bEditingMappings = false;
};
