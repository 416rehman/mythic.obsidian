#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/DeveloperSettings.h"
#include "MythicPopulationSettings.generated.h"

class UAnimSequenceTransformProviderData;
class UMaterialInterface;
class USkeletalMesh;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicAgentRotationConfig {
    GENERATED_BODY()

    /** Enabled turns NPCs during movement without a second transform write. Disable to compare controller-driven facing. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rotation")
    bool bRotateInMovementComponent = false;

    /** NPC turn speed in degrees per second, from zero to the yaw limit. Raise for quicker turns or lower for wider turns. Zero prevents turning. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rotation", meta = (ClampMin = "0"))
    float YawRateDegreesPerSecond = 0.f;

    /** Upper bound on NPC yaw in degrees per second, zero or more. Raise to permit faster turns or lower to limit abrupt changes in facing. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rotation", meta = (ClampMin = "0"))
    float MaxYawRateDegreesPerSecond = 0.f;

    FRotator RotationRate() const {
        const float Speed = FMath::Clamp(YawRateDegreesPerSecond, 0.f, FMath::Max(0.f, MaxYawRateDegreesPerSecond));
        return FRotator(0.f, Speed, 0.f);
    }
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicAgentFloorConfig {
    GENERATED_BODY()

    /** Enabled sweeps every frame under stationary NPCs. Disable to reuse the floor until movement, a teleport or a changed base requires another sweep. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Floor")
    bool bAlwaysCheckFloor = false;
};

struct FMythicPopulationPreparation {
    float Minimum;
    float LookaheadSeconds;
    float Maximum;

    bool IsValid() const {
        return FMath::IsFinite(Minimum) && Minimum >= 0.f && FMath::IsFinite(LookaheadSeconds)
            && LookaheadSeconds >= 0.f && FMath::IsFinite(Maximum) && Maximum >= Minimum;
    }

    float ForSpeed(double Speed) const {
        const double Lead = Speed > 0. && FMath::IsFinite(Speed) ? Speed * LookaheadSeconds : 0.;
        return static_cast<float>(FMath::Min<double>(Minimum + Lead, Maximum));
    }
};

struct FMythicPopulationView {
    float EnterSquared;
    float ExitSquared;
    float MaxSquared;
    int32 Limit;

    float NearestSquared(bool bAlreadyVisible) const {
        return bAlreadyVisible ? ExitSquared : EnterSquared;
    }
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Population"))
class MYTHIC_API UMythicPopulationSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicPopulationSettings &Get() { return *GetDefault<UMythicPopulationSettings>(); }

    /** One animation provider per modular skeletal mesh. Add a compatible track to let Mass animate that part or remove it to keep the full appearance. */
    UPROPERTY(Config, EditAnywhere, Category = "Presentation")
    TMap<TSoftObjectPtr<USkeletalMesh>, TSoftObjectPtr<UAnimSequenceTransformProviderData>> PartProviders;

    /** One instanced palette material per source material. Add a match to batch that surface with its colours intact or remove it to retain the original body. */
    UPROPERTY(Config, EditAnywhere, Category = "Presentation")
    TMap<TSoftObjectPtr<UMaterialInterface>, TSoftObjectPtr<UMaterialInterface>> PaletteMaterials;

    /** One animation provider per authored species id. Add a compatible track for Mass presentation or remove it to exclude that id from the view. The spawn catalog checks each id. */
    UPROPERTY(Config, EditAnywhere, Category = "Presentation")
    TMap<uint8, TSoftObjectPtr<UAnimSequenceTransformProviderData>> SpeciesProviders;

    /** Camera distance in cm at which Mass can take over a new body, between exit and maximum distance. Raise to keep detailed bodies longer or lower to batch sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Distance", meta = (Units = "cm", ClampMin = "0"))
    float EnterDistance;

    /** Camera distance in cm for returning a visible instance to its near body, from zero to enter distance. Raise for earlier handoff or lower to avoid repeated swaps. */
    UPROPERTY(Config, EditAnywhere, Category = "Distance", meta = (Units = "cm", ClampMin = "0"))
    float ExitDistance;

    /** Furthest camera distance in cm for Mass bodies, at least the enter distance. Raise for longer visibility or lower to reduce rendering and replication work. */
    UPROPERTY(Config, EditAnywhere, Category = "Distance", meta = (Units = "cm", ClampMin = "0"))
    float MaxDistance;

    /** Modular bodies per viewer, zero to the view row limit. Raise to batch more equipped NPCs or lower to leave more in their detailed representation. Zero disables this view. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "0"))
    int32 MaxModularInstancesPerView;

    /** Species bodies per viewer, zero to the view row limit. Raise to batch more tracked species or lower to reduce instance uploads. Zero disables this view. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "0"))
    int32 MaxSpeciesInstancesPerView;

    /** Rows per connection and representation, zero or more. Raise to allow larger view budgets and client acknowledgements or lower to cap server processing per update. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "0"))
    int32 MaxViewRows;

    /** Idle NPCs the server may retain per representation, zero to the retention row limit. Raise to avoid rebuilding bodies or lower to conserve memory. Zero stops retention. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "0"))
    int32 MaxRetainedPerView;

    /** Server retention ceiling in rows per representation, zero or more. Raise for larger memory budgets or lower to restrict how many idle NPCs each view can hold. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "0"))
    int32 MaxRetentionRows;

    /** Stationary preparation radius in cm, from zero to the maximum distance. Raise for earlier server preparation or lower to prepare fewer NPCs. */
    UPROPERTY(Config, EditAnywhere, Category = "Preparation", meta = (ClampMin = "0", Units = "cm"))
    float MinPreparationDistance;

    /** Horizontal travel time to anticipate in seconds, zero or more. Raise to prepare NPCs earlier for fast riders or lower to reduce work in transit. */
    UPROPERTY(Config, EditAnywhere, Category = "Preparation", meta = (ClampMin = "0", Units = "s"))
    float PreparationLookaheadSeconds;

    /** Preparation ceiling in cm, at least the minimum distance. Raise to anticipate faster travel or lower to cap work during movement. */
    UPROPERTY(Config, EditAnywhere, Category = "Preparation", meta = (ClampMin = "0", Units = "cm"))
    float MaxPreparationDistance;

    /** Maximum preparation time in world seconds, above zero. Raise to allow slower streaming or lower to release stalled NPC requests sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "0", Units = "s"))
    double BodyPreparationTimeout;

    /** World seconds between visibility checks on retiring NPCs, above zero. Raise to trace less often or lower to reclaim unseen bodies sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "0", Units = "s"))
    double BodyVisibilityCheckInterval;

    /** World seconds between resident exchanges, above zero. Raise to reduce churn or lower to admit nearby residents sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "0", Units = "s"))
    double ResidentExchangeInterval;

    /** Residents checked for visibility per exchange, at least one. Raise to find an unseen replacement faster or lower to limit traces. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 MaxResidentVisibilityChecks;

    /** Modular NPC bodies per player, at least one. Raise for fuller crowds or lower to reduce authority movement and combat work. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 ModularBodiesPerPlayer;

    /** Species NPC bodies per player, zero or more. Raise for denser herds or lower to reduce authority movement and combat work. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "0"))
    int32 SpeciesBodiesPerPlayer;

    /** Reactive minds per player, at least one. Raise to score more offscreen NPCs or lower to reduce Decision work. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 MindsPerPlayer;

    /** Total bodies on a solo or listen host, at least one. Raise to support more separate groups or lower to reserve rendering time. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 HostBodyLimit;

    /** Total bodies on a dedicated server, at least one. Raise for more separate groups or lower to reserve simulation time. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 ServerBodyLimit;

    /** Pending bodies per player, at least one. Raise to overlap more streaming or lower to conserve memory during admission. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 PendingPerPlayer;

    /** Tier promotions and releases per player per frame, at least one. Raise to populate a new area faster or lower to reduce Mass composition work. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 PromotionsPerPlayer;

    /** Significance scores per player per census, at least one. Raise for more responsive distant activation or lower to reduce scoring work. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 RescoresPerPlayer;

    static int32 CrowdLimit();
    bool HasValidAdmission() const;

    /** Placement queries per authority tick, from one to 200. Raise to admit more NPCs in crowded cells or lower to limit navigation and overlap work. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "1", ClampMax = "200"))
    int32 MaxPlacementValidationsPerTick;

    /** Bodies prepared or made active per player per authority frame, one or more. Raise to admit more NPCs at once or lower for steadier frame times. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "1"))
    int32 MaxBodyWorkPerTick;

    /** NPC facing during movement. Enable movement-driven turning to save transform writes and raise or lower the yaw rate to adjust response speed. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Movement")
    FMythicAgentRotationConfig NPCRotation;

    /** NPC floor queries. Enable continuous checks for immediate stationary updates or disable to save idle sweeps. Player movement is independent. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Movement")
    FMythicAgentFloorConfig NPCFloor;

    FMythicPopulationPreparation Preparation() const {
        return { MinPreparationDistance, PreparationLookaheadSeconds, MaxPreparationDistance };
    }

    FMythicPopulationView ModularView() const { return View(MaxModularInstancesPerView); }
    FMythicPopulationView SpeciesView() const { return View(MaxSpeciesInstancesPerView); }
    int32 RetainedLimit() const { return FMath::Clamp(MaxRetainedPerView, 0, FMath::Max(0, MaxRetentionRows)); }
    bool AcceptsViewRows(int32 Count) const { return Count >= 0 && Count <= MaxViewRows; }

private:
    FMythicPopulationView View(int32 Requested) const {
        return {FMath::Square(EnterDistance), FMath::Square(ExitDistance), FMath::Square(MaxDistance),
            FMath::Clamp(Requested, 0, FMath::Max(0, MaxViewRows))};
    }
};
