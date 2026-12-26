#pragma once

#include "Character/Appearance/MythicAppearanceTypes.h"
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
#include <atomic>
#include "MythicNpcReplication.generated.h"

struct FMythicCombatCapsule;
struct FMythicMassViewer;
class UMythicLivingWorldSubsystem;
struct FMythicNpcView;
struct FMythicWorldSite;
class UMythicNpcReplicationSubsystem;
struct FMythicNpcSending;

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
    void RemoveAgent(FMassReplicatedAgentHandle Handle);
#endif

    /** False until the client has this bubble, because a pose can arrive before it. */
    bool ArePosesReady() const { return bPosesReady; }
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

    FDelegateHandle Dispatch;
    bool bPosesReady = false;
    uint32 Sequence = 1;
    TArray<FMythicNpcPoseUpdate> Batch;
    UPROPERTY(Replicated, Transient) FMythicNpcBubbleSerializer Rows;
};

/** Marks the rows of the NPC table in a Mass template. UMythicNpcSendProcessor sends them. */
UCLASS()
class MYTHIC_API UMythicNpcReplicator final : public UMassReplicatorBase {
    GENERATED_BODY()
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

/** What a pose is made from on the server. While it stays the same, so does the pose. */
struct FMythicNpcStride {
    FVector Location = FVector::ZeroVector;
    FQuat Rotation = FQuat::Identity;
    FVector Velocity = FVector::ZeroVector;
    FVector3f Ground = FVector3f::UpVector;
    bool bEngaged = false;
    bool bAirborne = false;

    bool operator==(const FMythicNpcStride& Other) const = default;
};

/**
 * The part of a row that is read for everybody at once, such as by every connection in every update. It is small, so checking a thousand rows that have nothing
 * new costs little on any processor.
 */
struct FMythicNpcBrief {
    FVector Location = FVector::ZeroVector;
    FMassEntityHandle Entity;
    /** Changes with everything except the stride. No two rows ever share one. */
    uint32 Revision = 0;
    /** The same as in the view. */
    int32 Detail = INDEX_NONE;
    bool bPrivate = false;
    bool bCharacter = false;
    bool bMoves = false;
    /** True for an NPC that jumps or strikes, which everybody nearby has to see at the full rate. */
    bool bUrgent = false;
};

struct FMythicNpcView {
    FMythicNpcFrame Frame;
    /** Unset until the server has read the first pose, and after the mesh moved against the body. */
    TOptional<FMythicNpcStride> Stride;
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
    // Where the distances and rates of its Mass template are in the subsystem's list. Without one it is never sent.
    int32 Detail = INDEX_NONE;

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
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;

    const auto& GetViews() const { return Views; }
    /** The distances, limits and rates of every Mass template that has rows. Views name them by index. */
    TConstArrayView<const FMassReplicationParameters*> GetDetails() const { return Details; }
    /** One for each public row, in the order of their slots. Only the server keeps them current. */
    TConstArrayView<FMythicNpcBrief> GetBriefs() const { return Briefs; }
    /** The last one a row got. */
    uint32 GetRevision() const { return LastRevision.load(std::memory_order_relaxed); }
#if UE_REPLICATION_COMPILE_SERVER_CODE
    FMythicNpcSending& GetSending();
#endif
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
    enum class ESlotState : uint8 { Missing, Present, Moved, Expired };
    struct FGridMove {
        FVector From;
        FVector To;
    };

    /** Finds a row to change it. */
    FMythicNpcView* Open(FMassEntityHandle Entity);
    /** Other threads read the rows while they choose what connections get. Whatever changes a row waits for them first. */
    void WaitForReaders() const;
    void MoveInGrid(FMassEntityHandle Entity, const FVector& From, const FVector& To);
    int32 FindDetail(FMassEntityHandle Entity);
    TOptional<THierarchicalHashGrid2D<1, 4, FMassEntityHandle>> LocalGrid;
    void Index(FMassEntityHandle Entity, FMythicNpcView& View);
    /** Tells every connection to look at the row again. Whatever changes more than the stride has to end with it. */
    void Touch(FMassEntityHandle Entity, const FMythicNpcView& View);
    void ShowItem(FMassEntityHandle Entity, const FMythicNpcView& View);
    void Withdraw(FMassEntityHandle Entity);
    void ShowFall(const FMythicNpcFrame& Frame) const;
    /** Hands the rows clients already have from one entity to another. */
    void MoveAgents(FMassEntityHandle From, FMassEntityHandle To);
    TMap<FMythicEntityPresentationInstance, FMassEntityHandle> ByInstance;
    TArray<FMythicEntityPresentationInstance> Instances;
    // Placement sites use the same public table without a motion fragment.
    TBitArray<> MotionSlots;
    // One entry for each slot, so threads that update different rows never write to the same one.
    TArray<ESlotState> SlotStates;
    TArray<FGridMove> GridMoves;
    TMap<FMassEntityHandle, FMythicNpcView> Views;
    TArray<FMythicNpcBrief> Briefs;
    // Threads that update different rows take their numbers from here.
    std::atomic<uint32> LastRevision = 0;
    TArray<const FMassReplicationParameters*> Details;
    TArray<FMassEntityHandle> Expired;
    // Stays empty on a client.
    TSharedPtr<FMythicNpcSending> Sending;
    uint32 NextSequence = 1;
};
