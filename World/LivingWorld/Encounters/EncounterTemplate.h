
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/MythicDanger.h"
#include "EncounterTemplate.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMythEncounter, Log, All);

struct FMythicNpcProfile;
UENUM(BlueprintType)
enum class EMythicEncounterState : uint8 {
    Pending UMETA(DisplayName = "Pending"),

    Spawning UMETA(DisplayName = "Spawning"),

    Active UMETA(DisplayName = "Active"),

    Completing UMETA(DisplayName = "Completing"),

    Completed UMETA(DisplayName = "Completed")
};


UENUM(BlueprintType)
enum class EMythicEncounterSource : uint8 {
    Territory,
    Ambush,
    Ecology
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEncounterTemplate {
    GENERATED_BODY()

    /** Evaluation priority when the world has only one encounter slot left. Lower numbers run first. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0"))
    int32 DrawOrder = 0;

    /** Choose a local faction, the hostile faction or a kind living in the local biome. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    EMythicEncounterSource Source = EMythicEncounterSource::Territory;

    /** Role for a faction encounter. Leave empty for biome selection or to let an ambush draw from all enemy roles. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (Categories = "NPC.Role"))
    FGameplayTag Role;

    /** Unique tag identifying this encounter type */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    FGameplayTag EncounterTag;

    /** Display name for debugging */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    FText DisplayName;

    /**
     * World state prerequisites (tag query).
     * Encounter only spawns when the query matches the current world state. The world state is composed of the live
     * Environment.Weather.* , Environment.Time.* , and Environment.Season.* tags (built in
     * EncounterDirector::EvaluateTemplate). An EMPTY query (the default) imposes no constraint.
     * Example: matches Environment.Time.Night AND NOT Environment.Weather.Snow
     *          (a night-only ambush that holds off during snow).
     * NOTE: only the env tags above are currently produced — do NOT author terms that REQUIRE faction/other tags
     * (e.g. an ALL-match on a Faction.* tag) here, as nothing adds them to the container and the query would never match.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    FGameplayTagQuery RequiredWorldState;

    /** Required faction relationship for the encounter (e.g., hostile factions nearby) */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    EMythicFactionRelation MinFactionRelation = EMythicFactionRelation::Neutral;

    /** Minimum military strength of the originating faction [0.0, 1.0] */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MinMilitaryStrength = 0.0f;

    /** Minimum population of the originating faction */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0"))
    int32 MinPopulation = 0;

    /** Cooldown between activations of this encounter type (game time seconds) */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0.0"))
    float CooldownSeconds = 300.0f;

    /** Simultaneous encounters of this type across the world, at least one. Raise to let more regions host this event at once. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "1"))
    int32 MaxConcurrentInstances = 1;

    /** Base probability per evaluation tick [0.0, 1.0]. Gated by prerequisites. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float BaseProbability = 0.1f;

    /** NPCs before danger applies, at least one. Raise to send larger groups at every danger tier. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "1"))
    int32 EntityCount = 3;

    /** Max duration before the encounter auto-completes (game time seconds, 0 = infinite) */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0.0"))
    float MaxDurationSeconds = 600.0f;

    /** What the faction behind the encounter must think of a player before it comes, such as Hated. Leave it empty to accept anybody. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (Categories = "Standing"))
    FGameplayTagContainer RequiredStanding;

    /** Least bounty in coins that a player must owe that faction before the encounter comes. Raise it to keep it for the worst criminals. Zero accepts anybody. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0"))
    int32 FromBounty = 0;

    /** Turn on for an ambush that comes more often to players who haul valuable goods through dangerous country, up to twice as often. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    bool bDrawnByCargo = false;
};


struct FMythicActiveEncounter {
    uint32 EncounterId = 0;

    FGameplayTag TemplateTag;
    FGameplayTag Dispatch;
    FMythicEntityId Target;

    EMythicEncounterState State = EMythicEncounterState::Pending;

    FMythicCellCoord Cell;

    FMythicFactionId OriginFaction;

    double ActivationTime = 0.0;

    float MaxDurationSeconds = 600.0f;

    int32 EntityCount = 0;

    TArray<FMassEntityHandle> SpawnedEntities;

    FGameplayTag GetType() const { return Dispatch.IsValid() ? Dispatch : TemplateTag; }

    bool HasTimedOut(double CurrentWorldTime) const {
        if (MaxDurationSeconds <= 0.0f) {
            return false;
        }
        return (CurrentWorldTime - ActivationTime) > static_cast<double>(MaxDurationSeconds);
    }
};


UCLASS(BlueprintType, Const)
class MYTHIC_API UMythicNpcEncounterDefinition : public UPrimaryDataAsset {
    GENERATED_BODY()

public:
    /** Director gates and the spawn request for this encounter. Each encounter tag needs exactly one definition. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Encounter", meta = (ShowOnlyInnerProperties))
    FMythicEncounterTemplate Encounter;

    static const FPrimaryAssetType PrimaryAssetType;
    virtual FPrimaryAssetId GetPrimaryAssetId() const override;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};

namespace MythicEncounters {
MYTHIC_API int32 DangerScaledEntityCount(int32 BaseCount, EMythicDangerTier Tier, int32 MaxEntityCount = MAX_int32);
MYTHIC_API const FMythicNpcProfile* DrawWildKind(TConstArrayView<const FMythicNpcProfile*> Kinds, double Fraction);
}
