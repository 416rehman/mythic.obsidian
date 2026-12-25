#pragma once

#include "Components/SceneComponent.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerTypes.h"
#include "MythicSpawnPointComponent.generated.h"

class UMythicLivingWorldSubsystem;

/**
 * A place where the world keeps an NPC that a designer chose. In play a copy is one row in the world's list, so a
 * thousand copies add no actors. Copies in a map without streaming cells stay actors and use the same row.
 */
UCLASS(HideCategories = (Activation, Cooking, LOD, Mobility, Navigation, Physics, Rendering, Tags), meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Spawn Point"))
class MYTHIC_API UMythicSpawnPointComponent final : public USceneComponent {
    GENERATED_BODY()

public:
    UMythicSpawnPointComponent();

    /** An exact NPC from its kind, such as a training dummy. It brings its own job and faction. Leave empty to choose a job and a faction instead. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spawn Point", meta = (Categories = "Npc.Trait.Assignment"))
    FGameplayTag Assignment;

    /** Job from the NPC catalog, used without an assignment. It sets the daily work, the equipment and the combat training. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spawn Point", meta = (Categories = "NPC.Role", EditCondition = "!Assignment.IsValid()"))
    FGameplayTag ResidentRole;

    /** Faction that employs this resident, used without an assignment. Its rules must allow the chosen job. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spawn Point", meta = (Categories = "Faction"))
    FGameplayTag Faction;

    /** Keep the NPC at this place. Clear to let it roam and travel on its work schedule. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spawn Point")
    bool bStationary = false;

    /** This copy is always the same person, with one life in each world. Turn it on for somebody whom quests or memories refer to. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spawn Point")
    bool bOnePerson = false;

    /** Lives this place gives in one world, one or more. The world save counts them, so raise it only for a post that somebody new takes over. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spawn Point", meta = (ClampMin = "1", EditCondition = "!bOnePerson"))
    int32 MaxSpawnsEver = 1;

    /** Most NPCs from this place that are alive at once, one or more. Raising it makes a group. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spawn Point", meta = (ClampMin = "1", EditCondition = "!bOnePerson"))
    int32 MaxConcurrent = 1;

    /** World seconds after a death before the next life begins. Raise it to leave the post empty for longer. Zero fills it at once. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spawn Point", meta = (ClampMin = "0.0", Units = "s", EditCondition = "!bOnePerson"))
    float RespawnCooldownSeconds = 0.f;

    /** Stand exactly here, also indoors. The point is the middle of the body, not the feet. Clear to arrive out of sight on open ground nearby. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spawn Point")
    bool bExactPlace = true;

    /** What must be true before an NPC appears. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spawn Point")
    FMythicDesignerConditionSet Conditions;

    int32 GetLives() const { return bOnePerson ? 1 : MaxSpawnsEver; }

    /** Whether an NPC may appear at a copy that stands at Place now. */
    bool AreConditionsMet(const UMythicLivingWorldSubsystem& Living, const FVector& Place) const;

    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif

private:
    bool HasPlayer(const UWorld& World, const FVector& Place) const;
};
