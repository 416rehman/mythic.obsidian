
#pragma once

#include "CoreMinimal.h"
#include "Templates/PimplPtr.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/Entity/MythicEntityId.h"
#include "CausalFabric.generated.h"


UENUM()
enum class EMythicRecordRetention : uint8 {
    Never,
    Hot,
    Summary
};

/** One authority review can outlive the hot ring. Only the writer assigns an id, at append. */
struct FMythicWitnessClaim {
    bool IsBound() const { return Root.IsValid(); }
    /** The act that it stands for. Zero until the world record has taken the act in. */
    uint32 GetAct() const { return Root ? *Root : 0; }
    /** A claim on an act that is on record. Unbound for zero. */
    static FMythicWitnessClaim On(uint32 Act);

private:
    friend class UMythicCausalFabric;
    TSharedPtr<uint32, ESPMode::ThreadSafe> Root;
};

USTRUCT()
struct MYTHIC_API FMythicWorldEvent {
    GENERATED_BODY()

    uint32 EventId = 0;

    uint32 ParentEventId = 0;

    FGuid IncidentId;
    uint32 Strikes = 0;
    double HealthLost = 0.;

    double WorldTime = 0.0;

    FMythicCellCoord Cell;

    FMythicFactionId PrimaryFaction;

    FMythicFactionId SecondaryFaction;

    FGameplayTag EventTag;

    FMythicMoralAction MoralVector;

    /** Authority/private canonical subject identity; never included in public LivingWorld proxies. */
    FMythicEntityId PerpEntityId;

    /** Deterministic subject-name input retained separately from canonical identity. */
    uint32 PerpNameSeed = 0;

    /** Authority/private canonical victim identity; never included in public LivingWorld proxies. */
    FMythicEntityId VictimEntityId;

    /** Deterministic victim-name input retained separately from canonical identity. */
    uint32 VictimNameSeed = 0;

    float Significance = 0.0f;

    uint16 CategoryFlags = 0;

    EMythicActionCategory ActionCategory = EMythicActionCategory::Melee;

    uint8 VisibilityGroup = 0;

    EMythicRecordRetention Retention = EMythicRecordRetention::Summary;
    bool bRetainSubject = true;
    const FMythicEntityId &Subject() const;
};

namespace EMythicEventCategory {
    constexpr uint16 Combat = 1 << 0;
    constexpr uint16 Crime = 1 << 1;
    constexpr uint16 Death = 1 << 2;
    constexpr uint16 Trade = 1 << 3;
    constexpr uint16 Diplomacy = 1 << 4;
    constexpr uint16 Territory = 1 << 5;
    constexpr uint16 Social = 1 << 6;
    constexpr uint16 Environment = 1 << 7;
    constexpr uint16 Magic = 1 << 8;
    constexpr uint16 Scheme = 1 << 9;
    constexpr uint16 Encounter = 1 << 10;
}

enum class EMythicRecordReader : uint8 {
    Chronicle,
    EmergentQuests,
    WorldFlags,
    Count
};

/** Authority-only totals for one subject, faction, cell and event tag. */
struct FMythicWorldEventSummary {
    FMythicCellCoord Cell;
    FMythicEntityId Subject;
    FMythicFactionId Faction;
    FGameplayTag EventTag;
    uint32 FirstEventId = 0;
    uint32 LastEventId = 0;
    uint32 Count = 0;
    double LastWorldTime = 0.;
    double TotalSignificance = 0.;
    float LastSignificance = 0.f;
    uint8 VisibilityGroup = 0;
};

struct FMythicWorldRecordPublication;
struct FMythicWorldRecordRestore;
struct FMythicWorldRecordIntake;

/** Epoch changes on restore even if the replacement timeline has the same last event ID. */
struct FMythicCellRecordRead {
    FMythicCellCoord Cell;
    uint64 Epoch = 0;
    uint32 LastEventId = 0;
    uint32 LostToRetention = 0;
    TArray<FMythicWorldEvent> Events;
};

/** Combat supplies these facts with the terminal event. A preview NPC still releases its shop and leadership. */
struct FMythicDeathImpact {
    const FGameplayTag Role;
    const bool bAffectsFaction;
    const bool bResident;

private:
    friend struct FMythicDeathRecord;
    FMythicDeathImpact(FGameplayTag InRole, bool bAffects, bool bLivedInTown)
        : Role(InRole), bAffectsFaction(bAffects), bResident(bLivedInTown) {}
};

/** Transient work carried by the same frame as the event, independent of history retention. */
struct FMythicPopulationCommand {
    enum class EKind : uint8 { Death, Nomination, Transfer, Residents, Departure, ShopClaim, Influence, Favor };
    FMythicEntityId EntityId;
    double Time;
    FMythicFactionId Faction;
    EKind Kind;
    FGameplayTag Role;
    float Score = 0.f;
    int32 SettlementId = INDEX_NONE;
    /** Residents the faction gained, or lost when negative. */
    int32 Residents = 0;
    /** The new residents lived outside the towns before. */
    bool bFromCountry = false;
    /** The dead had a home in a town. */
    bool bResident = false;
    /** The middle of the land where the hold changes. Score says by how much. */
    FMythicCellCoord Cell;
    int32 Reach = 0;
    /** The faction on the other side of a favour or an insult. Score says how much it weighs. */
    FMythicFactionId Other;
};

UCLASS()
class MYTHIC_API UMythicCausalFabric : public UObject {
    GENERATED_BODY()

public:
    void Initialize(int32 InCapacity);

    void PrepareEvent(FMythicWorldEvent &Event, float *OutWitnessRadius, float SignificanceScale = 1.f) const;
    uint32 Submit(FMythicWorldEvent &Event, float *OutWitnessRadius = nullptr, const FMythicDeathImpact *Death = nullptr,
                  float SignificanceScale = 1.f, const FMythicWitnessClaim *Claim = nullptr);
    FMythicWitnessClaim OpenWitnessClaim();

    void BindWorld(UWorld *World);
    FSimpleDelegate OnPausedFrame;
    void BeginSimulationTick(TOptional<double> Due = {});
    double GetSimulationTime() const;

    void CommitWrites();

    TOptional<FMythicWorldEvent> GetEvent(uint32 EventId) const;

    /** Reads committed events oldest first, advances through the last result and returns the count lost to retention. */
    uint32 ReadSince(uint32 &LastEventId, TArray<FMythicWorldEvent> &OutEvents, int32 MaxResults = MAX_int32) const;

    /** All cells read the same commit. Each cursor stops after its last delivered row at the per-cell cap. */
    void ReadCellsSince(TArrayView<FMythicCellRecordRead> Reads, double MinTime, double MaxTime, int32 PerCellLimit) const;

    /** Game-thread readers resume from the world save. Summaries cover only missed rows retained for this reader. */
    uint32 ReadSince(EMythicRecordReader Reader, TArray<FMythicWorldEvent> &OutEvents,
                     TArray<FMythicWorldEventSummary> &OutSummaries, int32 MaxResults = MAX_int32) const;

    void GetCompactedSummaries(TArray<FMythicWorldEventSummary> &OutSummaries) const;

    TArray<FMythicWorldEvent> GetRecentEvents(int32 MaxCount) const;

    void GetRecentPublicEvents(uint16 CategoryMask, float MinSignificance, int32 MaxResults,
                               TArray<FMythicWorldEvent> &OutEvents) const;

    void QueryEventsByTag(const FGameplayTag &Tag, double MinWorldTime, double MaxWorldTime,
                          int32 MaxResults, TArray<FMythicWorldEvent> &OutEvents) const;

    void QueryEventsBySubject(const FMythicEntityId &Subject, double MinWorldTime, double MaxWorldTime,
                              int32 MaxResults, TArray<FMythicWorldEvent> &OutEvents) const;

    void QueryEventsByCell(
        const FMythicCellCoord &Cell,
        double MinWorldTime,
        double MaxWorldTime,
        int32 MaxResults,
        TArray<FMythicWorldEvent> &OutEvents) const;

    void QueryEventsByCategory(
        uint16 CategoryMask,
        double MinWorldTime,
        double MaxWorldTime,
        int32 MaxResults,
        TArray<FMythicWorldEvent> &OutEvents) const;

    uint32 GetTotalEventCount() const;

    int32 GetCapacity() const;

    void QueryEventsByFaction(
        const FMythicFactionId &Faction,
        TArray<FMythicWorldEvent> &OutEvents,
        int32 MaxResults) const;

    /** Visits newest-first within a single pinned snapshot without copying filtered arrays. Return false to stop early. */
    void VisitEventsByTag(const FGameplayTag &Tag, double MinWorldTime, double MaxWorldTime,
                          int32 MaxResults, TFunctionRef<bool(const FMythicWorldEvent &)> Visitor) const;

    void VisitEventsBySubject(const FMythicEntityId &Subject, double MinWorldTime, double MaxWorldTime,
                              int32 MaxResults, TFunctionRef<bool(const FMythicWorldEvent &)> Visitor) const;

    void VisitEventsByCell(const FMythicCellCoord &Cell, double MinWorldTime, double MaxWorldTime,
                           int32 MaxResults, TFunctionRef<bool(const FMythicWorldEvent &)> Visitor) const;

    void VisitEventsByCategory(uint16 CategoryMask, double MinWorldTime, double MaxWorldTime,
                               int32 MaxResults, TFunctionRef<bool(const FMythicWorldEvent &)> Visitor) const;

    void VisitEventsByFaction(const FMythicFactionId &Faction, int32 MaxResults,
                              TFunctionRef<bool(const FMythicWorldEvent &)> Visitor) const;

    static constexpr int32 SaveVersion = 7;
    virtual void Serialize(FArchive &Ar) override;

    using FCheckpoint = TSharedPtr<FMythicWorldRecordRestore>;
    bool CaptureCheckpoint(FCheckpoint &Pending);
    static void SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending);
    void InstallCheckpoint(FCheckpoint &&Pending);

private:
    friend class FMythicWorldSimThread;
    friend class UMythicLivingWorldSubsystem;
    friend class UMythicTownLife;
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicWorldClockFixture;
    friend struct FMythicDeathFixture;
#endif
    void CompactPublishedEvents();
    void QueueTransfer(int32 SettlementId, FMythicFactionId Governor);
    void QueueInfluence(FMythicFactionId Faction, const FMythicCellCoord &Cell, float Influence, int32 Reach);
    void QueueFavor(FMythicFactionId Faction, FMythicFactionId Other, float Points);
    /** Counts residents who joined a faction, or left it when Count is negative. Whoever changes sides stops leading the old one. */
    void QueueResidents(FMythicFactionId Faction, int32 Count, bool bFromCountry, const FMythicEntityId &Id);
    /** Somebody moves away and gives up the shop. */
    void QueueDeparture(const FMythicEntityId &Id);
    /** Somebody of the town with this role takes over a shop that waits for a keeper. */
    void QueueShopClaim(int32 SettlementId, const FMythicEntityId &Id, FGameplayTag Role);
    void NominateLeader(FMythicFactionId Faction, const FMythicEntityId &EntityId, float Score);
    bool HasPendingNomination(const FMythicEntityId &EntityId) const;
    int32 ConsumePopulationCommands(int32 Budget, TFunctionRef<void(TConstArrayView<FMythicPopulationCommand>)> Visit);
    void ReleasePopulationCommands();
    void ResetIntake();
    void FlushIntake();
    void PublishFrame(UWorld *World, ELevelTick TickType, float DeltaSeconds);
    uint32 AppendEvent(const FMythicWorldEvent &Event, const FMythicWitnessClaim *Claim = nullptr);
    UWorld *GetBoundWorld() const;

    TPimplPtr<FMythicWorldRecordIntake> Intake;
    TPimplPtr<FMythicWorldRecordPublication> Publication;
};
