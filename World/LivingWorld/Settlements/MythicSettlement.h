
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Engine/DataAsset.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Social/MythicTieRules.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicSettlement.generated.h"

class USplineComponent;
class UMythicTerritoryGrid;
class UMythicNpcKindDefinition;
class UInstancedStaticMeshComponent;
class UStaticMesh;
class UMaterialInterface;


USTRUCT(BlueprintType)
struct MYTHIC_API FMythicShopSlot {
    GENERATED_BODY()

    /** Name of the shop ("The Rusty Anvil") */
    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    FString ShopName;

    /** A worker must have this authored role to run the shop. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    FGameplayTag RequiredRole;

    /** Authority/private canonical identity of the current NPC owner; invalid means vacated. */
    FMythicEntityId OwnerEntityId;

    /** Clock seconds when the owner died. An unset stamp means no pending succession. */
    TOptional<double> VacatedTime;

    /** Is this shop currently owned by a player? (Overrides NPC succession) */
    UPROPERTY(BlueprintReadOnly)
    bool bPlayerOwned = false;

    /** Player index if bPlayerOwned is true */
    UPROPERTY(BlueprintReadOnly)
    uint8 OwningPlayerIndex = 0;
};


UENUM(BlueprintType)
enum class EMythicSettlementEconomy : uint8 {
    Generic = 0 UMETA(DisplayName = "Generic"),
    Farming UMETA(DisplayName = "Farming"),
    Trade UMETA(DisplayName = "Trade"),
    Military UMETA(DisplayName = "Military"),
    Mining UMETA(DisplayName = "Mining"),
    Fishing UMETA(DisplayName = "Fishing"),
    COUNT UMETA(Hidden)
};


UENUM(BlueprintType)
enum class EMythicSpawnPointPurpose : uint8 {
    Civilian = 0 UMETA(DisplayName = "Civilian"),
    Guard UMETA(DisplayName = "Guard"),
    Enemy UMETA(DisplayName = "Enemy"),
    Any UMETA(DisplayName = "Any"),
    Livestock UMETA(DisplayName = "Livestock"),
    Mount UMETA(DisplayName = "Mount"),
    COUNT UMETA(Hidden)
};


USTRUCT(BlueprintType)
struct MYTHIC_API FMythicAuthoredSpawnAnchor {
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement", meta = (MakeEditWidget))
    FVector LocalFootLocation = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement")
    EMythicSpawnPointPurpose Purpose = EMythicSpawnPointPurpose::Any;

    /** Select a kind with a riding profile. The placed NPC keeps its identity when moved or renamed. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement", meta = (EditCondition = "Purpose == EMythicSpawnPointPurpose::Mount", EditConditionHides))
    TObjectPtr<UMythicNpcKindDefinition> MountKind;

    /** Initial heading in degrees clockwise relative to the settlement. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement", meta = (EditCondition = "Purpose == EMythicSpawnPointPurpose::Mount", EditConditionHides, Units = "deg"))
    float Facing = 0.f;

    /** Persistent NPC identity. Duplicating a point creates a new life. */
    UPROPERTY(VisibleInstanceOnly, Category = "Settlement", meta = (EditCondition = "Purpose == EMythicSpawnPointPurpose::Mount", EditConditionHides))
    FGuid PlacementId;

    /** Kinds allowed at this livestock anchor. Leave empty to choose a local domestic kind. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement", meta = (Categories = "Npc.Kind", EditCondition = "Purpose == EMythicSpawnPointPurpose::Livestock", EditConditionHides))
    FGameplayTagContainer LivestockKinds;

    /** Reachable scatter distance from this livestock anchor in centimeters. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement", meta = (ClampMin = "100.0", EditCondition = "Purpose == EMythicSpawnPointPurpose::Livestock", EditConditionHides))
    float LivestockRadius = 550.0f;

    FTransform Feet(const FTransform& Parent) const;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSpawnPoint {
    GENERATED_BODY()

    /** Authored world-space foot position; validated against live navigation on each admission. */
    UPROPERTY(BlueprintReadOnly, Category = "Settlement")
    FVector WorldLocation = FVector::ZeroVector;

    /** Owning cell — equals the embodied entity's Identity.Cell, so per-cell density bookkeeping is unchanged. */
    UPROPERTY(BlueprintReadOnly, Category = "Settlement")
    FMythicCellCoord Cell;

    /** What kind of NPC this point hosts (drives the spawner's point selection per derived role). */
    UPROPERTY(BlueprintReadOnly, Category = "Settlement")
    EMythicSpawnPointPurpose Purpose = EMythicSpawnPointPurpose::Civilian;

    /** Kinds allowed at this livestock point. Leave empty to choose a local domestic kind. */
    FGameplayTagContainer LivestockKinds;

    /** Scatter distance around a Livestock point, in centimeters. */
    float LivestockRadius = 0.0f;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSettlementData {
    GENERATED_BODY()

    /** Human-readable settlement name (e.g., "City of Avalon") */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement")
    FText DisplayName;

    /** Faction currently governing this settlement */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement")
    FMythicFactionId GoverningFaction;

    /** Grid cells that fall inside the settlement boundary (computed from spline at init) */
    UPROPERTY(BlueprintReadOnly, Category = "Settlement")
    TArray<FMythicCellCoord> RasterizedCells;

    UPROPERTY(BlueprintReadOnly, Category = "Population")
    float ResidentsPerHectare = 0.f;

    /** Gameplay tag for quest/script references (e.g., "Settlement.Avalon") */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement")
    FGameplayTag SettlementTag;

    /** Level instance or sub-level name */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement")
    FName LevelName;

    /** Center cell coordinate */
    UPROPERTY(BlueprintReadOnly, Category = "Settlement")
    FMythicCellCoord CenterCell;

    /** List of all persistent shops/roles in this settlement */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement")
    TArray<FMythicShopSlot> Shops;

    /** Economic type — drives the civilian role mix of this settlement's ambient population (farmers/merchants/etc.). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement")
    EMythicSettlementEconomy Economy = EMythicSettlementEconomy::Generic;

    /** If true, this settlement is the faction's capital — receives significance boost */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement")
    bool bIsCapital = false;

    /** Unique runtime ID assigned by the settlement registry */
    UPROPERTY(BlueprintReadOnly, Category = "Settlement")
    int32 SettlementId = INDEX_NONE;

    /** Number of MASS entities currently spawned in this settlement's cells */
    UPROPERTY(BlueprintReadOnly, Category = "Population")
    int32 CurrentEntityCount = 0;

    /** If true, this is a HOSTILE camp — its spawn points host enemies (bandits/raiders), not townsfolk. */
    UPROPERTY(BlueprintReadOnly, Category = "Population")
    bool bIsHostileCamp = false;

    /**
     * Precomputed navmesh-valid tagged spawn anchors, generated once at BeginPlay (NOT serialized — runtime placement
     * anchors derived from the live navmesh). Empty when navmesh wasn't ready / generation produced nothing → the
     * population spawner transparently falls back to the cell-center placement path (coexistence).
     */
    UPROPERTY(BlueprintReadOnly, Category = "Population", Transient)
    TArray<FMythicSpawnPoint> SpawnPoints;

    /** Whom a new resident knows from the start. Unset to follow Mythic Knowledge. */
    TOptional<FMythicTieRules> Ties;

    int32 GetCellCount() const { return RasterizedCells.Num(); }

    int32 GetSpawnPointCount() const { return SpawnPoints.Num(); }

    void RankHomes();
    int32 CountHomes(double CellSizeCm) const;
    int32 HomesInCell(int32 CellIndex, int32 Homes) const;

private:
    TArray<int32> HomeRanks;
};


UCLASS(BlueprintType, Const)
class MYTHIC_API UMythicSettlementSettings : public UDataAsset {
    GENERATED_BODY()

public:
    /** Capital transfer weight, from 1 to 5 times the World Record rule. Raising it gives a conquest more prominence in the Chronicle. At 1 it has ordinary town weight. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "1.0", ClampMax = "5.0"))
    float CapitalSignificanceMultiplier = 2.0f;
};


UCLASS(Blueprintable, meta = (DisplayName = "Settlement"))
class MYTHIC_API AMythicSettlement : public AActor {
    GENERATED_BODY()

public:
    AMythicSettlement();

#if WITH_EDITOR
    virtual bool CanChangeIsSpatiallyLoadedFlag() const override { return false; }
#endif


    /** Settlement display name shown to players */
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category = "Settlement")
    FText SettlementName;

    /** Faction tag that governs this settlement at world start (resolved to FMythicFactionId at runtime) */
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category = "Settlement", meta = (Categories = "Faction"))
    FGameplayTag InitialFactionTag;

    /** Homes per hectare, zero or more. People settle, are born and find shelter here until the homes are full, as long as the governing faction has people left outside its towns. Raise it for a larger town. Lowering it stops new arrivals and evicts nobody. Zero leaves only placed NPCs and visitors. */
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category = "Population", meta = (ClampMin = "0"))
    float ResidentsPerHectare = 100.f;

    /** Gameplay tag for referencing this settlement from quests/scripts */
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category = "Settlement")
    FGameplayTag SettlementTag;

    /** Slots in save order. Add one entry for each independent keeper. Removing or reordering entries changes the identity of shop vacancies, claims and ownership within this settlement. */
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category = "Settlement")
    TArray<FMythicShopSlot> AuthoredShops;

    /** Is this the faction's capital settlement? */
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category = "Settlement")
    bool bIsCapital = false;

    /** Economic type of this settlement — derives its civilian role mix (Generic = derive from faction production). */
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category = "Settlement")
    EMythicSettlementEconomy Economy = EMythicSettlementEconomy::Generic;

    /**
     * Server-authoritative hostility flag. When true, this settlement is a hostile camp: its generated spawn points are
     * tagged Enemy and the population spawner fills it with bandits/raiders instead of peaceful townsfolk. This is NOT
     * player-standing-based — the player is not a faction and standing is per-player & non-deterministic; hostility here
     * is a fixed property of the place (a bandit camp is a bandit camp for everyone).
     */
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category = "Population")
    bool bIsHostileCamp = false;

    /** Whom each new resident knows from the start, in place of the rules in Mythic Knowledge. Turn it on for a place where people live differently, such as a mining camp without families. */
    UPROPERTY(EditInstanceOnly, Category = "Population")
    TOptional<FMythicTieRules> Ties;

    /** Optional candidate positions in settlement-local coordinates. Navigation is checked when a body is requested. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settlement | Population")
    TArray<FMythicAuthoredSpawnAnchor> AuthoredSpawnAnchors;


    /**
     * When true (default), the editor viewport shows one translucent cube per territory cell this settlement's spline
     * covers — i.e. the cells the PopulationSpawnerProcessor will fill with MASS NPCs. Editor-only: the instanced-mesh
     * component is hidden in the shipped game. Rebuilt in OnConstruction (so it tracks spline edits / actor moves).
     */
    UPROPERTY(EditAnywhere, Category = "Spawn Preview")
    bool bShowSpawnCellsInEditor = true;


    const FMythicSettlementData &GetSettlementData() const { return SettlementData; }

    USplineComponent *GetBoundarySpline() const { return BoundarySpline; }

    void RasterizeSplineToCells(const UMythicTerritoryGrid *TerritoryGrid);

    static void RasterizeSplineCells(const USplineComponent *Spline, float CellWorldSize, FVector2D WorldOrigin,
                                     int32 GridWidth, int32 GridHeight, TArray<FMythicCellCoord> &OutCells);

    static FMythicCellCoord ComputeCenterCell(const TArray<FMythicCellCoord> &Cells);

    static EMythicSpawnPointPurpose DerivePurpose(const FMythicCellCoord &Cell, int32 Index, bool bHostile);

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(EEndPlayReason::Type Reason) override;

    virtual void OnConstruction(const FTransform &Transform) override;

#if WITH_EDITOR
    virtual void PostEditChangeProperty(FPropertyChangedEvent &PropertyChangedEvent) override;
    virtual void PostEditImport() override;
    virtual void PostDuplicate(EDuplicateMode::Type Mode) override;
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif

private:
    /** Spline component that defines the settlement boundary shape */
    UPROPERTY(VisibleAnywhere, Category = "Settlement")
    TObjectPtr<USplineComponent> BoundarySpline;

    /** Editor-only translucent cube-per-spawn-cell footprint. Hidden in the shipped game (visualization component). */
    UPROPERTY(VisibleAnywhere, Category = "Spawn Preview")
    TObjectPtr<UInstancedStaticMeshComponent> SpawnCellsISM;

    UPROPERTY()
    TObjectPtr<UStaticMesh> PreviewCellMesh;

    UPROPERTY()
    TObjectPtr<UMaterialInterface> PreviewCellMaterial;

    FMythicSettlementData SettlementData;

    void RebuildSpawnCellPreview();
    void BindMounts();

#if WITH_EDITOR
    void PreviewMounts();
    TArray<TWeakObjectPtr<USkeletalMeshComponent>> MountPreviews;
#endif

    static bool IsPointInsideSpline(const FVector2D &TestPoint, const TArray<FVector2D> &SplinePolygon);

    void BuildSpawnAnchors(const UMythicTerritoryGrid& Grid);
};
