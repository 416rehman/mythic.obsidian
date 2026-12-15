#pragma once

#include "Character/Appearance/MythicAppearanceTypes.h"
#include "MassEntityQuery.h"
#include "Mass/MythicMassGroundPose.h"
#include "Mass/MythicMassPalette.h"
#include "Mass/MythicMassRowEvents.h"
#include "MassProcessor.h"
#include "MassRepresentationTypes.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "MythicMassHumanoids.generated.h"

class AMythicNPCCharacter;
class UAnimSequence;
class UBlendSpace;
class UAnimSequenceTransformProviderData;
class UMaterialInstanceDynamic;
class UMythicAppearanceRenderer;
class UMythicAppearanceCatalog;
struct FStreamableHandle;
struct FMythicAppearancePart;
struct FMythicNpcView;
struct FMythicMassHumanoidSample;

USTRUCT(BlueprintType)
struct FMythicMassHumanoidStats {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly, Category="Mass") int32 Instances = 0;
    UPROPERTY(BlueprintReadOnly, Category="Mass") int32 PartInstances = 0;
    UPROPERTY(BlueprintReadOnly, Category="Mass") int32 ReplacedBodies = 0;
    UPROPERTY(BlueprintReadOnly, Category="Mass") int32 MaterialBatches = 0;
    UPROPERTY(BlueprintReadOnly, Category="Mass") int32 ActiveMaterialBatches = 0;
    UPROPERTY(BlueprintReadOnly, Category="Mass") int32 ReadyPartTracks = 0;
    UPROPERTY(BlueprintReadOnly, Category="Mass") int32 Moving = 0;
    UPROPERTY(BlueprintReadOnly, Category="Mass") int32 Bracing = 0;
    UPROPERTY(BlueprintReadOnly, Category="Mass") int32 ActiveRowEvents = 0;
};

// Mass copies this payload directly into the instance custom data stream.
struct FMythicMassPaletteData {
    float Values[MythicMassPalette::NumFloats];
    explicit FMythicMassPaletteData(TConstArrayView<float> Encoded) {
        check(Encoded.Num() == MythicMassPalette::NumFloats);
        FMemory::Memcpy(Values, Encoded.GetData(), sizeof(Values));
    }
};
static_assert(sizeof(FMythicMassPaletteData) == MythicMassPalette::NumFloats * sizeof(float));

USTRUCT()
struct FMythicMassPresentationMotion : public FMassFragment {
    GENERATED_BODY()
    FTransform LastTransform;
    FMassEntityHandle Agent;
    FTransform NetworkTransform;
    float NetworkSpeed = 0.f;
    float RestingTimeLeft = 0.f;
    float LastBraceServerTime = -1.f;
    float ConsumedBraceServerTime = -1.f;
    FMythicMassRowEventChannel ReplicatedRowEvents;
    FMythicMassRowEventPlaybackState RowEventPlayback;
    uint32 ActiveBaseEventSequence = 0;
    uint8 ActiveManualLayerMask = 0;
    bool bWasRowEventBaseOverride = false;
    float Phase = 0.f;
    float PreviousSpeed = 0.f;
    float BraceTime = 1.f;
    FMythicMassGroundPose EntryPose;
    FMythicMassGroundPose ReturnFromPose;
    float HandoffTime = 1.f;
    float HandoffOffsetZ = 0.f;
    float LastDrawOffsetZ = 0.f;
    float ReturnFromZ = 0.f;
    double NextPoseCheck = 0.;
    uint32 ReturnRevision = 0;
    bool bReturnSeeded = false;
    bool bReturnAligned = false;
    bool bReturnDrawMatched = false;
    bool bEntryOffsetCaptured = false;
    bool bWasFalling = false;
};
template<> struct TMassFragmentTraits<FMythicMassPresentationMotion> {
    enum { AuthorAcceptsItsNotTriviallyCopyable = true };
};

USTRUCT()
struct FMythicMassHumanoidVisual : public FMassFragment {
    GENERATED_BODY()
    FMythicEntityPresentationInstance Instance;
    FMythicEntityPresentationInstance BodyInstance;
    TWeakObjectPtr<AMythicNPCCharacter> Body;
    TWeakObjectPtr<UMythicAppearanceRenderer> Renderer;
    TArray<FSkinnedMeshInstanceVisualizationDescHandle, TInlineAllocator<8>> Meshes;
    TArray<FMythicMassPaletteData> Palettes;
    TWeakObjectPtr<UAnimSequence> Idle;
    TWeakObjectPtr<UBlendSpace> Gait;
    FGuid OutfitIncarnation;
    uint32 MotionEpoch = 0;
    double ReturnStart = -1.;
    int32 Revision = 0;
    bool bEmbodied = false;
    bool bReplacedParts = false;
    bool bTracksReady = false;
    bool bPaletteSubmitted = false;
};
template<> struct TMassFragmentTraits<FMythicMassHumanoidVisual> {
    enum { AuthorAcceptsItsNotTriviallyCopyable = true };
};

UCLASS()
class UMythicMassHumanoidSubsystem : public UWorldSubsystem {
    GENERATED_BODY()
public:
    virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void OnWorldEndPlay(UWorld& World) override;
    bool IsDrawn(const FMythicEntityPresentationInstance& Instance) const {
        return Visible.Contains(Instance) || Stationary.Contains(Instance);
    }
    FMassEntityHandle FindVisual(const FMythicEntityPresentationInstance& Instance) const { return Visible.FindRef(Instance); }
    void OnBodyAppearanceReady(AMythicNPCCharacter& Body, UMythicAppearanceRenderer& Renderer);
    void QueueReplicatedBrace(const FMythicMassHumanoidSample& Sample);
    void QueueReplicatedRowEvents(const FMythicMassHumanoidSample& Sample);
    UFUNCTION(BlueprintPure, Category="LivingWorld|Mass")
    FMythicMassHumanoidStats GetPresentationStats() const { return Stats; }
private:
    friend class UMythicMassHumanoidProcessor;
    friend class FMythicReplicatedContactTest;
    friend class FMythicRowEventDeliveryTest;
    struct FPendingBrace {
        FGuid OutfitIncarnation;
        uint32 MotionEpoch;
        float ServerTime;
    };
    struct FPendingRowEvents {
        FGuid OutfitIncarnation;
        uint32 MotionEpoch;
        FMythicMassRowEventChannel Channel;
    };
    struct FCandidate {
        FMythicEntityPresentationInstance Instance;
        AMythicNPCCharacter* Body = nullptr;
        UMythicAppearanceRenderer* Renderer = nullptr;
        const FMythicAppearancePublicState* Outfit = nullptr;
        FTransform Transform;
        double Distance = 0.;
        const FMythicMassHumanoidSample* Sample = nullptr;
        const FMythicNpcView* Live = nullptr;
        FMassEntityHandle Agent;
        bool IsEngaged() const;
    };
    struct FStationaryResource {
        TSharedPtr<FStreamableHandle> Load;
        FStaticMeshInstanceVisualizationDescHandle Mesh;
    };
    struct FStationaryInstance {
        FMassEntityHandle Agent;
        FStaticMeshInstanceVisualizationDescHandle Mesh;
    };
    TMap<FName, FStationaryResource> StationaryResources;
    TMap<FMythicEntityPresentationInstance, FStationaryInstance> Stationary;
    bool ShowStationary(const FCandidate& Candidate, int32& Loads, int32& Batches);
    void WithdrawStationary();

    TMap<FMythicEntityPresentationInstance, FCandidate> Candidates;
    TMap<FMythicEntityPresentationInstance, const FMythicMassHumanoidSample*> Replacements;
    TArray<FCandidate*> Sorted;
    TArray<float> EncodedPalette;
    TSet<FMythicEntityPresentationInstance> Keep;
    struct FPartResource {
        FSkinnedMeshInstanceVisualizationDescHandle Mesh;
        TWeakObjectPtr<UAnimSequenceTransformProviderData> Provider;
        TMap<FName, uint16> SlotMasks;
        TArray<TStrongObjectPtr<UMaterialInstanceDynamic>> Materials;
        TSharedPtr<FStreamableHandle> Load;
        double RetryAfter = 0;
    };
    const FPartResource* ResolvePart(const UMythicAppearanceCatalog& Catalog, const FMythicAppearancePart& Definition,
        int32& LoadBudget, int32& BatchBudget);
    void Refresh(float DeltaSeconds);
    void FinishWithdrawals(UWorld* World, ELevelTick TickType, float DeltaSeconds);
    void OnRegistered(const FMythicEntityPresentationInstance& Instance, UMythicEntityPresentationComponent* Component);
    void OnUnregistered(const FMythicEntityPresentationInstance& Instance, UMythicEntityPresentationComponent* Component);
    TMap<FMythicEntityPresentationInstance, TWeakObjectPtr<AMythicNPCCharacter>> Bodies;
    TMap<FMythicEntityPresentationInstance, FMassEntityHandle> Visible;
    TMap<FMythicEntityPresentationInstance, FPendingBrace> PendingBraces;
    TMap<FMythicEntityPresentationInstance, FPendingRowEvents> PendingRowEvents;
    TMap<FMassEntityHandle, TArray<FSkinnedMeshInstanceVisualizationDescHandle, TInlineAllocator<8>>> PendingWithdrawals;
    TMap<FName, FPartResource> Parts;
    FMythicMassHumanoidStats Stats;
    double NextRefreshTime = 0.;
    int32 CandidateCursor = 0;
};

UCLASS()
class UMythicMassHumanoidProcessor : public UMassProcessor {
    GENERATED_BODY()
public:
    UMythicMassHumanoidProcessor();
protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
    virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
private:
    FMassEntityQuery Query;
};
