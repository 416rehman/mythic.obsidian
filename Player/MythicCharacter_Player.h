// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MythicCharacter.h"
#include "GAS/Combat/MythicWeaponSwing.h"
#include "Interaction/IMythicInteractable.h"
#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "World/Entity/IMythicPresentableEntity.h"
#include "MythicCharacter_Player.generated.h"

class UGameplayCameraComponent;
class UMythicContextActionDefinition;
class UMythicEntityPresentationComponent;

UCLASS(Blueprintable)
class AMythicCharacter_Player : public AMythicCharacter,
                                public IMythicInteractable,
                                public IMythicPresentableEntity,
                                public IMythicContextActionProvider {
    GENERATED_BODY()

    TWeakObjectPtr<UGameplayCameraComponent> PlayerCamera;
    TWeakObjectPtr<UInputComponent> CameraInput;
    TWeakObjectPtr<APlayerController> CameraViewer;
    TOptional<FRotator> RigRotation;

    UPROPERTY(Replicated)
    class UAbilitySystemComponent *ASC_Ref;

    friend struct FMythicWeaponSwing;
    friend class FMythicSkillActions;
    FMythicWeaponSwing Swing;
    FMythicWeaponDefense Defense;

    UPROPERTY(ReplicatedUsing=OnRep_SwingPlayback)
    FMythicSwingPlayback SwingPlayback;

    UFUNCTION()
    void OnRep_SwingPlayback();
    UFUNCTION(Server, Reliable)
    void ServerStartSwing(uint32 Press, FGuid Item, bool bHeavy, FGuid Node);
    UFUNCTION(Client, Reliable)
    void ClientRejectSwing(uint32 Press, uint32 LastPress, double ReadyAt);
    void OnSwingEquipmentChanged();
    void OnDefenseEquipmentChanged();
    UMythicAbilitySystemComponent *WeaponInputSystem() const;

    // Consumes death/health events, runs regen, and drives respawn for this pawn (owns no attributes; the
    // player's ASC + attribute sets live on the PlayerState).
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Mythic", meta = (AllowPrivateAccess = true))
    class UMythicLifeComponent *LifeComponent;

    /** Shared replicated public-presentation adapter; it owns no widgets and never replicates the canonical player ID. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "World Presentation",
              meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UMythicEntityPresentationComponent> EntityPresentationComponent;

public:
    AMythicCharacter_Player();
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Appearance")
    TObjectPtr<class UMythicAppearanceRenderer> AppearanceRenderer;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Traversal")
    TObjectPtr<class UMythicTraversalComponent> TraversalComponent;

    virtual UAbilitySystemComponent *GetAbilitySystemComponent() const override;
    virtual void InitializeASC() override;
    void NotifyAbilitySystemActorInfo(UAbilitySystemComponent *InASC);
    virtual void PreInitializeComponents() override;
    bool IsSwinging() const { return Swing.IsActive(); }
    bool CanStartSwing() const;
    bool TryWeaponSwing(FGuid Item, bool bHeavy, FGuid Node);
    void InterruptSwing() { Swing.Finish(*this, true); }
    void InterruptWeapon() { InterruptSwing(); StopDefense(true); }
    void StopDefense(bool bInterrupted);
    UFUNCTION(Server, Reliable)
    void ServerSetWeaponDefense(FGuid Item);
    void ActivatePlayerCamera(APlayerController* PC, UInputComponent* Input);
    virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;
    virtual void PawnClientRestart() override;
    virtual void NotifyControllerChanged() override;
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void PossessedBy(AController *NewController) override;
    virtual void UnPossessed() override;
    virtual void OnRep_PlayerState() override;

    virtual void GetLifetimeReplicatedProps(TArray<class FLifetimeProperty> &OutLifetimeProps) const override;

    virtual void OnPrimaryInteract_Implementation(AActor *Interactor) override;
    virtual void OnSecondaryInteract_Implementation(AActor *Interactor) override;
    virtual USceneComponent *GetWidgetAttachmentComponent_Implementation() const override;
    virtual bool GetInteractionData_Implementation(AActor *Interactor, FMythicInteractionData &OutInteractionData) const override;
    virtual void OnFocused_Implementation(AActor *Interactor) override;
    virtual void OnUnfocused_Implementation(AActor *Interactor) override;

    /** Returns this player's one shared presentation adapter for attention, targeting, actions, and nameplates. */
    virtual UMythicEntityPresentationComponent *
        GetEntityPresentationComponent_Implementation() const override;

    virtual void GatherContextActions_Implementation(
        AController *RequestingController, FMythicEntityPresentationInstance Subject,
        TArray<FMythicContextActionOffer> &OutOffers) const override;
    virtual bool CanExecuteContextAction_Implementation(
        AController *RequestingController, FMythicEntityPresentationInstance Subject,
        FGameplayTag ActionTag, int64 ObservedOfferRevision,
        FGameplayTag &OutFailureReason) const override;
    virtual bool ExecuteContextAction_Implementation(
        AController *RequestingController, FMythicEntityPresentationInstance Subject,
        FGameplayTag ActionTag, int64 ObservedOfferRevision,
        FGameplayTag &OutFailureReason) override;

protected:
    /** Prompt for player actors without a published contextual revive action. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Interaction")
    FMythicInteractionAction ReviveAction{NSLOCTEXT("MythicInteraction", "Revive", "Revive")};

    /** Canonical authored Revive action projected only while this player is downed and another valid player can help. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly,
              Category = "World Presentation|Context Actions")
    TObjectPtr<UMythicContextActionDefinition> ReviveContextActionDefinition;

private:
    void BindPersistentEntityIdentity();
    void UnbindPersistentEntityIdentity();
    void TryActivateEntityPresentation();
    void AdvanceContextActionRevision();
    bool ValidateReviveContextAction(
        AController *RequestingController, FMythicEntityPresentationInstance Subject,
        FGameplayTag ActionTag, int64 ObservedOfferRevision,
        FGameplayTag &OutFailureReason) const;

    UFUNCTION()
    void HandlePlayerDowned(AActor *DownedActor);

    UFUNCTION()
    void HandlePlayerRevived(AActor *RevivedActor);

    UFUNCTION()
    void HandlePlayerDeath(AActor *DeadActor);

    void HandlePersistentEntityIdentityReady(
        const struct FMythicEntityId &EntityId);

    TWeakObjectPtr<class AMythicPlayerState> BoundIdentityPlayerState;
    FDelegateHandle PersistentEntityIdentityReadyHandle;
    uint32 ContextActionRevision = 1;
    bool bBoundLifePresentation = false;
    bool bInitializingASC = false;
};
