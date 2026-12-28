
#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "MassLODSubsystem.h"
#include "Mass/EntityHandle.h"
#include "MassAbilities/Timeline.h"
#include "GAS/Effects/MythicConditionCheckpoint.h"
#include "Tasks/Task.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/Factions/MythicKindRelations.h"
#include "World/LivingWorld/Simulation/WorldSimThread.h"
#include "World/LivingWorld/Simulation/MythicWeatherState.h"
#include "World/EnvironmentController/MythicWeatherViewSubsystem.h"
#include "World/LivingWorld/Changes/MythicWorldChange.h"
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

class FMythicVitalSchedule;
namespace MythicMassCombat { class FCombat; }
struct FMassEntityManager;
class AMythicPlayerState;
struct FMassEntityView;
struct FMythicLivingWorldCapture;
struct FMythicConditionFragment;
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
class UMythicPlacedProps;
class UMythicAreas;
class UMythicCorpses;
class UMythicGraves;
class UMythicSigns;
class UMythicPeople;
class UMythicSpoor;
class UMythicFarms;
class UMythicNpcMinds;
class UMythicTownLife;
class UMythicReputation;
class UMythicSwitches;
class UMythicWorldActions;
class UMythicWorldItems;
class UMythicWorldSites;
class UMythicWorldStorage;
class UMythicWorldVendors;
class UMythicFactionDatabaseSettings;
class UMythicTerritoryGridSettings;
class UMythicSocialGraph;
class UMythicSchemeEngine;
class UMythicItemInstance;
class UMythicInventoryComponent;
class FMythicParticipant;
struct FMythicResidentRecord;
struct FMythicNpcProfile;
struct FMythicNpcPresentation;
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
    UMythicWorldSites *GetSites() const { return Sites; }
    UMythicWorldStorage *GetStorage() const { return Storage; }
    UMythicPlacedProps *GetPlacedProps() const { return PlacedProps; }
    UMythicWorldItems *GetWorldItems() const { return WorldItems; }
    UMythicCorpses *GetCorpses() const { return Corpses; }
    UMythicGraves *GetGraves() const { return Graves; }
    UMythicSpoor *GetSpoor() const { return Spoor; }
    UMythicSigns *GetSigns() const { return Signs; }
    UMythicPeople *GetPeople() const { return People; }
    UMythicAreas *GetAreas() const { return Areas; }
    UMythicSwitches *GetSwitches() const { return Switches; }
    UMythicWorldActions *GetWorldActions() const { return WorldActions; }
    UMythicFarms *GetFarms() const { return Farms; }

    /** Runs Work on other threads. Until FinishRanking returns it may read the catalogs and the walls of this world. */
    void StartRanking(TUniqueFunction<void()> Work);
    void FinishRanking();
    UMythicWorldVendors *GetVendors() const { return Vendors; }

    UMythicSocialGraph *GetSocialGraph() const { return SocialGraph; }
    UMythicNpcMinds *GetMinds() const { return Minds; }
    UMythicTownLife *GetTownLife() const { return TownLife; }
    UMythicReputation *GetReputation() const { return Reputation; }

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

    const UMythicNpcKindDefinition* GetRoleKind() const { return Kinds->RoleKind; }
    const auto& GetKindDefinitions() const { return Kinds->Definitions; }
    const UMythicNpcKindDefinition* FindKind(FGameplayTag Tag) const { return Kinds->Find(Tag); }
    const UMythicNpcKindDefinition* FindKind(FMythicKindId Id) const { return Kinds->Find(Id); }
    const MythicNpcSpawner::FRoleCatalog& GetRoleCatalog() const { return MythicNpcSpawner::GetRoles(); }
    const FMythicKindRelations &GetKindRelations() const { return Kinds->KindRelations; }
    bool ReadNpcNeeds(FMassEntityHandle Entity, const FMythicEntityId &Expected, float &Hunger, float &Thirst) const;
    bool CanRespond(const FMassEntityView& View, const FMythicEntityId& Expected, double Now) const;
    bool ReadNpcNeeds(const FMassEntityView &View, const FMythicEntityId &Expected, double Now, float &Hunger, float &Thirst) const;
    void RecordEncounterDamage(const AActor *Source, const AActor *Victim, float HealthLost, float MaximumHealth, float Weight, bool bLethal);
    float ReadRecentEncounterStrain(const AActor &Actor) const;
    TConstArrayView<const FMythicNpcProfile *> FindWildKinds(EMythicBiome Biome) const;
    TConstArrayView<const FMythicNpcProfile *> GetDomesticKinds() const { return Kinds->Domestic; }
    uint64 AllocatePackId() { return NextPackId++; }

    int32 GetBodyStatusSpillCount() const { return BodyStatusSpills.Num(); }
    int32 GetConditionDeadlineCount() const { return ConditionDeadlines.Num(); }
    void RefreshAgentMovement(FMassEntityHandle Entity, const FMythicConditionFragment &Row, double Now);
    FMythicEncounterVitals ReadBodyVitals(FMassEntityHandle Entity, const FMythicConditionFragment &Row, double Now) const;
    bool ReadBodyCondition(FMassEntityHandle Entity, const FMythicEntityId &Expected, FMythicCondition &Out) const;
    bool ReadBodyStates(FMassEntityHandle Entity, const FMythicEntityId &Expected, FGameplayTagContainer &Out) const;

    MythicMassCombat::FCombat &MassCombat();
    TSharedRef<FMythicVitalSchedule> VitalEffects();
    TSharedPtr<FMythicVitalSchedule> FindVitalEffects() const { return VitalSchedule; }
    void CancelVitalEffects(FMassEntityHandle Entity, bool bIncludeStatuses = true);
    void CancelNpcAttack(FMassEntityHandle Entity);
    bool HasCombatAction(FMassEntityHandle Entity) const;

    bool SubmitWorldEvent(FMythicWorldEvent &Event, const FMythicDeathImpact *Death = nullptr,
                          const FMythicWitnessClaim *Claim = nullptr);

    void RegisterSettlement(AMythicSettlement *Settlement);

    /** The authority queues conquest for the next simulation step, including a paused records step. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World")
    void TransferSettlement(int32 SettlementId, FMythicFactionId NewFaction);

    void ReportLeaderCandidate(FMythicFactionId FactionId,
                               const FMythicEntityId &EntityId, float Score);

    bool IsLeaderOrShopOwner(const FMythicEntityId &EntityId) const;

    bool SettleExpiredStake(const FMythicEntityId &Recipient, uint64 Revision, const FVector &Site, int32 Coins);

    /**
     * SERVER: makes one change to the world and remembers who caused it. Trade, theft, quests and conversations all come through
     * here. True when something changed.
     */
    bool Change(const FMythicWorldChangeRow &Row, const FMythicWorldCause &Cause);
    // Names the type, because TInstancedStruct::Make copies only the base of a row that is not const.
    template <typename T> requires std::is_base_of_v<FMythicWorldChange, T>
    bool Change(const T &Row, const FMythicWorldCause &Cause) { return Change(FMythicWorldChangeRow::Make<T>(Row), Cause); }
    void ChangeAll(TConstArrayView<FMythicWorldChangeRow> Rows, const FMythicWorldCause &Cause);
    /** The latest changes, the oldest first. They are kept for the console and the debugger, and not saved. */
    TConstArrayView<FMythicWorldChangeNote> GetRecentChanges() const { return RecentChanges; }

    /** What a faction has, with everything that is still on its way into the simulation. Empty for one without an economy. */
    FMythicResourceStock GetStores(FMythicFactionId Side) const;

    /** Goods or coins that reached a faction from outside, or left it when below zero. */
    DECLARE_MULTICAST_DELEGATE_FourParams(FOnGoodsMoved, FMythicFactionId, const UItemDefinition &, int32, const FMythicEntityId &);
    FOnGoodsMoved OnGoodsMoved;

    /** Gives a new resident belongings and settles them. Whoever has no Parent here comes from the people outside the towns. */
    bool RegisterResident(const FMythicEntityId &EntityId, FMythicResidentRecord Resident, const FMythicEntityId &Parent = {});
    /** The one way into the list of residents. The population of the faction follows in the same call. */
    bool SettleResident(const FMythicEntityId &EntityId, const FMythicResidentRecord &Resident, const FMythicEntityId &Parent = {});
    bool SettleNpcPossessions(FMythicEntityId Id, FGuid Incident, FVector Location);
    /** Moves as many belongings of a dead NPC as fit from its record into the open goods of its body. */
    bool DeliverNpcPossessions(const FMythicEntityId &Id, const FGuid &Incident, UMythicInventoryComponent &Goods);
    /** Gives the one belonging of a dead NPC that lies on the ground to User, and settles it. */
    bool CollectNpcPossession(const FMythicEntityId &Drop, UMythicItemInstance &Item, FMythicParticipant &User);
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
    // Each kind of change reaches the simulation in its own way.
    friend struct FMythicStoresChange;
    friend struct FMythicInfluenceChange;
    friend struct FMythicRelationsChange;
    bool MoveStores(FMythicFactionId Side, EMythicResourceType Resource, float Units);
    bool PushInfluence(FMythicFactionId Side, const FMythicCellCoord &Cell, float Influence, int32 Reach);
    void PushFavor(FMythicFactionId Side, FMythicFactionId Other, float Points);
    TArray<FMythicWorldChangeNote> RecentChanges;

#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicWorldClockFixture;
    friend class FMythicPatrolAuthorizationClockTest;
    friend class FMythicSameKindContactTest;
    friend class FMythicPlayerDeathClosesTest;
    friend struct FMythicNpcTestWorld;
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

    void OnSimCommitted(bool bSimulated, uint64 Run);

    TArray<FMythicWorldSimThread::FSanitation> SampleSettlementSanitation() const;

    struct FBodyStatusSpill {
        FMassEntityHandle Entity;
        TArray<FMythicStatusSpill> Groups;
        FMythicRecovery Recovery;
        UE::MassAbilities::FEffectHandle Pulse;
    };
    TSparseArray<FBodyStatusSpill> BodyStatusSpills;
    friend class UMythicConditionObserver;
    friend class MythicMassCombat::FCombat;

    struct FCombatRole {
        bool bEquip = false;
        bool bUnarmed = false;
    };
    bool ResolveCombatRole(const FMassEntityView &View, FCombatRole &Out);
    TPimplPtr<MythicMassCombat::FCombat> Combat;
    TSharedPtr<FMythicVitalSchedule> VitalSchedule;
    void ResetVitalEffects();
    void ResolveBodyPulse(FMassEntityManager &Manager, const UE::MassAbilities::FDue &Due, double Now);
    bool FreeBodyStatusSpill(FMassEntityHandle Entity, int32 Slot);

    bool IsRestorableSubject(const FMythicEntityId &Subject) const;
    bool GatherConditions(FMythicConditionCheckpoint &Out, FString &Failure) const;
    void StoreBodyCondition(FMassEntityHandle Entity, FMythicConditionFragment &Row, FMythicCondition &&Saved, bool bLive = false);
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
        bool bTemporary = false;
    };
    uint64 ConditionGeneration = 0;
    TMap<FMythicEntityId, FThresholdHandle> ConditionDeadlines;
    FMythicConditionCheckpoint DetachedConditions;
    UPROPERTY(Transient)
    TObjectPtr<UInventoryProfile> NpcInventory;

    const MythicNpcSpawner::FSpawnCatalog* Kinds = nullptr;
    uint64 NextPackId = 1;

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

    UPROPERTY(Transient)
    TObjectPtr<UMythicWorldSites> Sites;

    UPROPERTY(Transient)
    TObjectPtr<UMythicWorldStorage> Storage;

    UPROPERTY(Transient)
    TObjectPtr<UMythicPlacedProps> PlacedProps;

    UPROPERTY(Transient)
    TObjectPtr<UMythicWorldItems> WorldItems;

    UPROPERTY(Transient)
    TObjectPtr<UMythicCorpses> Corpses;

    UPROPERTY(Transient)
    TObjectPtr<UMythicGraves> Graves;

    UPROPERTY(Transient)
    TObjectPtr<UMythicSpoor> Spoor;

    UPROPERTY(Transient)
    TObjectPtr<UMythicSigns> Signs;

    UPROPERTY()
    TObjectPtr<UMythicPeople> People;

    UE::Tasks::FTask Ranking;

    UPROPERTY(Transient)
    TObjectPtr<UMythicAreas> Areas;

    UPROPERTY(Transient)
    TObjectPtr<UMythicSwitches> Switches;

    UPROPERTY(Transient)
    TObjectPtr<UMythicWorldActions> WorldActions;

    UPROPERTY(Transient)
    TObjectPtr<UMythicFarms> Farms;

    UPROPERTY(Transient)
    TObjectPtr<UMythicWorldVendors> Vendors;

    UPROPERTY()
    TObjectPtr<UMythicSocialGraph> SocialGraph;

    UPROPERTY()
    TObjectPtr<UMythicNpcMinds> Minds;

    UPROPERTY()
    TObjectPtr<UMythicTownLife> TownLife;

    UPROPERTY()
    TObjectPtr<UMythicReputation> Reputation;

    uint64 TownLifeCadence = 0;
    void LiveInTowns();

    uint64 NewsCadence = 0;
    void SpreadNews();

    UPROPERTY()
    TObjectPtr<UMythicSchemeEngine> SchemeEngine;

    UPROPERTY()
    TObjectPtr<class AMythicLivingWorldReplicator> Replicator;

    TUniquePtr<FMythicPlayerResourceDeltas> PlayerResourceDeltas;
};
