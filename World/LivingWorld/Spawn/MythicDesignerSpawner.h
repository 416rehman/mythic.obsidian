
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerTypes.h"
#include "MythicDesignerSpawner.generated.h"

class UMythicLivingWorldSubsystem;

UCLASS(Blueprintable)
class MYTHIC_API AMythicDesignerSpawner : public AActor {
    GENERATED_BODY()

public:
    AMythicDesignerSpawner();

    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    /** Stable key for this spawner's counters and conditions; it is never used as the spawned NPC's identity. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Designer Spawner")
    FName DesignerId;

    /** Optional permanent identity for one placed NPC. A valid GUID limits this source to one life across saves. */
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, NonPIEDuplicateTransient, Category = "Designer Spawner")
    FGuid AuthoredWorldIdentityGuid;

    /** Exact NPC type from the catalog. When set, its job, faction and public identity replace the defaults below. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Designer Spawner", meta = (Categories = "NPC.Type"))
    FGameplayTag NamedType;

    /** Job from the NPC catalog. It determines the resident's daily work, equipment and combat training. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Designer Spawner", meta = (Categories = "NPC.Role"))
    FGameplayTag ResidentRole;

    /** Faction that employs this resident. Its rules must allow the chosen job. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Designer Spawner", meta = (Categories = "Faction"))
    FGameplayTag Faction;

    /** Keep a training target or posted resident in place. Clear to allow roaming and travel on the work schedule. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Designer Spawner")
    bool bStationary = false;

    /** The conditions that must all be met to spawn. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Designer Spawner")
    FMythicDesignerConditionSet Conditions;

    /** Maximum NPCs this spawner will EVER spawn across the save's lifetime (persisted). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Designer Spawner", meta = (ClampMin = "0"))
    int32 MaxSpawnsEver = 1;

    /** Minimum seconds after one of this spawner's NPCs dies before another may spawn. 0 = no cooldown. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Designer Spawner", meta = (ClampMin = "0.0"))
    float RespawnCooldownSeconds = 0.0f;

    /** Maximum NPCs from this spawner that may be alive at once. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Designer Spawner", meta = (ClampMin = "1"))
    int32 MaxConcurrent = 1;

    /** Use the placed capsule centre, including indoors. Clear to find a concealed outdoor arrival on navigation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Designer Spawner")
    bool bUseExactPlacedTransform = true;

    /** When true, the last spawn (at MaxSpawnsEver) becomes a perma-death identity once it dies. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Designer Spawner")
    bool bMarkPermaDeadOnDeath = true;

    /** True if conditions currently evaluate to met (re-gathers inputs; server-only meaningful). */
    UFUNCTION(BlueprintPure, Category = "Designer Spawner")
    bool AreConditionsMet() const;

    /** Number of lives already used across world saves. */
    UFUNCTION(BlueprintPure, Category = "Designer Spawner")
    int32 GetSpawnsEver() const;

    /** True if this spawner has reached its terminal perma-death state. */
    UFUNCTION(BlueprintPure, Category = "Designer Spawner")
    bool IsPermaDead() const;

    /** Number of this spawner's NPCs currently alive. */
    UFUNCTION(BlueprintPure, Category = "Designer Spawner")
    int32 GetLiveCount() const;

    void BeginLivingWorldRestore();
    void CompleteLivingWorldRestore();

private:
    friend class FMythicDesignerRestoreTest;
    friend class FMythicPracticeTargetTest;

    UMythicLivingWorldSubsystem* GetLWS() const;
    const FMythicDesignerSpawnerState* GetState() const;
    bool GatherInputs(FMythicDesignerConditionInputs& OutInputs) const;
    bool AnyPlayerSatisfiesPlayerGate() const;
    void TickEvaluate();
    void StopEvaluation();

    uint64 EvalCadenceHandle = 0;
};
