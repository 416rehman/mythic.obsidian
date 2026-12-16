
#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "MassLODSubsystem.h"
#include "Mass/EntityHandle.h"
#include "GAS/Effects/MythicConditionCheckpoint.h"
#include "UObject/ObjectKey.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/Factions/MythicKindRelations.h"
#include "World/LivingWorld/Simulation/WorldSimThread.h"
#include "World/LivingWorld/Simulation/MythicWeatherState.h"
#include "World/EnvironmentController/MythicWeatherViewSubsystem.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/LivingWorld/MythicPlayerEconomyDelta.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "LivingWorldSubsystem.generated.h"

/** Outcome of the authority-only logical-entity retirement transaction. */
enum class EMythicEntityRetirementResult : uint8 {
    RejectedInvalid,
    RetainedByDurableReference,
    Tombstoned,
    Dormant,
    Retired,
};

enum class EMythicBodyRelease : uint8 { Return, RememberPose, DiscardTimeline, Detach };

enum class EMythicHuskDemand : uint8 { Strike, Hit, Effect, Approach };

class AMythicNpcHusk;
struct FMassEntityManager;
class AMythicPlayerState;
struct FMassEntityView;
struct FMythicLivingWorldCapture;
struct FMythicConditionFragment;
class AMythicNPCCharacter;
class UAbilitySystemComponent;
class UInventoryProfile;
class UDataTable;
class UMythicCausalFabric;
class UMythicFactionDatabase;
class UMythicTerritoryGrid;
class UMythicSettlementRegistry;
struct FMythicSettlementData;
class AMythicSettlement;
class UMythicPersistentNPCRegistry;
class UMythicDesignerSpawnerRegistry;
class UMythicDomesticPopulation;
class UMythicFactionDatabaseSettings;
class UMythicTerritoryGridSettings;
class UMythicSocialGraph;
class UMythicSchemeEngine;
class AMythicCorpse;
class AMythicWorldItem;
class UMythicInventoryComponent;
struct FMythicResidentRecord;
struct FMythicCreatureSpeciesRow;
struct FMythicCreaturePresentationRow;
struct FMythicSpawnPoint;
enum class EMythicBiome : uint8;

UCLASS()
class MYTHIC_API UMythicLivingWorldSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    UMythicWeatherViewSubsystem &GetWeatherView() const { return *WeatherView; }

    bool RequestWeather(FGameplayTag Tag, bool bInstant);
    void SetWeatherPaused(bool bPaused);
    void SetWindTarget(const FLinearColor &Position);

    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;

    virtual ~UMythicLivingWorldSubsystem() override;


    /** Get the causal fabric for event queries. Lock-free read. */
    UFUNCTION(BlueprintCallable, Category = "Living World")
    UMythicCausalFabric *GetCausalFabric() const { return CausalFabric; }

    /** Get the faction database for faction queries. Lock-free read. */
    UFUNCTION(BlueprintCallable, Category = "Living World")
    UMythicFactionDatabase *GetFactionDatabase() const { return FactionDB; }

    bool IsAnyFactionInFamine() const;


    /** Get the territory grid for spatial queries. Lock-free read. */
    UFUNCTION(BlueprintCallable, Category = "Living World")
    UMythicTerritoryGrid *GetTerritoryGrid() const { return TerritoryGrid; }

    /** Get the settlement registry for settlement queries. */
    UFUNCTION(BlueprintCallable, Category = "Living World")
    UMythicSettlementRegistry *GetSettlementRegistry() const { return SettlementRegistry; }

    /** Get the persistent NPC registry for death tracking. */
    UFUNCTION(BlueprintCallable, Category = "Living World")
    UMythicPersistentNPCRegistry *GetPersistentNPCRegistry() const { return PersistentNPCRegistry; }

    /** Get the designer-spawner registry (per-DesignerId SpawnsEver / perma-death counters). Server-mutated only. */
    UFUNCTION(BlueprintCallable, Category = "Living World")
    UMythicDesignerSpawnerRegistry *GetDesignerSpawnerRegistry() const { return DesignerSpawnerRegistry; }
    UMythicDomesticPopulation *GetDomesticPopulation() const { return DomesticPopulation; }

    UMythicSocialGraph *GetSocialGraph() const { return SocialGraph; }

    UMythicSchemeEngine *GetSchemeEngine() const { return SchemeEngine; }

    /** Initial population and restored residents are ready for streamed posts to bind. */
    FSimpleMulticastDelegate OnPopulationReady;

    /** Is the living world system initialized and running? */
    UFUNCTION(BlueprintCallable, Category = "Living World")
    bool IsSystemActive() const;

    /** Queued work from a previous simulation must not cross a checkpoint restore. */
    uint64 GetSimulationRun() const { return SimulationRun; }

    /** The replacement registry is available during restore before the simulation thread restarts. */
    bool CanBindIdentity(const UWorld *World) const { return World && SimulationWorld.Get() == World && PersistentNPCRegistry != nullptr; }

    DECLARE_MULTICAST_DELEGATE(FMythicOnWorldSimCommitted);
    FMythicOnWorldSimCommitted OnWorldSimCommitted;

    void RegisterEmbodiedActor(FMassEntityHandle Entity, AMythicNPCCharacter *Actor);
    void UnregisterEmbodiedActor(FMassEntityHandle Entity);
    AMythicNPCCharacter *FindEmbodiedActor(FMassEntityHandle Entity) const;
    const TMap<FMassEntityHandle, TWeakObjectPtr<AMythicNPCCharacter>> &GetEmbodiedActors() const { return EmbodiedActors; }
    const UMythicNpcKindDefinition* GetRoleKind() const { return Kinds->RoleKind; }
    const TMap<uint8, const FMythicCreatureSpeciesRow *> &GetCreatureSpeciesRows() const { return Kinds->Species; }
    UClass* GetRoleBodyClass() const { return RoleBodyClass.Get(); }
    const UMythicNpcKindDefinition* FindKind(FGameplayTag Kind) const { return Kinds->ByTag.FindRef(Kind); }
    const MythicPedFactory::FRoleCatalog& GetRoleCatalog() const { return MythicPedFactory::GetRoles(); }
    const FMythicCreatureSpeciesRow *FindCreatureSpecies(uint8 SpeciesId) const;
    const FMythicCreatureSpeciesRow *FindCreatureSpecies(FGameplayTag SpeciesTag) const;
    const FMythicCreaturePresentationRow *FindCreaturePresentation(uint8 SpeciesId) const;
    const FMythicKindRelations &GetKindRelations() const { return Kinds->KindRelations; }
    bool RecordPredation(AMythicNpcHusk& Predator, const FMythicEntityId& Expected, FGameplayTag Prey);
    bool ReadNpcNeeds(FMassEntityHandle Entity, const FMythicEntityId &Expected, float &Hunger, float &Thirst) const;
    bool ReadNpcNeeds(const FMassEntityView &View, const FMythicEntityId &Expected, double Now, float &Hunger, float &Thirst) const;
    void RecordEncounterDamage(UAbilitySystemComponent &Attacker, UAbilitySystemComponent &Defender,
                               float HealthLostFraction, bool bLethal);
    float ReadRecentEncounterStrain(const AActor &Actor, const UAbilitySystemComponent *ASC = nullptr) const;
    TConstArrayView<const FMythicCreatureSpeciesRow *> FindWildCreatureSpecies(EMythicBiome Biome) const;
    TConstArrayView<const FMythicCreatureSpeciesRow *> GetDomesticCreatureSpecies() const { return Kinds->Domestic; }
    uint16 AllocateCreaturePackId();


    AMythicNPCCharacter *AcquireEmbodiedActor(FMassEntityHandle Entity, UClass *ActorClass, const FVector &Loc, const FRotator &Rot);

    int32 GetBodyStatusSpillCount() const { return BodyStatusSpills.Num(); }
    int32 GetConditionDeadlineCount() const { return ConditionDeadlines.Num(); }
    void RefreshAgentMovement(FMassEntityHandle Entity, const FMythicConditionFragment &Row, double Now);
    FMythicEncounterVitals ReadBodyVitals(FMassEntityHandle Entity, const FMythicConditionFragment &Row, double Now) const;
    bool ReadBodyCondition(FMassEntityHandle Entity, const FMythicEntityId &Expected, FMythicCondition &Out) const;
    bool ActivateEmbodiedActor(FMassEntityHandle Entity, AMythicNPCCharacter *Actor);
    bool ReleaseEmbodiedActor(FMassEntityHandle Entity, AMythicNPCCharacter *Actor,
                              EMythicBodyRelease Mode = EMythicBodyRelease::Return);

    AMythicNpcHusk *FindHusk(FMassEntityHandle Entity) const;
    AMythicNpcHusk *ClaimHit(FMassEntityHandle Entity, const FMythicEntityId &Expected);
    bool RequestHusk(FMassEntityHandle Entity, const FMythicEntityId &Expected, EMythicHuskDemand Priority,
                     FMassViewerHandle Viewer, double DistanceSquared, double Until);
    void CancelHuskRequest(FMassEntityHandle Entity) {
        PendingHusks.Remove(Entity);
        // A place filled midway through the last interval must be reclaimable on the next decision.
        if (auto *Lease = ActiveHusks.Find(Entity)) Lease->Until = -1.;
    }
    void ServiceHusks(FMassEntityManager &Manager, double Now);
    bool HasAgentBody(FMassEntityHandle Entity) const;
    bool HasHuskDemand(FMassEntityHandle Entity) const { return ActiveHusks.Contains(Entity) || PendingHusks.Contains(Entity); }
    int32 NumActiveHusks() const { return ActiveHusks.Num(); }
    int32 NumHusks() const { return ActiveHusks.Num() + IdleHusks.Num(); }
    void RefreshCombatScaling();

    bool SubmitWorldEvent(FMythicWorldEvent &Event, float *OutWitnessRadius = nullptr, const FMythicDeathImpact *Death = nullptr,
                          const FMythicWitnessClaim *Claim = nullptr);

    void RegisterSettlement(AMythicSettlement *Settlement);

    /** The authority queues conquest for the next simulation step, including a paused records step. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World")
    void TransferSettlement(int32 SettlementId, FMythicFactionId NewFaction);

    void ReportLeaderCandidate(FMythicFactionId FactionId,
                               const FMythicEntityId &EntityId, float Score);

    bool IsLeaderOrShopOwner(const FMythicEntityId &EntityId) const;

    bool SettleExpiredStake(const FMythicEntityId &Recipient, uint64 Revision, const FVector &Site, int32 Coins);
    void EnqueuePlayerResourceDelta(FMythicFactionId FactionId, EMythicResourceType Axis, float Delta);

    bool RegisterResident(const FMythicEntityId &EntityId, FMythicResidentRecord Resident);
    const FMythicResidentRecord *ResolveTemporaryPedInventory(const FMythicEntityId &EntityId, FGameplayTag Role);
    bool SettleNpcPossessions(FMythicEntityId Id, FGuid Incident, FVector Location,
                              UMythicInventoryComponent *Source, AMythicCorpse *Body);
    bool ReleaseNpcPossessions(FMythicEntityId Id, UMythicInventoryComponent &Source);
    bool TransferNpcPossessionsToCorpse(AMythicCorpse &Body);
    bool CollectNpcPossession(AMythicWorldItem &Drop, UMythicInventoryComponent &Destination);
    void RetryNpcPossessions();

    /**
     * Atomically checks all durable LivingWorld owners before retiring a canonical identity record. Tombstoned
     * identities retain their record but authorize logical Mass destruction; durable live references do not.
     */
    EMythicEntityRetirementResult TryRetireEntityIdentity(
        const FMythicEntityId &EntityId);

    /** Returns true when a retirement result authorizes destruction of the entity's logical Mass embodiment. */
    static bool AuthorizesLogicalEntityDestruction(
        EMythicEntityRetirementResult Result) {
        return Result == EMythicEntityRetirementResult::Dormant
               || Result == EMythicEntityRetirementResult::Retired
               || Result == EMythicEntityRetirementResult::Tombstoned;
    }

    /**
     * Clears durable world roles after a saved logical person exhausts rehydration retries, then retires the identity
     * when no dossier or tombstone still owns it. The failing subsystem must remove its own durable reference first.
     */
    EMythicEntityRetirementResult HandleUnrestorableLogicalEntity(
        const FMythicEntityId &EntityId);

    bool CopySettlementAtCell(const FMythicCellCoord &Cell, FMythicSettlementData &Out);
    bool FindResidentScheduleStep(FMythicCellCoord From, const FMythicResidentRecord& Resident,
        bool bWork, bool bSocial, FMythicCellCoord& Out);
    bool IsSettlementCell(const FMythicCellCoord &Cell);

    bool CopySettlementById(int32 SettlementId, FMythicSettlementData &Out);

    void CopyAllSettlementIds(TArray<int32> &OutIds);
    void CopyLivestockAnchors(TArray<FMythicSpawnPoint> &OutAnchors);

    int32 GetSettlementCountSafe();

    AMythicSettlement *GetSettlementActorSafe(int32 SettlementId);

    bool CopySimDiagnostics(uint64 &OutTickCount, float &OutTickIntervalSeconds, bool &OutRunning);


    void SettleCheckpointConditions();
    TSharedPtr<FMythicLivingWorldCapture> CaptureLivingWorld(FString *OutFailure = nullptr);
    void SaveLivingWorld(FArchive &Ar);

    struct FSaveFrame;
    bool RestorePlayerCondition(AMythicPlayerState &Player);
    bool DetachPlayerCondition(const AMythicPlayerState &Player);
    TSharedPtr<FSaveFrame> PrepareLivingWorld(const TArray<uint8> &Blob, FName &OutDiagnostic) const;
    bool InstallLivingWorld(FSaveFrame &Frame);
    void LoadLivingWorld(class FMemoryReader &Ar);

    /** Validate every owner and cross-reference without changing live state. */
    bool PreflightLoadLivingWorld(const TArray<uint8> &Blob, FName &OutDiagnostic) const;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicWorldClockFixture;
    friend class FMythicPatrolAuthorizationClockTest;
    friend class FMythicSameKindContactTest;
    friend class FMythicCombatTagDeadlineTest;
    friend class FMythicPlayerDeathClosesTest;
    friend class FMythicEntityLifeKeyedTest;
    friend struct FMythicWeatherFixture;
    friend struct FMythicDeathFixture;
#endif
    friend struct FMythicReserveInjectionProbe;

    struct FSimulationEpoch {
        static constexpr int32 SaveVersion = 1;
        void Serialize(FArchive &Ar);
        double WorldTime = 0.0;
        double NextTick = 0.0;
        bool bPaused = false;
    };

    bool LoadSettings();

    void InitializeSharedData();
    friend class UMythicWorldSaveSubsystem;
    bool PrepareWorld();
    bool StartPreparedWorld();
    void ReleaseWorld();
    virtual void OnWorldEndPlay(UWorld &InWorld) override;
    virtual void PreDeinitialize() override;

    friend class AMythicLivingWorldReplicator;
    bool AdoptWeather();
    UPROPERTY(Transient)
    TObjectPtr<UMythicWeatherViewSubsystem> WeatherView;
    void StartSimulation(double FirstTick);
    int32 WakeSimulation(int32 Requested);

    void StopSimulation();

    void SeedTerritoryFromSettlements();

    void BeginEntityIdentityRestoreBarrier();

    bool CompleteEntityIdentityRestoreBarrier();

    bool LoadSpawnCatalog();
    bool RetireNpcPossessions(const FMythicEntityId &Id, UMythicInventoryComponent &Source);

    void OnSimCommitted(bool bSimulated, uint64 Run);

    TArray<FMythicWorldSimThread::FSanitation> SampleSettlementSanitation() const;

    TMap<FMassEntityHandle, TWeakObjectPtr<AMythicNPCCharacter>> EmbodiedActors;
    struct FBodyStatusSpill {
        FMassEntityHandle Entity;
        TArray<FMythicStatusSpill> Groups;
        FMythicRecovery Recovery;
    };
    TSparseArray<FBodyStatusSpill> BodyStatusSpills;
    friend class UMythicConditionObserver;
    bool FreeBodyStatusSpill(FMassEntityHandle Entity, int32 Slot);
    struct FHuskRequest {
        FMythicEntityId Expected;
        double DistanceSquared = 0.;
        FMassViewerHandle Viewer;
        EMythicHuskDemand Priority = EMythicHuskDemand::Effect;
        double NeedBy = TNumericLimits<double>::Max();
    };
    struct FHuskLease {
        TWeakObjectPtr<AMythicNpcHusk> Body;
        double Until = 0.;
        double DistanceSquared = 0.;
        FMassViewerHandle Viewer;
        uint64 HitFrame = 0;
    };
    TMap<FMassEntityHandle, FHuskLease> ActiveHusks;
    TMap<FMassViewerHandle, int32> ViewerHusks;
    TMap<FMassEntityHandle, FHuskRequest> PendingHusks;
    TArray<TWeakObjectPtr<AMythicNpcHusk>> IdleHusks;
    TArray<FMassEntityHandle> HuskOrder;
    bool bSortHusks = false;
    TArray<FMassEntityHandle> RetiringHusks;
    TArray<FMassEntityHandle> MotionHusks;
    double LastHuskMotion = -1.;
    uint64 HuskFrame = 0;
    uint64 HuskCycles = 0;
    bool bChangingHusks = false;
    bool CompleteConditionTransfer(FMassEntityHandle Entity, const FMythicEntityId &Id);
    void WarmHusks();
    void ResetHusks();
    AMythicNpcHusk *SpawnHusk(const UMythicNpcKindDefinition &Profile, bool bUnarmed);
    AMythicNpcHusk *TakeHusk(const UMythicNpcKindDefinition &Profile, bool bUnarmed);
    AMythicNpcHusk *AdmitHusk(FMassEntityHandle Entity, const FHuskRequest &Request, bool bDeadline = false);
    void UnchargeHusk(FMassViewerHandle Viewer);
    bool MakeHuskRoom(const FHuskRequest &Request, bool bTransfer = false);
    bool ReleaseHusk(FMassEntityHandle Entity, bool bDiscard = false);
    bool IsRestorableSubject(const FMythicEntityId &Subject) const;
    bool GatherConditions(FMythicConditionCheckpoint &Out, FString &Failure) const;
    void StoreBodyCondition(FMassEntityHandle Entity, FMythicConditionFragment &Row, FMythicCondition &&Saved);
    void AttachBodyCondition(FMassEntityHandle Entity, const FMythicEntityId &Id, FMythicConditionFragment &Row);
    void DetachBodyCondition(FMassEntityHandle Entity, const FMythicConditionFragment &Row);
    void CancelConditionDeadline(const FMythicEntityId &Id);
    void ClearConditionDeadlines();
    void ArmConditionDeadline(FMassEntityHandle Entity, const FMythicCondition &Saved, double Earliest = 0.);
    void ResolveConditionDeadline(FMythicEntityId Id, uint64 Generation);

    struct FThresholdHandle {
        FMassEntityHandle Entity;
        uint64 Handle = 0;
        uint64 Generation = 0;
        TWeakObjectPtr<AMythicNpcHusk> Retiring;
        bool bTemporary = false;
    };
    uint64 ConditionGeneration = 0;
    TMap<FMythicEntityId, FThresholdHandle> ConditionDeadlines;
    FMythicConditionCheckpoint DetachedConditions;
    UPROPERTY(Transient)
    TObjectPtr<UInventoryProfile> NpcInventory;

    struct FEmbodimentPool {
        TMap<FObjectKey, TArray<TWeakObjectPtr<AMythicNPCCharacter>>> ByAttack;
        int32 Count = 0;
        void DropStale();
    };
    TMap<TObjectPtr<UClass>, FEmbodimentPool> EmbodimentPool;
    void ParkEmbodiedActor(FMassEntityHandle Entity, AMythicNPCCharacter &Actor);

    UPROPERTY(Transient)
    TObjectPtr<UClass> RoleBodyClass;

    const MythicPedFactory::FSpawnCatalog* Kinds = nullptr;
    uint16 NextCreaturePackId = 1;

    UPROPERTY()
    TObjectPtr<UMythicCausalFabric> CausalFabric;

    UPROPERTY()
    TObjectPtr<UMythicFactionDatabase> FactionDB;

    UPROPERTY()
    TObjectPtr<UMythicTerritoryGrid> TerritoryGrid;

    TWeakObjectPtr<UWorld> SimulationWorld;
    TPimplPtr<class FMythicWeatherSimulation> WeatherSimulation;
    TUniquePtr<FMythicWorldSimThread> SimThread;
    uint64 SimulationDeadline = 0;
    uint64 SimulationRun = 0;
    bool bReplacingCheckpoint = false;
    double FirstSimulationTick = 0.0;

    UPROPERTY()
    TObjectPtr<const UMythicFactionDatabaseSettings> FactionConfig;

    UPROPERTY()
    TObjectPtr<const UMythicTerritoryGridSettings> TerritoryConfig;

    UPROPERTY()
    TObjectPtr<UMythicSettlementRegistry> SettlementRegistry;

    UPROPERTY()
    TObjectPtr<UMythicPersistentNPCRegistry> PersistentNPCRegistry;

    UPROPERTY()
    TObjectPtr<UMythicDesignerSpawnerRegistry> DesignerSpawnerRegistry;

    UPROPERTY()
    TObjectPtr<UMythicDomesticPopulation> DomesticPopulation;

    UPROPERTY()
    TObjectPtr<UMythicSocialGraph> SocialGraph;

    UPROPERTY()
    TObjectPtr<UMythicSchemeEngine> SchemeEngine;

    UPROPERTY()
    TObjectPtr<class AMythicLivingWorldReplicator> Replicator;

    TUniquePtr<FMythicPlayerResourceDeltas> PlayerResourceDeltas;
};
