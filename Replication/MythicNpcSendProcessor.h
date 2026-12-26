#pragma once

#include "MassLODCalculator.h"
#include "MassProcessor.h"
#include "MassReplicationFragments.h"
#include "Tasks/Task.h"
#include "MythicNpcSendProcessor.generated.h"

class AMythicNpcBubble;
class APlayerController;
class UMassLODSubsystem;
class UMythicNpcReplicationSubsystem;
struct FMassClientReplicationInfo;
struct FMassReplicatedAgentData;
struct FMythicMassViewer;
struct FMythicNpcView;

#if UE_REPLICATION_COMPILE_SERVER_CODE
/** The detail one connection gets at each distance, after the limits on how many rows it can have at each level. */
class FMythicNpcDetail final : public TMassLODCalculator<FReplicationLODLogic> {
public:
    void Begin(const FMassReplicationParameters& InSettings);
    EMassLOD::Type Read(EMassLOD::Type Prior, float DistanceSquared) const;
    void Count(EMassLOD::Type Prior, float DistanceSquared);
    /** Brings the distances in where a level has too many rows. Call when every row is counted, before the last Read. */
    void ApplyLimits();
    float Interval(EMassLOD::Type Level) const { return Settings->UpdateInterval[Level]; }

private:
    const FMassReplicationParameters* Settings = nullptr;
};

/**
 * What one connection gets. It remembers for every row until when nothing has to be sent, so it looks closely only at rows
 * that changed or are due.
 */
struct FMythicNpcRecipient {
    void Begin(const UWorld& World, const UMassLODSubsystem& Cameras, const UMythicNpcReplicationSubsystem& Views,
        FMassClientReplicationInfo& InClient, AMythicNpcBubble& InBubble);
    /** Reads the shared rows and writes only what belongs to this connection, so all connections can run at once. */
    void Choose(const UMythicNpcReplicationSubsystem& Views);
    /** Chooses again for rows that changed since. */
    void Revisit(const UMythicNpcReplicationSubsystem& Views, TConstArrayView<int32> Slots);
    /** Unreal's row tables can only change on the game thread. */
    void Apply(const FMassEntityManager& Manager, const UMythicNpcReplicationSubsystem& Views);

private:
    struct FRow {
        FMassEntityHandle Entity;
        const FMythicNpcView* View = nullptr;
        // Points into the client's table, which keeps its shape until Apply.
        FMassReplicatedAgentData* Sent = nullptr;
        EMassLOD::Type Level = EMassLOD::Off;
        bool bFast = false;
    };
    /** The last close look at the row in one slot. It holds while nothing in it changes, up to its time. */
    struct FGlance {
        FMassEntityHandle Entity;
        uint32 Revision = 0;
        EMassLOD::Type Level = EMassLOD::Off;
        bool bFast = false;
        bool bStreams = false;
        double Until = 0.;
    };

    float FindDistanceSquared(const FVector& Location) const;
    FGlance& Recall(int32 Slot, FMassEntityHandle Entity);
    void Look(const UMythicNpcReplicationSubsystem& Views, int32 Slot, float DistanceSquared);
    /** Both return when the row has to be looked at again if nothing happens before. */
    double Decide(const FRow& Row);
    double Refresh(const FRow& Row);
    /** Finds a row that was put aside. False when it is gone. */
    bool Renew(FRow& Row, const UMythicNpcReplicationSubsystem& Views) const;

    FMassClientReplicationInfo* Client = nullptr;
    TWeakObjectPtr<AMythicNpcBubble> Bubble;
    const APlayerController* Viewer = nullptr;
    const FMythicMassViewer* Eye = nullptr;
    TOptional<FVector> Origin;
    double Time = 0.;
    double FastRangeSquared = 0.;
    float Lead = 0.f;
    float DeferSeconds = 0.f;

    // One for each slot. A slot that went to another row holds the wrong entity, and is looked at afresh.
    TArray<FGlance> Glances;
    TArray<float> DistancesSquared;
    TArray<FViewerInfo> Cameras;
    TArray<FMythicNpcDetail> Details;
    TArray<FRow> Private;
    TArray<FRow> Added;
    TArray<FMassEntityHandle> Changed;
    TArray<FMassEntityHandle> Removed;
};

/** What every connection gets. While other threads choose, the public rows have to stay as they are. */
struct FMythicNpcSending {
    ~FMythicNpcSending() { Wait(); }
    void Choose(const UMythicNpcReplicationSubsystem& Views);
    void Wait() const;
    /** Sends what was chosen, and whatever changed since. */
    void Apply(const FMassEntityManager& Manager, const UMythicNpcReplicationSubsystem& Views);

    TArray<FMythicNpcRecipient> Recipients;

private:
    TArray<UE::Tasks::FTask> Choices;
    // The latest one when the choice began.
    uint32 Revision = 0;
    // The slots of rows with a later one.
    TArray<int32> Changed;
};
#endif

/**
 * Starts choosing what every connection gets of the NPCs, bodies, items and props around its cameras. Other threads do it while
 * the game thread goes on with the frame.
 */
UCLASS()
class UMythicNpcChooseProcessor final : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicNpcChooseProcessor();

private:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;
};

/** Sends what was chosen, and whatever changed since. */
UCLASS()
class UMythicNpcSendProcessor final : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicNpcSendProcessor();

private:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;
};
