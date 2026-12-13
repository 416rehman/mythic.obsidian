
#pragma once

#include "CoreMinimal.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Mass/EntityHandle.h"
#include "World/LivingWorld/Creatures/CreatureAggressionTypes.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"
#include "MythicCreatureCharacter.generated.h"

struct FMassEntityHandle;
class UAnimSequenceBase;

UCLASS(Blueprintable)
class MYTHIC_API AMythicCreatureCharacter : public AMythicNPCCharacter {
    GENERATED_BODY()

public:
    AMythicCreatureCharacter(const FObjectInitializer &ObjectInitializer = FObjectInitializer::Get());

    static bool CanUseEmbodimentClass(const UClass *ActorClass);
    virtual void BeginPlay() override;
    virtual EMythicNPCBodyStatus GetPreparedBodyStatus() const override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &Out) const override;
    virtual void InitializeFromMassEntity(const FMassEntityHandle &InEntityHandle, const FMythicEmbodimentRole &InRole) override;

    virtual void OnReturnedToPool() override;

    /** Runtime species id this creature was embodied as (0 until InitializeFromMassEntity runs). */
    UFUNCTION(BlueprintPure, Category = "Mythic Creature")
    uint8 GetSpeciesId() const { return SpeciesId; }

    /** Pack/herd id this creature belongs to (0 = solitary). */
    UFUNCTION(BlueprintPure, Category = "Mythic Creature")
    int32 GetPackId() const { return PackId; }

    /** Effective aggression snapshotted at embodiment time [0,1] (the live value is owned by the MASS ecology layer). */
    UFUNCTION(BlueprintPure, Category = "Mythic Creature")
    float GetCurrentAggression() const { return CurrentAggression; }

    /** Canonical Creature.Species.* presentation/codex identity; invalid means the species data is not authored. */
    UFUNCTION(BlueprintPure, Category = "Mythic Creature")
    FGameplayTag GetSpeciesTag() const { return SpeciesTag; }

    TConstArrayView<FMythicCreatureHarvestYield> GetHarvestYields() const { return HarvestYields; }
    UAnimSequenceBase *GetDeathAnimation() const { return DeathAnimation; }
    UAnimSequenceBase *GetIdleAnimation() const { return IdleAnimation; }
    UAnimSequenceBase *GetWalkAnimation() const { return WalkAnimation; }
    UAnimSequenceBase *GetRunAnimation() const { return RunAnimation; }
    UAnimSequenceBase *GetStrikeAnimation() const { return StrikeAnimation; }
    float GetAnimationWalkSpeed() const { return FMath::Max(1.0f, AnimationWalkSpeed * Individual.BodyScale); }
    float GetAnimationRunSpeed() const { return FMath::Max(1.0f, AnimationRunSpeed * Individual.BodyScale); }
    float GetStrikeReach() const { return StrikeReach * Individual.BodyScale; }
    float GetTemperamentMultiplier() const { return Individual.Temperament; }
    const FMassEntityHandle &GetCreatureMassHandle() const { return CreatureMassHandle; }
    FMythicCreatureEcologyState GetCreatureEcologyState() const;
    UFUNCTION(BlueprintPure, Category = "Creature|Variation")
    EMythicCreatureAge GetIndividualAge() const { return Individual.Age; }
    UFUNCTION(BlueprintPure, Category = "Creature|Variation")
    float GetIndividualBodyScale() const { return Individual.BodyScale; }
    UFUNCTION(BlueprintPure, Category = "Creature|Variation")
    uint8 GetIndividualCoatIndex() const { return Individual.CoatIndex; }
    uint8 GetAnimationPhase() const { return static_cast<uint8>(IndividualSeed); }
    float GetStrikeWindup() const { return StrikeWindup; }
    float GetStrikeLength() const;
    float GetStrikePresentationTime() const;
    void StartStrikePresentation();
    bool IsIntrudingOnCreatureHome(const FVector &Position) const;
    UFUNCTION(BlueprintPure, Category = "Creature|Confinement")
    bool IsConfined() const { return bConfined; }
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Creature|Confinement")
    void SetConfined(bool bNewConfined);
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Creature|Confinement")
    bool ReleaseFromConfinement(AActor *ResponsibleActor);
    float GetRoamRadius() const { return LivestockRadius > 0.0f ? FMath::Min(RoamRadius, LivestockRadius) : RoamRadius; }
    FVector GetRoamOrigin(FVector SpawnOrigin) const { return LivestockRadius > 0.0f ? LivestockAnchor : SpawnOrigin; }

protected:
    virtual bool UsesAmbientAppearance() const override { return false; }
    virtual FGameplayTag GetCombatSpeciesTag() const override { return SpeciesTag; }
    virtual void RestoreMovementFromPool() override;

    virtual void BuildMassPublicIdentity(const FMythicIdentityFragment &Identity,
                                         FMythicPublicIdentitySnapshot &OutIdentity) const override;

    virtual void BuildDirectPublicIdentity(
        FMythicPublicIdentitySnapshot &OutIdentity) const override;

    /**
     * Fired on authority during preparation and on clients when the species or pack changes.
     * An authored body provides a valid default mesh and animation before using this event for species variants.
     */
    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic Creature")
    void OnCreatureInitialized(uint8 InSpeciesId, int32 InPackId);

    UFUNCTION()
    void OnRep_CreatureIdentity();

    UPROPERTY(EditDefaultsOnly, Category = "Creature")
    uint8 AuthoredSpeciesId = 0;

    UPROPERTY(EditInstanceOnly, Category = "Creature|Confinement")
    bool bStartsConfined = false;

    UPROPERTY(EditDefaultsOnly, Category = "Creature|Animation")
    TObjectPtr<UAnimSequenceBase> IdleAnimation;

    UPROPERTY(EditDefaultsOnly, Category = "Creature|Animation")
    TObjectPtr<UAnimSequenceBase> WalkAnimation;

    UPROPERTY(EditDefaultsOnly, Category = "Creature|Animation")
    TObjectPtr<UAnimSequenceBase> RunAnimation;

    UPROPERTY(EditDefaultsOnly, Category = "Creature|Animation")
    TObjectPtr<UAnimSequenceBase> StrikeAnimation;

    UPROPERTY(EditDefaultsOnly, Category = "Creature|Animation")
    TObjectPtr<UAnimSequenceBase> DeathAnimation;

    UPROPERTY(EditDefaultsOnly, Category = "Creature|Animation", meta = (ClampMin = "1.0"))
    float AnimationWalkSpeed = 140.0f;

    UPROPERTY(EditDefaultsOnly, Category = "Creature|Animation", meta = (ClampMin = "1.0"))
    float AnimationRunSpeed = 320.0f;

    UPROPERTY(EditDefaultsOnly, Category = "Creature|Animation")
    float MeshForwardYawOffset = 0.0f;

    UPROPERTY(EditDefaultsOnly, Category = "Creature|Combat", meta = (ClampMin = "10.0"))
    float StrikeReach = 210.0f;

    UPROPERTY(EditDefaultsOnly, Category = "Creature|Combat", meta = (ClampMin = "0.05"))
    float StrikeWindup = 0.48f;

    UPROPERTY(EditDefaultsOnly, Category = "Creature|Combat", meta = (ClampMin = "0.0"))
    float TerritorialDefenseDistance = 0.0f;

    UPROPERTY(EditDefaultsOnly, Category = "Creature|Movement", meta = (ClampMin = "0.0"))
    float RoamRadius = 400.0f;

    UPROPERTY(ReplicatedUsing = OnRep_CreatureIdentity)
    uint8 SpeciesId = 0;
    FGameplayTag SpeciesTag;
    FPrimaryAssetId PublicIdentityDefinitionId;
    UPROPERTY(ReplicatedUsing = OnRep_CreatureIdentity)
    int32 PackId = 0;
    float CurrentAggression = 0.0f;

    UPROPERTY(Transient)
    TArray<FMythicCreatureHarvestYield> HarvestYields;

private:
    friend class UMythicLivingWorldSubsystem;

    void ResolveSpeciesPresentation(bool bUseBaseAggression = false);
    void ApplyIndividualVariation(bool bKeepGroundContact);
    void InitializeIndividual(const FMythicEntityId &EntityId, TOptional<uint32> GenerationSeed = {});
    const FMythicCreaturePresentationRow *FindPresentation(uint8 Id) const;
    bool HasPreparedCreatureMesh() const;
    double GetPresentationTime() const;

    UPROPERTY(Replicated)
    double StrikeStartedAt = -1.0;

    UPROPERTY(ReplicatedUsing = OnRep_CreatureIdentity)
    uint32 IndividualSeed = 0;

    FMythicCreatureIndividual Individual;
    FMassEntityHandle CreatureMassHandle;
    double DirectHungerUpdatedAt = -1.0;
    float DirectHunger = 0.0f;
    TOptional<FVector> CreatureHome;
    FVector LivestockAnchor = FVector::ZeroVector;
    float LivestockRadius = 0.0f;
    bool bConfined = false;
};
