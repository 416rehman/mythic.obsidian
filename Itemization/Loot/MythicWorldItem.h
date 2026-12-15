

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Interaction/IMythicInteractable.h"
#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "Mythic/Subsystem/SaveSystem/World/MythicSaveableActor.h"
#include "Net/UnrealNetwork.h"
#include "World/Entity/MythicEntityId.h"
#include "UObject/StrongObjectPtr.h"
#include "MythicWorldItem.generated.h"

class UMythicItemInstance;
class UMythicEntityPresentationComponent;
class UMaterialInterface;
class USoundBase;

UCLASS(Blueprintable, BlueprintType)
class MYTHIC_API AMythicWorldItem : public AActor, public IMythicSaveableActor,
                                   public IMythicContextActionProvider, public IMythicInteractable {
    GENERATED_BODY()

protected:
    virtual void BeginPlay() override;

    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    /** Optional controller that exclusively sees and may collect this private drop. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Item", ReplicatedUsing=OnRep_TargetRecipient)
    AController *TargetRecipient;

    /** Enables walk-over pickup for stackable loot; disable for deliberate interactions such as quest hand-ins. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Item")
    bool bAutoPickup = true;

public:
    AMythicWorldItem();

    bool IsPossessionProjection() const { return PossessionVictim.IsValid(); }

    /** Authoritative item instance represented by this replicated world drop. */
    UPROPERTY(ReplicatedUsing = OnRep_ItemInstance, VisibleAnywhere, BlueprintReadOnly, Category = "Item")
    UMythicItemInstance *ItemInstance;

    /** Root mesh used for world presentation, collision, and drop physics. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Item")
    UStaticMeshComponent *StaticMesh;

    void GatherContextActions_Implementation(
        AController *RequestingController, FMythicEntityPresentationInstance Subject,
        TArray<FMythicContextActionOffer> &OutOffers) const override;
    bool CanExecuteContextAction_Implementation(
        AController *RequestingController, FMythicEntityPresentationInstance Subject, FGameplayTag ActionTag,
        int64 ObservedOfferRevision, FGameplayTag &OutFailureReason) const override;
    bool ExecuteContextAction_Implementation(
        AController *RequestingController, FMythicEntityPresentationInstance Subject, FGameplayTag ActionTag,
        int64 ObservedOfferRevision, FGameplayTag &OutFailureReason) override;
    void OnFocused_Implementation(AActor *Interactor) override;
    void OnUnfocused_Implementation(AActor *Interactor) override;

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override {
        Super::GetLifetimeReplicatedProps(OutLifetimeProps);
        DOREPLIFETIME(AMythicWorldItem, ItemInstance);
        DOREPLIFETIME(AMythicWorldItem, TargetRecipient);
    }

    /** Assigns or clears the controller that exclusively sees and may collect this drop. */
    UFUNCTION(BlueprintCallable, Category = "Item")
    void SetTargetRecipient(AController *NewTargetRecipient);

    /** Applies client visibility after the replicated private-recipient changes. */
    UFUNCTION()
    void OnRep_TargetRecipient();

    /** Publishes an authoritative item instance into this world drop. */
    UFUNCTION(BlueprintCallable, Category = "Item")
    void SetItemInstance(UMythicItemInstance *ItemInst);

    /** Refreshes world-item presentation after the represented item instance changes. */
    UFUNCTION()
    void OnRep_ItemInstance();

    AController *GetTargetRecipient() const { return TargetRecipient; }
    bool AllowsRecipient(const AController *Controller) const;
    USoundBase *GetPickupSound() const { return PickupSound; }
    bool IsPickupBlockedByCapacity(const AController *Controller, FGameplayTag Action) const;

    virtual bool ShouldCaptureWorldActor() const override { return !IsPossessionProjection(); }

    /**
     * Transactional structural restore seam. The existing item remains published if the frame, nested current item
     * payload, loaded-class dependency, or stable identity fails. Affix semantics close asynchronously afterward and
     * remain quarantined from stat application until their live definitions validate.
     */
    bool TryDeserializeCustomData(const TArray<uint8> &InCustomData);


    /** Blueprint presentation hook invoked whenever the represented item instance changes. */
    UFUNCTION(BlueprintImplementableEvent, Category = "Item")
    void OnItemInstanceUpdated();

    /** Stops drop physics after the item lands on an upward-facing surface. */
    UFUNCTION()
    void OnHit(UPrimitiveComponent *HitComponent, AActor *OtherActor, UPrimitiveComponent *OtherComp, FVector NormalImpulse, const FHitResult &Hit);

    /** Launches this drop toward a nearby navigable point using physics. */
    UFUNCTION()
    void EmulateDropPhysics(const FVector &location, float radius);

    static bool ShouldAutoPickup(int32 StackSizeMax) { return StackSizeMax > 1; }

    void DisableAutomaticPickup() { bAutoPickup = false; }

    /** Attempts authority-only walk-over pickup for an eligible stackable item. */
    UFUNCTION()
    void OnPickupOverlap(UPrimitiveComponent *OverlappedComponent, AActor *OtherActor, UPrimitiveComponent *OtherComp, int32 OtherBodyIndex,
                         bool bFromSweep, const FHitResult &SweepResult);

    virtual void SerializeCustomData(TArray<uint8> &OutCustomData) override;
    virtual void DeserializeCustomData(const TArray<uint8> &InCustomData) override;

private:
    friend class UMythicLootManagerSubsystem;
    friend class UMythicLivingWorldSubsystem;
    FMythicEntityId PossessionVictim;

    UPROPERTY(VisibleAnywhere, Category = "Interaction")
    TObjectPtr<UMythicEntityPresentationComponent> EntityPresentation;

    /** Optional per-actor context action override offered for picking up this world drop; leave empty to use the startup-preloaded Mythic Items default for drop interaction offers. */
    UPROPERTY(EditDefaultsOnly, Category = "Interaction")
    TSoftObjectPtr<UMythicContextActionDefinition> PickupAction;

    /** Optional per-actor context action override offered for dismantling this world drop; leave empty to use the startup-preloaded Mythic Items default for drop dismantle offers. */
    UPROPERTY(EditDefaultsOnly, Category = "Interaction")
    TSoftObjectPtr<UMythicContextActionDefinition> DismantleAction;

    /** Sound played for the player after a successful pickup. */
    UPROPERTY(EditDefaultsOnly, Category = "Interaction")
    TObjectPtr<USoundBase> PickupSound;

    /** A random variant plays for the player after a successful dismantle. */
    UPROPERTY(EditDefaultsOnly, Category = "Interaction")
    TArray<TObjectPtr<USoundBase>> DismantleSounds;

    /** Optional per-actor overlay material applied when focused; leave empty to use the startup-preloaded Mythic Items default overlay on the drop static mesh. */
    UPROPERTY(EditDefaultsOnly, Category = "Interaction")
    TSoftObjectPtr<UMaterialInterface> FocusOverlayMaterial;

    UMythicContextActionDefinition *ResolvePickupAction() const;
    UMythicContextActionDefinition *ResolveDismantleAction() const;
    UMaterialInterface *ResolveFocusOverlayMaterial() const;

    void PublishInteractionTarget();
    bool CanInteractWithItem(const AController *Controller) const;

    uint32 InteractionRevision = 0;

    friend struct FSerializedWorldActorHelper;
    static bool StageSavedItem(UObject &Outer, const FMythicEntityId &Id, const TArray<uint8> &Frame,
                               TStrongObjectPtr<UMythicItemInstance> &Item, FMythicEntityId &Recipient,
                               double &PublicAt, bool &bSavedAutoPickup, FName &Diagnostic);
    bool CommitStagedRestore(UMythicItemInstance *StagedItem, const FMythicEntityId &Recipient,
                             double PublicAt, bool bSavedAutoPickup);

    // The entitlement survives loss of the connection. Only the controller reference is replicated.
    FMythicEntityId RecipientId;
    double PublicDeadline = 0;
    void BindRecipient(AController *Controller);
};
