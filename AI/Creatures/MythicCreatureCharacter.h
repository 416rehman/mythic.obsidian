
#pragma once

#include "CoreMinimal.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "MythicCreatureCharacter.generated.h"

struct FMassEntityHandle;

UCLASS(Blueprintable)
class MYTHIC_API AMythicCreatureCharacter : public AMythicNPCCharacter {
    GENERATED_BODY()

public:
    AMythicCreatureCharacter();

    static bool CanUseEmbodimentClass(const UClass *ActorClass);
    virtual EMythicNPCBodyStatus GetPreparedBodyStatus() const override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &Out) const override;
    virtual void InitializeFromMassEntity(const FMassEntityHandle &InEntityHandle) override;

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

protected:
    virtual bool UsesAmbientAppearance() const override { return false; }
    virtual FGameplayTag GetCombatSpeciesTag() const override { return SpeciesTag; }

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

    UPROPERTY(ReplicatedUsing = OnRep_CreatureIdentity)
    uint8 SpeciesId = 0;
    FGameplayTag SpeciesTag;
    FPrimaryAssetId PublicIdentityDefinitionId;
    UPROPERTY(ReplicatedUsing = OnRep_CreatureIdentity)
    int32 PackId = 0;
    float CurrentAggression = 0.0f;

    UPROPERTY(Transient)
    TArray<FMythicCreatureHarvestYield> HarvestYields;
};
