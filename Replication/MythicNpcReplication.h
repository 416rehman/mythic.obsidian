#pragma once

#include "Character/Appearance/MythicAppearanceTypes.h"
#include "Containers/HashTable.h"
#include "HierarchicalHashGrid2D.h"
#include "Mass/MythicNpcFlightPath.h"
#include "Mass/MythicMassRowEvents.h"
#include "MassClientBubbleHandler.h"
#include "MassClientBubbleInfoBase.h"
#include "MassClientBubbleSerializerBase.h"
#include "MassObserverProcessor.h"
#include "MassReplicationProcessor.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/Death/MythicCorpseTypes.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "World/Farming/MythicCropLook.h"
#include "World/LivingWorld/NPCGeneration/MythicKindId.h"
#include "MythicNpcReplication.generated.h"

struct FMythicCombatCapsule;
struct FMythicMassViewer;
class UMythicLivingWorldSubsystem;
struct FMythicNpcView;
struct FMythicWorldSite;
class UMythicNpcReplicationSubsystem;

USTRUCT()
struct FMythicNpcMotion {
    GENERATED_BODY()

    UPROPERTY() FVector_NetQuantize10 Location;
    UPROPERTY() uint16 Yaw = 0;
    UPROPERTY() uint8 Pitch = 0;
    UPROPERTY() uint8 Roll = 0;
    UPROPERTY() uint16 Speed = 0;
    UPROPERTY() bool bEngaged = false;
    UPROPERTY() bool bHasSlot = false;
    UPROPERTY() TOptional<FMythicNpcFlightPath> Flight;

    void Face(const FRotator& Facing);
    bool operator==(const FMythicNpcMotion& Other) const = default;
};

// A burst can reach the viewer before a large membership update. The Fast Array still carries every durable change.
USTRUCT()
struct FMythicNpcPoseUpdate {
    GENERATED_BODY()

    UPROPERTY() FMassNetworkID NetId;
    UPROPERTY() uint32 Generation = 0;
    UPROPERTY() FMythicNpcMotion Motion;
    UPROPERTY() FMythicMassRowEventChannel Events;
};

UENUM()
enum class EMythicMassPresentation : uint8 { Animated, Target, Site, LooseItem, Body };

USTRUCT()
struct FMythicNpcFrame {
    GENERATED_BODY()

    UPROPERTY() FMythicEntityPresentationInstance Instance;
    UPROPERTY() FMythicNpcMotion Motion;
    UPROPERTY() uint32 MotionSequence = 0;
    UPROPERTY() FMythicMassRowEventChannel Events;
    UPROPERTY() FMythicAppearancePublicState Outfit;
    UPROPERTY() FName PublicIdentity;
    UPROPERTY() uint16 AnchorHeight = 0;
    UPROPERTY() uint16 ContactRadius = 0;
    UPROPERTY() uint16 ContactHalfHeight = 0;
    UPROPERTY() uint8 Vitality = MAX_uint8;
    UPROPERTY() EMythicMassPresentation Presentation = EMythicMassPresentation::Animated;
    UPROPERTY() EMythicNpcRig Rig = EMythicNpcRig::Modular;
    UPROPERTY() FVector3f Scale = FVector3f::OneVector;
    UPROPERTY() uint16 Walk = 0;
    UPROPERTY() uint16 Run = 0;
    UPROPERTY() FMythicKindId KindId;
    UPROPERTY() uint8 Coat = 0;
    UPROPERTY() uint8 Phase = 0;
    // The item on the ground, or the one a player put down as a prop. Other sites bring their own meshes.
    UPROPERTY() FName Item;
    // How the lethal hit throws a person's body. Only a fresh death has it.
    UPROPERTY() TOptional<FMythicCorpseMotion> Fall;
    // Nothing is left to take from this body, so it has no prompt.
    UPROPERTY() bool bEmpty = false;
    // On a mount, which has a row of its own.
    UPROPERTY() bool bSeated = false;
    // What grows on this farm plot.
    UPROPERTY() TOptional<FMythicCropLook> Crop;

    FTransform Pose() const;
    bool Intersects(const FMythicMassViewer& Viewer, float Lead) const;
    bool CanDeferStride(const FMythicNpcFrame& Published, const FMythicMassViewer& Viewer, float Lead) const;
    FPrimaryAssetId Cover() const;
    /** False when a viewer who has the other row needs all of this one, and not only what moves and fights. */
    bool HasSameLook(const FMythicNpcFrame& Other) const {
        return Instance == Other.Instance && Presentation == Other.Presentation && bEmpty == Other.bEmpty
            && bSeated == Other.bSeated && Crop == Other.Crop;
    }
    /** False for a body, which is a place to search. */
    bool IsCharacter() const { return Presentation == EMythicMassPresentation::Animated; }
    bool IsBody() const { return Presentation == EMythicMassPresentation::Body; }
    bool IsStationary() const { return !IsCharacter() && !IsBody(); }
    bool IsLooseItem() const { return Presentation == EMythicMassPresentation::LooseItem; }
    bool IsSite() const { return Presentation == EMythicMassPresentation::Site || IsLooseItem() || IsBody(); }
};

USTRUCT()
struct FMythicNpcSnapshot {
    GENERATED_BODY()

    void Publish(const FMythicNpcFrame& Frame, uint32 Sequence, bool bEvents = true, bool bOutfit = true);
    const FMythicNpcFrame& Read() const { return Value; }
    uint64 Publication() const { return Serial; }
#if UE_WITH_IRIS && WITH_DEV_AUTOMATION_TESTS
    static FString QuantizationStats();
    static FString ComparisonStats();
#endif

private:
    UPROPERTY() FMythicNpcFrame Value;
    // Local to the sender. Pose packet sequence numbers can repeat across connections and slot reuse.
    uint64 Serial = 0;
};

USTRUCT()
struct FMythicNpcNetAgent : public FReplicatedAgentBase {
    GENERATED_BODY()
    UPROPERTY() FMythicNpcSnapshot Snapshot;
};

USTRUCT()
struct FMythicNpcNetItem : public FMassFastArrayItemBase {
    GENERATED_BODY()
    using FReplicatedAgentType = FMythicNpcNetAgent;
    FMythicNpcNetItem() = default;
    FMythicNpcNetItem(const FMythicNpcNetAgent& Source, FMassReplicatedAgentHandle Handle)
        : FMassFastArrayItemBase(Handle), Agent(Source) {}

    UPROPERTY() FMythicNpcNetAgent Agent;
    bool bSentMotion = false;
};

class FMythicNpcBubbleHandler final : public TClientBubbleHandlerBase<FMythicNpcNetItem> {
#if UE_REPLICATION_COMPILE_CLIENT_CODE
    void PostReplicatedAdd(TArrayView<int32> Indices, int32 FinalSize) override;
    void PostReplicatedChange(TArrayView<int32> Indices, int32 FinalSize) override;
#endif
};

USTRUCT()
struct FMythicNpcBubbleSerializer : public FMassClientBubbleSerializerBase {
    GENERATED_BODY()

    FMythicNpcBubbleSerializer();
    bool NetDeltaSerialize(FNetDeltaSerializeInfo& Params) {
        return FastArrayDeltaSerialize<FMythicNpcNetItem, FMythicNpcBubbleSerializer>(Items, Params, *this);
    }

    FMythicNpcBubbleHandler Handler;

private:
    UPROPERTY(Transient) TArray<FMythicNpcNetItem> Items;
};

template<> struct TStructOpsTypeTraits<FMythicNpcBubbleSerializer> : TStructOpsTypeTraitsBase2<FMythicNpcBubbleSerializer> {
    enum { WithNetDeltaSerializer = true, WithCopy = false };
};

class FMythicNpcPoseQueue {
public:
    void Update(FMassNetworkID Id, const FMythicNpcFrame& Frame, double Deadline, bool bNewEvents);
    void Remove(FMassNetworkID Id) { Pending.Remove(Id); }
    void TakePacket(int32 Bytes, TArray<FMythicNpcPoseUpdate>& Out);

private:
    struct FEntry {
        FMythicNpcPoseUpdate Pose;
        double Deadline = 0.;
    };
    TMap<FMassNetworkID, FEntry> Pending;
    TArray<FEntry*> Order;
};

UCLASS(Transient, NotPlaceable)
class MYTHIC_API AMythicNpcBubble final : public AMassClientBubbleInfoBase {
    GENERATED_BODY()

public:
    explicit AMythicNpcBubble(const FObjectInitializer& Initializer);
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    FMythicNpcBubbleHandler& Handler() { return Rows.Handler; }
#if UE_REPLICATION_COMPILE_SERVER_CODE
    struct FSendFrame {
        const UMythicNpcReplicationSubsystem* Views = nullptr;
        const FMythicMassViewer* Eye = nullptr;
        const AController* Viewer = nullptr;
        FVector Origin = FVector::ZeroVector;
        uint64 Frame = MAX_uint64;
        double Time = 0.;
        double RangeSq = 0.;
        float Lead = 0.f;
        bool bHasViewer = false;
        bool bUpdateRequested = false;
    };

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    TArray<FMassEntityHandle> ReferenceHandled;
#endif

    const FSendFrame& PrepareSend(UWorld& World);
    void RequestSend();
    void RemoveAgent(FMassReplicatedAgentHandle Handle);
#endif

    uint32 MotionSequence() const { return Sequence; }
    FMythicNpcPoseQueue Poses;

private:
    virtual void BeginPlay() override;
    virtual void EndPlay(EEndPlayReason::Type Reason) override;
    virtual void OnRep_Owner() override;
    void SendPoses(float DeltaSeconds);
    UFUNCTION(Server, Reliable)
    void ServerConfirmBubble();
    UFUNCTION(Client, Unreliable)
    void ClientPoses(uint32 Stamp, const TArray<FMythicNpcPoseUpdate>& Updates);

#if UE_REPLICATION_COMPILE_SERVER_CODE
    FSendFrame SendFrame;
#endif
    FDelegateHandle Dispatch;
    bool bPosesReady = false;
    uint32 Sequence = 1;
    TArray<FMythicNpcPoseUpdate> Batch;
    UPROPERTY(Replicated, Transient) FMythicNpcBubbleSerializer Rows;
};

UCLASS()
class MYTHIC_API UMythicNpcReplicator final : public UMassReplicatorBase {
    GENERATED_BODY()

public:
    virtual void AddRequirements(FMassEntityQuery& Query) override;
    virtual void ProcessClientReplication(FMassExecutionContext& Context, FMassReplicationContext& Replication) override;
};

#if UE_REPLICATION_COMPILE_SERVER_CODE
struct FMythicNpcSelection {
    TArray<FMassEntityHandle> Previous;
    TArray<FMassArchetypeEntityCollection> Sets;
    FMassClientHandle Owner;

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    static SIZE_T IndexBytes(const FHashTable& Seen) {
        // Unreal includes the table itself and counts default buckets before the first allocation.
        if (!Seen.GetIndexSize()) return 0;
        return (SIZE_T(Seen.GetHashSize()) + Seen.GetIndexSize()) * sizeof(uint32);
    }
#endif

    bool Matches(const TArray<FMassEntityHandle>& Candidates) const;
    bool CanRetain(FMassClientHandle Client, const TArray<FMassEntityHandle>& Candidates) const;
    void Rebuild(FMassEntityManager& Manager, TArray<FMassEntityHandle>& Candidates,
        FMassClientHandle Client, FHashTable* Seen = nullptr);
    void Reset();
};
#endif

UCLASS()
class UMythicNpcGatherProcessor final : public UMassReplicationProcessor {
    GENERATED_BODY()

public:
    UMythicNpcGatherProcessor();

private:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;

    FMassEntityQuery Rows;
#if UE_REPLICATION_COMPILE_SERVER_CODE
    TArray<FViewerInfo> Viewers;
    enum class ESelection : uint8 { Fresh, Shared, Retained };

    TArray<FMassEntityHandle> Candidates;
    TArray<FMythicNpcSelection> Selections;
    int32 Current = INDEX_NONE;
    TArray<FSetElementId> Slots;
    TArray<TPair<FMassEntityHandle, FMassReplicatedAgentData>> NewAgents;
    TArray<FMassEntityHandle> Withdrawn;

    ESelection Gather(FMassEntityManager& Manager, const FMassClientReplicationInfo& Client, int32 Slot,
        FMassClientHandle Owner, FHashTable* Seen);
    void Select(FMassExecutionContext& Context, FMassClientReplicationInfo& Client);
    void Send(FMassExecutionContext& Context, FMassClientReplicationInfo& Client, FMassReplicationContext& Replication);
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    FHashTable FirstVisits;
    TArray<TPair<FMassEntityHandle, EMassLOD::Type>> Reference;
    bool ReadReference(FMassExecutionContext& Context, const FMassClientReplicationInfo& Client, FMassClientHandle Handle);
    bool Matches(FMassExecutionContext& Context, const FMassClientReplicationInfo& Client);
#endif
#endif
};

UCLASS()
class UMythicNpcReplicationRemovalObserver final : public UMassObserverProcessor {
    GENERATED_BODY()

public:
    UMythicNpcReplicationRemovalObserver();

private:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;

    FMassEntityQuery Agents;
    TArray<FMassEntityHandle> Removed;
};

struct FMythicNpcView {
    FMythicNpcFrame Frame;
    FTransform MeshOffset;
    /** Part of Mesh Offset that lifts a rider onto the mount. */
    FVector Seat = FVector::ZeroVector;
    FGameplayTag BestiaryPage;
    float GroundAlignment = 0.f;
    FTransform Previous;
    double ReceivedAt = 0.;
    double Interval = 0.;
    double DeathExpires = 0.;
    int32 Slot = INDEX_NONE;
    uint32 VitalityRevision = 1;
    // Set while one player gets this row. Only the server knows it, and the site knows who.
    bool bPrivate = false;

    bool ApplyPose(uint32 Stamp, const FMythicNpcPoseUpdate& Update, double Now);
    bool ApplySnapshot(const FMythicNpcFrame& Update, double Now);
    bool ApplyMotion(uint32 Generation, uint32 Stamp, const FMythicNpcMotion& Motion, double Now);
    /** Moves the dead from where they stood to where they come to rest. */
    void Settle(const FTransform& From, double Now);
    FMythicCombatCapsule ContactAt(double Now) const;
    FTransform Sample(double Now) const;
};

UCLASS()
class MYTHIC_API UMythicNpcReplicationSubsystem final : public UWorldSubsystem {
    GENERATED_BODY()

public:
    virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    struct FGatherStats {
        int64 Batches = 0;
        int64 Reused = 0;
        int64 Verified = 0;
        int64 Different = 0;
        int64 Recipients = 0;
        int64 Offscreen = 0;
        int64 Retained = 0;
        int64 SelectionBytes = 0;
        int64 WorkBytes = 0;
        int64 Raw = 0;
        int64 Duplicates = 0;
        int64 IndexBytes = 0;
    };
    FGatherStats GatherStats;
#endif

    const auto& GetViews() const { return Views; }
    const FMythicNpcView* Find(FMassEntityHandle Entity) const { return Views.Find(Entity); }
    const FMythicNpcView* FindView(const FMythicEntityPresentationInstance& Instance, FMassEntityHandle* Entity = nullptr) const;
    /** Moves a body on this machine to where its fall ended. */
    void MoveBody(const FMythicEntityPresentationInstance& Instance, const FVector& Location);
    TConstArrayView<FMythicEntityPresentationInstance> GetInstances() const { return Instances; }
    FMassEntityHandle Resolve(FMythicEntityPresentationInstance Instance) const;
    void GatherNearby(const FVector& Center, double Radius, TArray<FMassEntityHandle>& Out) const;
    /** Local input only. The authority resolves damage against the live fragments. */
    bool HasVisibleContact(const FVector& Eye, const FVector& Origin, const FVector& Direction, double Length,
        FMythicEntityPresentationInstance* Closest = nullptr) const;
    /** Shows an NPC on a mount, with its feet at Seat in centimeters from the ground, or back on foot. */
    void SetSeat(FMassEntityHandle Entity, const TOptional<FVector>& Seat);
    void BeginFlight(FMassEntityHandle Entity, const FMythicNpcFlightPath& Path, const FTransform& Pose);
    void SetVitality(FMassEntityHandle Entity, float Fraction);
    void SetOutfit(FMassEntityHandle Entity, FMythicAppearancePublicState &&Outfit);
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    uint64 AppliedPoseCount = 0;
#endif
    void ReceivePoses(uint32 Stamp, TConstArrayView<FMythicNpcPoseUpdate> Updates);
    void Receive(FMassEntityHandle Entity, const FMythicNpcFrame& Frame);
    /**
     * The row stands on the ground below the point players aim at.
     * A body takes over the row of the NPC that just died, so viewers never lose sight of it.
     */
    bool PublishSite(FMassEntityHandle Entity, FMythicEntityPresentationInstance Instance, const FMythicWorldSite& Site);
    /** Lets everyone see a row that one player could see. */
    void Reveal(FMassEntityHandle Entity);
    /** Tells viewers that nothing is left to take from a body. */
    void MarkEmpty(FMassEntityHandle Entity);
    /** Changes what grows on a farm plot. */
    void ShowCrop(FMassEntityHandle Entity, const TOptional<FMythicCropLook>& Crop);
    /** The public look of an NPC. False when its kind or outfit cannot be shown. */
    bool DescribeNpc(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity, FMythicNpcView& View) const;
    /** False when the row is private to somebody else. */
    bool IsFor(const FMythicNpcView& View, const AController* Viewer) const;
    /** False for a private row of someone who plays on another machine. */
    bool IsForLocalPlayers(const FMythicNpcView& View) const;
    void Publish(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity);
    static void ConfigureMotion(FMassEntityQuery& Query);
    void Update(FMassEntityQuery& Query, FMassExecutionContext& Context);
#if WITH_DEV_AUTOMATION_TESTS
    void Update(FMassEntityManager& Manager);
#endif
    bool Record(FMassEntityHandle Entity, EMythicMassRowEventKind Kind, uint8 Variant, float Duration);
    bool Lingers(FMassEntityHandle Entity) const;
    void Forget(TConstArrayView<FMassEntityHandle> Entities);

private:
    void MoveInGrid(FMassEntityHandle Entity, const FVector& From, const FVector& To);
    TOptional<THierarchicalHashGrid2D<1, 4, FMassEntityHandle>> LocalGrid;
    void Index(FMassEntityHandle Entity, FMythicNpcView& View);
    void ShowItem(FMassEntityHandle Entity, const FMythicNpcView& View);
    void Withdraw(FMassEntityHandle Entity);
    void ShowFall(const FMythicNpcFrame& Frame) const;
    /** Hands the rows clients already have from one entity to another. */
    void MoveAgents(FMassEntityHandle From, FMassEntityHandle To);
    TMap<FMythicEntityPresentationInstance, FMassEntityHandle> ByInstance;
    TArray<FMythicEntityPresentationInstance> Instances;
    // Placement sites use the same public table without a motion fragment.
    TBitArray<> MotionSlots;
    TBitArray<> Missing;
    TMap<FMassEntityHandle, FMythicNpcView> Views;
    TArray<FMassEntityHandle> Expired;
    TSet<FMassEntityHandle> Retired;
    uint32 NextSequence = 1;
};
