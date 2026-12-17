
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "Character/Appearance/MythicAppearanceTypes.h"
#include "Interaction/IMythicInteractable.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Subsystem/SaveSystem/World/MythicSaveableActor.h"
#include "MythicCorpseTypes.h"
#include "World/Hunting/MythicSkinningRules.h"
#include "MythicCorpse.generated.h"

class UMythicInventoryComponent;
class UStaticMeshComponent;
class USceneComponent;
class USphereComponent;
class UInventoryProfile;
class UMythicCorpseConfig;
class AMythicPlayerController;
class AMythicNPCCharacter;
class USkeletalMesh;
class USkeletalMeshComponent;
class UMaterialInterface;
class UAnimSequenceBase;
class UPoseableMeshComponent;
class USkinnedMeshComponent;
class UMythicAppearanceCatalog;

USTRUCT()
struct FMythicCorpseBodyPart {
    GENERATED_BODY()

    UPROPERTY(SaveGame)
    TObjectPtr<USkeletalMesh> Mesh;

    UPROPERTY(SaveGame)
    FTransform RelativeTransform;

    UPROPERTY(SaveGame)
    FName AppearancePart;

    UPROPERTY(SaveGame)
    TArray<FMythicAppearanceColor> Colors;

    UPROPERTY(SaveGame)
    TObjectPtr<UAnimSequenceBase> DeathAnimation;

    UPROPERTY(SaveGame)
    FGameplayTag KindTag;

    UPROPERTY(SaveGame)
    uint8 CoatIndex = 0;

    UPROPERTY(SaveGame)
    FName RagdollFrame;

    UPROPERTY()
    TWeakObjectPtr<AMythicNPCCharacter> PoseSource;

    UPROPERTY(Transient)
    FMythicEntityPresentationInstance Replaces;

    UPROPERTY(SaveGame)
    FMythicCorpseMotion DeathMotion;

    /** Undoes the floor snap for a lying body, so a body that starts standing begins at the dying pawn's height. */
    UPROPERTY()
    float UprightHeightOffset = 0.f;
};

USTRUCT(BlueprintType)
struct FMythicCorpseIdentity {
    GENERATED_BODY()

    uint32 SourceNameHash = 0;
    FGuid DeathIncidentId;
    FMythicEntityId SourceEntityId;

    // Allegiance at death, even if the faction loses the territory later.
    UPROPERTY(BlueprintReadWrite, Category = "Corpse")
    FGameplayTag Faction;

    // Living-world role of the deceased (from the cognitive brain), for role-specific raise results / flavour.
    UPROPERTY(BlueprintReadWrite, Category = "Corpse")
    FGameplayTag RoleTag;

    // The exact kind survives death and supplies grave essence.
    UPROPERTY(BlueprintReadWrite, Category = "Corpse")
    FGameplayTag SourceKind;

    // Combat tier of the source enemy (GetAITierInt: Normal=1..Boss=5; 0 = unknown/Normal). Scales decay lifetime.
    UPROPERTY(BlueprintReadWrite, Category = "Corpse")
    int32 SourceTier = 0;

    // Quality depends on the lethal hit and the condition of the body when it is skinned.
    UPROPERTY(BlueprintReadWrite, Category = "Corpse")
    FMythicKillContext KillContext;
};

UCLASS()
class MYTHIC_API AMythicCorpse : public AActor, public IMythicInteractable, public IInventoryProviderInterface, public IMythicSaveableActor {
    GENERATED_BODY()

public:
    AMythicCorpse();

    void ServerInitializeFromDeath(const FMythicCorpseIdentity &Identity, int32 Tier, const FTransform &DeathTransform,
                                   UMythicInventoryComponent *ContentsToAbsorb = nullptr);
    bool ServerCaptureBody(const AActor &Source, const FVector &DeathVelocity = FVector::ZeroVector,
        const FMythicLethalBodyImpact &Impact = {});
    const FMythicCorpseMotion* GetDeathMotion() const { return BodyParts.IsEmpty() ? nullptr : &BodyParts[0].DeathMotion; }
    void ServerInitializeHarvest(TConstArrayView<FMythicNpcHarvestYield> Yields);
    void ServerPublishLoot(bool bAdmitPossessions = true);
    void ServerSendLoot(AMythicPlayerController &Player, bool bOpen, const FText &Status = FText::GetEmpty()) const;
    void ServerRefreshLoot();
    FMythicEntityPresentationInstance GetSourceInstance() const {
        return BodyParts.IsEmpty() ? FMythicEntityPresentationInstance{} : BodyParts[0].Replaces;
    }
    const FMythicEntityId &GetSourceEntityId() const { return SourceEntityId; }
    const FGuid &GetDeathIncidentId() const { return DeathIncidentId; }
    bool CanReceivePossessions() const;
    bool HasSearchableLoot() const { return bHasSearchableLoot; }
    static void PreloadLocalRagdollRigs();

    UFUNCTION(BlueprintPure, Category = "Corpse|Presentation")
    FName GetLocalMotionState() const { return LocalMotionState; }

    UFUNCTION(BlueprintPure, Category = "Corpse|Presentation")
    FName GetLocalMotionReason() const { return LocalMotionReason; }

    virtual void Tick(float DeltaSeconds) override;

    UFUNCTION(BlueprintCallable, Category = "Corpse")
    UMythicInventoryComponent *GetContainerInventory() const { return ContainerInventory; }

    UFUNCTION(BlueprintPure, Category = "Corpse")
    EMythicDecompStage GetDecompStage() const { return DecompStage; }

    // Combat tier of the source enemy (GetAITierInt: Normal=1..Boss=5; 0 = unknown/Normal). Necromancy scales the
    // raised minion's power off this — a public C++ getter for the otherwise-protected raise-substrate field.
    UFUNCTION(BlueprintPure, Category = "Corpse")
    int32 GetSourceTier() const { return SourceTier; }

    UFUNCTION(BlueprintPure, Category = "Corpse")
    FGameplayTag GetCorpseFaction() const { return Faction; }

    // True if the corpse can currently be raised by necromancy: config allows it, the stage is within
    // MaxRaisableStage, and it has not already been raised. The unit-tested substrate for the necromancy pillar.
    UFUNCTION(BlueprintPure, Category = "Corpse")
    bool CanBeRaised() const;

    // SERVER: consume the raise substrate (necromancy) — latches bAlreadyRaised so the body can't be raised twice.
    // Also clears the corpse's decomposition-hazard signal (a raised body no longer rots in place).
    UFUNCTION(BlueprintCallable, Category = "Corpse")
    void ServerMarkRaised();

    // SERVER: burn the corpse — clears its decomposition-hazard signal and destroys the body (fire cleanses the rot).
    // A concrete entry point for the "burn" arm of the emergent triangle; a BP pyre/torch ability calls this.
    UFUNCTION(BlueprintCallable, Category = "Corpse")
    void ServerBurnCorpse();

    // SERVER: mark the corpse looted — clears its decomposition-hazard signal (a picked-over body stops drawing the
    // sim's attention) while leaving the emptied husk in the world. The loot-completion flow calls this.
    UFUNCTION(BlueprintCallable, Category = "Corpse")
    void ServerNotifyLooted();

    // True once this corpse's raise substrate has been consumed (raised or consumed-for-heal). Lets necromancy skip a
    // spent body — a public C++ getter for the otherwise-protected latch.
    UFUNCTION(BlueprintPure, Category = "Corpse")
    bool IsAlreadyRaised() const { return bAlreadyRaised; }

    UFUNCTION(BlueprintPure, Category = "Corpse")
    FGameplayTag GetSourceKind() const { return SourceKind; }

    /** The kind can supply materials even if this particular body has already been skinned. */
    UFUNCTION(BlueprintPure, Category = "Corpse")
    bool IsSkinnable() const { return bSkinnable; }

    /** The first successful batch fixes the hunter's skill and grade for all later batches. */
    UFUNCTION(BlueprintPure, Category = "Corpse")
    bool IsSkinned() const { return bSkinned; }

    UFUNCTION(BlueprintPure, Category = "Corpse")
    const FMythicKillContext &GetKillContext() const { return KillContext; }

    virtual TConstArrayView<UMythicInventoryComponent *> GetInventoryView() const override;
    virtual UAbilitySystemComponent *GetSchematicsASC() const override;

    virtual void OnPrimaryInteract_Implementation(AActor *Interactor) override;
    virtual void OnSecondaryInteract_Implementation(AActor *Interactor) override;
    virtual USceneComponent *GetWidgetAttachmentComponent_Implementation() const override;
    virtual bool GetInteractionData_Implementation(AActor *Interactor, FMythicInteractionData &OutInteractionData) const override;
    virtual void OnFocused_Implementation(AActor *Interactor) override;
    virtual void OnUnfocused_Implementation(AActor *Interactor) override;

    virtual void SerializeCustomData(TArray<uint8> &OutCustomData) override;
    virtual void DeserializeCustomData(const TArray<uint8> &InCustomData) override;

    bool IsActorInRange(const APawn *Pawn) const;
    bool CanReachLoot(const AController &Controller) const;

    void Server_AddOpener(AMythicPlayerController *PC);
    bool Server_IsOpener(const AMythicPlayerController *PC) const;
    void Server_RemoveOpener(AMythicPlayerController *PC);

    bool Server_HasOpeners() const { return Openers.Num() > 0; }

    void Server_BeginChannelLock();
    void Server_EndChannelLock();
    bool Server_IsChannelLocked() const { return ActiveChannelRefs > 0; }

    bool AreHazardSignalsMuted() const { return bHazardSignalsMuted; }

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Corpse")
    USceneComponent *SceneRoot;

    // Query-only collision proxy so the corpse is detected by the interaction sweep (ECC_Visibility) even before a
    // BP assigns a visual mesh — keeps the raw C++ corpse interactable/lootable unauthored.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Corpse")
    USphereComponent *InteractionBounds;

    // Placeholder visual. A BP corpse swaps this (or a skeletal mesh) per DecompStage in OnRep_DecompStage.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Corpse")
    UStaticMeshComponent *CorpseMesh;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Inventory")
    UMythicInventoryComponent *ContainerInventory;

    // Optional data-driven tuning; a null config uses the inline defaults below (runs unauthored).
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Corpse")
    TObjectPtr<UMythicCorpseConfig> Config;

    // Interaction prompt data (same shape as the storage container).
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Interaction")
    FMythicInteractionAction InteractionAction{NSLOCTEXT("MythicInteraction", "Search", "Search")};

    /** Available once all of this body’s materials can be granted. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Interaction")
    FMythicInteractionAction SkinAction{NSLOCTEXT("MythicInteraction", "Skin", "Skin")};

    // Fired on the local interacting client so the BP can push the loot/container WBP (bind the player inventory VM
    // + GetContainerInventory()->GetViewModel()). Editor handoff, same as the storage container.
    UFUNCTION(BlueprintImplementableEvent, Category = "Corpse")
    void OnCorpseOpened(APlayerController *Interactor);

    // Cosmetic hook: the replicated DecompStage changed — a BP swaps the ragdoll/skeletal visual here (client + server).
    UFUNCTION(BlueprintImplementableEvent, Category = "Corpse")
    void OnDecompStageChanged(EMythicDecompStage NewStage);


    // Current decomposition stage (BP swaps visuals off it). ReplicatedUsing so clients fire the cosmetic hook.
    UPROPERTY(ReplicatedUsing = OnRep_DecompStage, VisibleAnywhere, BlueprintReadOnly, SaveGame, Category = "Corpse")
    EMythicDecompStage DecompStage = EMythicDecompStage::Fresh;

    UFUNCTION()
    void OnRep_DecompStage();

    UPROPERTY(Replicated, SaveGame)
    float DeathTime = 0.0f;

    UPROPERTY(Replicated, SaveGame)
    uint32 SourceNameHash = 0;

    UPROPERTY(SaveGame)
    FGuid DeathIncidentId;

    UPROPERTY(SaveGame)
    FMythicEntityId SourceEntityId;

    UPROPERTY(Replicated, SaveGame, BlueprintReadOnly, Category = "Corpse", meta = (AllowPrivateAccess = "true"))
    FGameplayTag Faction;

    UPROPERTY(Replicated, SaveGame, BlueprintReadOnly, Category = "Corpse", meta = (AllowPrivateAccess = "true"))
    FGameplayTag RoleTag;

    UPROPERTY(Replicated, SaveGame, BlueprintReadOnly, Category = "Corpse", meta = (AllowPrivateAccess = "true"))
    int32 SourceTier = 0;

    UPROPERTY(Replicated, SaveGame, BlueprintReadOnly, Category = "Corpse", meta = (AllowPrivateAccess = "true"))
    bool bRaisable = true;

    UPROPERTY(Replicated, SaveGame, BlueprintReadOnly, Category = "Corpse", meta = (AllowPrivateAccess = "true"))
    bool bAlreadyRaised = false;

    UPROPERTY(Replicated, SaveGame, BlueprintReadOnly, Category = "Corpse", meta = (AllowPrivateAccess = "true"))
    FGameplayTag SourceKind;

    UPROPERTY(Replicated, SaveGame, BlueprintReadOnly, Category = "Corpse", meta = (AllowPrivateAccess = "true"))
    bool bSkinnable = false;

    UPROPERTY(Replicated, SaveGame, BlueprintReadOnly, Category = "Corpse", meta = (AllowPrivateAccess = "true"))
    bool bSkinned = false;

    // A later harvest must use the original lethal hit even after the combat host has changed owners.
    UPROPERTY(Replicated, SaveGame, BlueprintReadOnly, Category = "Corpse", meta = (AllowPrivateAccess = "true"))
    FMythicKillContext KillContext;

    UPROPERTY(SaveGame)
    bool bHazardSignalsMuted = false;

    static class AController *ResolveController(AActor *Interactor);

private:
    UFUNCTION()
    void OnRep_BodyParts();
    TSharedPtr<struct FStreamableHandle> BodyLoad;
    void PlayAuthoredDeath();
    void SettleAuthoredDeath();
    void StartAuthoredPoseBlend(float Age, float Remaining);
    void FinishAuthoredPoseBlend();
    bool StartLocalRagdoll(const UMythicAppearanceCatalog &Catalog, float Age);
    void SettleLocalRagdoll();
    bool StartGroundedCollapse();
    void AlignLocalInteraction(const USkinnedMeshComponent &Pose);
    void AttachBodyToPose(USkinnedMeshComponent &Pose);
    void SetLocalMotion(FName State, FName Reason = NAME_None);
    void CaptureSettledPose(USkeletalMeshComponent &Source);

    UPROPERTY(ReplicatedUsing = OnRep_BodyParts, SaveGame)
    TArray<FMythicCorpseBodyPart> BodyParts;

    UPROPERTY(Transient)
    TArray<TObjectPtr<USkeletalMeshComponent>> BodyMeshes;

    UPROPERTY(Transient)
    TObjectPtr<USkeletalMeshComponent> RagdollLeader;

    FVector RagdollInitialPelvis = FVector::ZeroVector;
    double RagdollStartTime = 0.0;
    float RagdollSimulatedTime = 0.f;
    float RagdollMaxStep = 0.f;
    float RagdollMaxTravel = 0.f;
    int32 RagdollSimulatedFrames = 0;
    bool bRagdollBraked = false;

    UPROPERTY(Transient)
    TObjectPtr<UPoseableMeshComponent> SettledPose;

    UPROPERTY(Transient)
    TObjectPtr<UPoseableMeshComponent> AuthoredPoseBlend;

    TArray<FTransform> EntryBonePose;
    FTransform EntryMeshTransform;
    float EntryBlendElapsed = 0.f;
    float EntryBlendDuration = 0.f;
    FName LocalMotionState = TEXT("Pending");
    FName LocalMotionReason;
    FTransform FallbackPoseTransform;
    float FallbackBankDegrees = 0.f;

    struct FGroundedJoint {
        int32 Bone = INDEX_NONE;
        FQuat Initial = FQuat::Identity;
        FQuat Target = FQuat::Identity;
    };
    struct FGroundedCollapse {
        FTransform InitialPose;
        FQuat Rotation = FQuat::Identity;
        FVector Pivot = FVector::ZeroVector;
        FVector Slide = FVector::ZeroVector;
        float HeightOffset = 0.f;
        float BlendElapsed = 0.f;
        float Duration = 0.f;
        TArray<FGroundedJoint, TInlineAllocator<7>> Joints;
    };
    TOptional<FGroundedCollapse> GroundedCollapse;

    FTimerHandle BodyMotionTimer;

    UPROPERTY(Replicated)
    bool bHasSearchableLoot = false;

    UPROPERTY(Replicated)
    bool bHarvestReady = false;

    UPROPERTY(SaveGame)
    TArray<FMythicNpcHarvestYield> HarvestYields;

    UPROPERTY(SaveGame)
    FMythicSkinningProgress HarvestProgress;

    int32 PendingHarvestDefinitions = 0;
    bool bHarvestDefinitionFailed = false;
    void PrepareHarvestDefinitions();
    bool ServerHarvest(AMythicPlayerController &Player);
    bool FillHarvest(FMythicSkinningProgress Progress);

    float CollapseElapsed = 0.f;

    float EffectiveDecayLifetime = 300.0f;
    TArray<float> EffectiveThresholds;
    EMythicDecompStage EffectiveMaxRaisableStage = EMythicDecompStage::Decayed;

    void ResolveEffectiveConfig();

    float GetAgeSeconds() const;

    void AdvanceDecay();
    FTimerHandle DecayTimerHandle;
    bool bDecayStarted = false;

    void SetDecompStage(EMythicDecompStage NewStage);

    void RegisterCorpseHazard();
    void UnregisterCorpseHazard();
    void MuteHazardSignals();
    bool bHazardRegistered = false;

    TSet<TWeakObjectPtr<AMythicPlayerController>> Openers;

    int32 ActiveChannelRefs = 0;

    void Server_SweepOpeners();
    FTimerHandle OpenerSweepHandle;
};
