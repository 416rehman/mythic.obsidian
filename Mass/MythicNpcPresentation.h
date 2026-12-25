#pragma once

#include "Mass/MythicMassPalette.h"
#include "Mass/MythicMassRowEvents.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "MassRepresentationTypes.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "World/LivingWorld/NPCGeneration/MythicKindId.h"
#include "MythicNpcPresentation.generated.h"

class UAnimSequenceTransformProviderData;
class UMaterialInstanceDynamic;
class UMythicAppearanceCatalog;
class UMythicPopulationSettings;
struct FMythicMassViewer;
struct FStreamableHandle;
struct FMythicAppearancePart;
struct FMythicNpcFrame;
struct FMythicNpcView;

struct FMythicNpcPresentationStats {
    int32 Instances = 0;
    int32 Ready = 0;
    int32 OutsideView = 0;
    int32 PartInstances = 0;
    int32 PaletteInstances = 0;
    int32 MaterialBatches = 0;
    int32 ActiveMaterialBatches = 0;
    int32 ReadyPartTracks = 0;
    int32 Moving = 0;
    int32 ActiveRowEvents = 0;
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

struct FMythicNpcGait {
    /** Clips in the animation provider. */
    int32 Sequences = 0;
    float IdleLength = 0.f;
    float WalkInput = 0.f;
    float RunInput = 0.f;
    float WalkLength = 0.f;
    float RunLength = 0.f;
    int32 Layer = INDEX_NONE;
    /** The additive layer that fits every clip to one person: leg length and arms held clear of the body. */
    int32 BodyLayer = INDEX_NONE;
    /** Each clip starts with full legs at rest and ends with the arms out. */
    int32 LongLegsSequence = INDEX_NONE;
    int32 ShortLegsSequence = INDEX_NONE;
    float BodyLength = 0.f;

    bool SharesLayers(const FMythicNpcGait& Other) const {
        return Layer == Other.Layer && BodyLayer == Other.BodyLayer
            && LongLegsSequence == Other.LongLegsSequence && ShortLegsSequence == Other.ShortLegsSequence;
    }
};

USTRUCT()
struct FMythicMassPresentationMotion : public FMassFragment {
    GENERATED_BODY()
    FTransform LastTransform;
    FMythicMassRowEventPlaybackState RowEventPlayback;
    uint32 ActiveBaseEventSequence = 0;
    float Phase = 0.f;
    float WalkWeight = 0.f;
    float RunWeight = 0.f;
    /** Weight of the arms-out pose. Unset until the body is drawn. */
    TOptional<float> ArmWeight;
};
template<> struct TMassFragmentTraits<FMythicMassPresentationMotion> {
    enum { AuthorAcceptsItsNotTriviallyCopyable = true };
};

using FMythicNpcMeshes = TArray<FSkinnedMeshInstanceVisualizationDescHandle, TInlineAllocator<8>>;

USTRUCT()
struct FMythicNpcVisual : public FMassFragment {
    GENERATED_BODY()
    FMythicEntityPresentationInstance Instance;
    FMassEntityHandle Agent;
    FMythicNpcMeshes Meshes;
    TArray<FMythicMassPaletteData> Palettes;
    FMythicNpcGait Gait;
    FGuid OutfitIncarnation;
    FMythicArmWeights ArmClearance;
    int32 Revision = 0;
    FMythicKindId Kind;
    uint8 Coat = 0;
    EMythicNpcRig Rig = EMythicNpcRig::Modular;
    bool bSubmitted = false;
    bool bNativeVisible = false;

    bool NeedsTracks(TConstArrayView<FMythicMassViewer> Viewers, const FMythicNpcFrame& Frame,
        const UMythicPopulationSettings& Settings) const;
    bool Matches(const FMythicNpcFrame& Frame) const;
};
template<> struct TMassFragmentTraits<FMythicNpcVisual> {
    enum { AuthorAcceptsItsNotTriviallyCopyable = true };
};

UCLASS()
class UMythicNpcPresentationSubsystem final : public UWorldSubsystem {
    GENERATED_BODY()
public:
    virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void OnWorldEndPlay(UWorld& World) override;
    virtual void Deinitialize() override;
    FMassEntityHandle FindVisual(const FMythicEntityPresentationInstance& Instance) const { return Visible.FindRef(Instance); }
    bool IsDrawn(const FMythicEntityPresentationInstance& Instance) const;
    const FMythicNpcPresentationStats& GetPresentationStats() const { return Stats; }
    void BeginRide(FMythicEntityPresentationInstance Instance, const AActor& Seat);
    void Hide(const FMythicEntityPresentationInstance& Instance);
    void EndRide(FMythicEntityPresentationInstance Instance, const AActor& Seat);
    bool IsRidden(FMythicEntityPresentationInstance Instance) const { return Riding.Contains(Instance); }

private:
    friend class UMythicNpcPresentationProcessor;
    friend class FMythicNpcVisualAdmissionTest;
    friend class FMythicAimAtBodyTest;

    struct FCandidate {
        FMassEntityHandle Agent;
        const FMythicNpcView* View;
        double DistanceSquared;

        bool operator<(const FCandidate& Other) const;
    };

    struct FMeshResource {
        FSkinnedMeshInstanceVisualizationDescHandle Mesh;
        FMythicNpcGait Gait;
    };
    struct FAssetLoad {
        TSharedPtr<FStreamableHandle> Handle;
        double RetryAfter = 0.;

        bool IsPending() const;
        void Request(double Now, int32& Remaining, TConstArrayView<FSoftObjectPath> Paths);
    };
    struct FPartResource : FMeshResource {
        TWeakObjectPtr<UAnimSequenceTransformProviderData> Provider;
        TMap<FName, uint16> SlotMasks;
        TArray<TStrongObjectPtr<UMaterialInstanceDynamic>> Materials;
        FAssetLoad Load;
    };
    struct FStationaryResource {
        FAssetLoad Load;
        FStaticMeshInstanceVisualizationDescHandle Mesh;
    };
    struct FStationaryInstance {
        FMassEntityHandle Agent;
        FStaticMeshInstanceVisualizationDescHandle Mesh;
        /** The asset that names the mesh. */
        FSoftObjectPath Source;
    };
    struct FStreamBudget {
        int32 Loads;
        int32 Batches;
    };

    const FMeshResource* ResolveMesh(FMythicKindId Kind, uint8 Coat, FStreamBudget& Budget);
    const FPartResource* ResolvePart(const UMythicAppearanceCatalog& Catalog, const FMythicAppearancePart& Definition,
        FStreamBudget& Budget);
    bool ResolveAppearance(const FMythicNpcFrame& Frame, FMythicNpcVisual& Visual, FStreamBudget& Budget);
    bool ShowStationary(const FCandidate& Candidate, FStreamBudget& Budget);
    /** The mesh of the crop that grows there, or the identity that carries one. */
    static FSoftObjectPath FindStationarySource(const FMythicNpcFrame& Frame);
    void WithdrawStationary();
    void Withdraw(FMassInstancedSkinnedMeshInfoArrayView& Infos, FMassEntityHandle Entity, FMythicNpcVisual& Visual);
    void FinishWithdrawals(UWorld* World, ELevelTick TickType, float DeltaSeconds);
    void Refresh(float DeltaSeconds);

    TMap<FMythicEntityPresentationInstance, FMassEntityHandle> Visible;
    TMap<FMythicEntityPresentationInstance, TWeakObjectPtr<const AActor>> Riding;
    TMap<FMythicEntityPresentationInstance, FStationaryInstance> Stationary;
    TMap<FSoftObjectPath, FStationaryResource> StationaryResources;
    TMap<FMassEntityHandle, FMythicNpcMeshes> PendingWithdrawals;
    TMap<FName, FPartResource> Parts;
    TMap<TPair<FMythicKindId, uint8>, FMeshResource> Meshes;
    TMap<FSoftObjectPath, FAssetLoad> Loads;
    TSet<FMythicEntityPresentationInstance> Keep;
    TArray<FCandidate> Pending;
    TArray<float> EncodedPalette;
    FMythicNpcPresentationStats Stats;
    double NextRefreshTime = 0.;
};

UCLASS()
class UMythicNpcPresentationProcessor : public UMassProcessor {
    GENERATED_BODY()
public:
    UMythicNpcPresentationProcessor();
protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
    virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
private:
    FMassEntityQuery Query;
};
