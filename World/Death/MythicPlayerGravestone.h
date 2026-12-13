#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Interaction/IMythicInteractable.h"
#include "Subsystem/SaveSystem/World/MythicSaveableActor.h"
#include "MythicPlayerGravestone.generated.h"

class USceneComponent;
class USphereComponent;
class UStaticMeshComponent;
class UMythicHarvestRewardEscrowComponent;
class AMythicPlayerController;

UCLASS(Transient)
class MYTHIC_API AMythicPlayerGravestone : public AActor, public IMythicInteractable, public IMythicSaveableActor {
    GENERATED_BODY()

public:
    AMythicPlayerGravestone();

    // World replacement retires the marker through Persistence. Only the character escrow saves the claim.
    virtual bool ShouldCaptureWorldActor() const override { return false; }

    void ShowStake(UMythicHarvestRewardEscrowComponent &Escrow, const FText &DisplayName);
    void FinishRecovery(AMythicPlayerController &Opener);

    UFUNCTION(BlueprintPure, Category = "Gravestone")
    FText GetOwnerDisplayName() const { return OwnerDisplayName; }

    virtual void OnPrimaryInteract_Implementation(AActor *Interactor) override;
    virtual void OnSecondaryInteract_Implementation(AActor *Interactor) override;
    virtual USceneComponent *GetWidgetAttachmentComponent_Implementation() const override;
    virtual bool GetInteractionData_Implementation(AActor *Interactor, FMythicInteractionData &OutInteractionData) const override;
    virtual void OnFocused_Implementation(AActor *Interactor) override;
    virtual void OnUnfocused_Implementation(AActor *Interactor) override;

    bool IsActorInRange(const AActor *Actor) const;

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

protected:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Gravestone")
    USceneComponent *SceneRoot;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Gravestone")
    USphereComponent *InteractionBounds;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Gravestone")
    UStaticMeshComponent *GravestoneMesh;

    /** Prompt shown when a player focuses a stake. Use a short phrase that explains recovery. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Interaction")
    FMythicInteractionAction InteractionAction{NSLOCTEXT("MythicInteraction", "Recover", "Recover")};

    UFUNCTION(BlueprintImplementableEvent, Category = "Gravestone")
    void OnStakeRecovered(APlayerController *Recoverer);

    UFUNCTION(BlueprintImplementableEvent, Category = "Gravestone")
    void OnGravestoneInitialized();

private:
    UPROPERTY(ReplicatedUsing = OnRep_Init)
    FText OwnerDisplayName;

    TWeakObjectPtr<UMythicHarvestRewardEscrowComponent> ReservationOwner;

    UFUNCTION()
    void OnRep_Init();

    UFUNCTION(NetMulticast, Unreliable)
    void Multicast_OnRecovered(APlayerController *Recoverer);

    static AController *ResolveController(AActor *Interactor);
};
