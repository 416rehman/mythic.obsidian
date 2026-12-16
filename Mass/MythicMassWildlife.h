#pragma once

#include "CoreMinimal.h"
#include "MassEntityQuery.h"
#include "Mass/MythicMassRowEvents.h"
#include "MassProcessor.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "MythicMassWildlife.generated.h"

struct FStreamableHandle;

struct FMythicNpcMeshClips {
    FSkinnedMeshInstanceVisualizationDescHandle Mesh;
    float IdleLength = 0.f;
    float WalkInput = 0.f;
    float RunInput = 0.f;
    float WalkLength = 0.f;
    float RunLength = 0.f;
};

USTRUCT()
struct FMythicMassAnimalVisual : public FMassFragment {
    GENERATED_BODY()
    FMythicNpcMeshClips Clips;
    FMythicEntityPresentationInstance Instance;
    FMassEntityHandle Agent;
    FTransform LastTransform;
    FMythicMassRowEventPlaybackState RowEventPlayback;
    uint32 ActiveBaseEventSequence = 0;
    bool bWasRowEventBaseOverride = false;
    uint8 Kind = 0;
    uint8 Coat = 0;
    float Phase = 0.f;
    float WalkWeight = 0.f;
    float RunWeight = 0.f;
    bool bSubmitted = false;
    bool bNativeVisible = false;
};
template<> struct TMassFragmentTraits<FMythicMassAnimalVisual> {
    enum { AuthorAcceptsItsNotTriviallyCopyable = true };
};

UCLASS()
class UMythicMassWildlifeSubsystem : public UWorldSubsystem {
    GENERATED_BODY()
public:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
    virtual void OnWorldBeginPlay(UWorld& InWorld) override;
    virtual void OnWorldEndPlay(UWorld& InWorld) override;
    virtual void Deinitialize() override;
    UFUNCTION(BlueprintPure, Category="LivingWorld|Mass")
    int32 GetSubmittedCount() const { return SubmittedCount; }
    void BeginRide(FMythicEntityPresentationInstance Instance, const AActor& Seat) { Riding.Add(Instance, &Seat); }
    void EndRide(FMythicEntityPresentationInstance Instance, const AActor& Seat);
    bool IsRidden(FMythicEntityPresentationInstance Instance) const { return Riding.Contains(Instance); }
    bool IsDrawn(const FMythicEntityPresentationInstance& Instance) const { return Visible.Contains(Instance); }
private:
    friend class UMythicMassWildlifeProcessor;
    friend class FMythicWildlifeAdmissionTest;
    friend struct FMythicHordeProbe;
    TSet<FMythicEntityPresentationInstance> Keep;
    int32 SubmittedCount = 0;
    double CurrentServerTime() const;
    void RefreshLocal(float DeltaSeconds);
    void RefreshPresentation();
    void WithdrawNative(FMassEntityHandle Entity, FMythicMassAnimalVisual& Visual);
    void WithdrawNative(FMassEntityHandle Entity, FMythicMassAnimalVisual& Visual, FMassInstancedSkinnedMeshInfo* Info);
    void FinishWithdrawals(UWorld* World, ELevelTick TickType, float DeltaSeconds);
    struct FProviderLoad {
        TSharedPtr<FStreamableHandle> Handle;
        double RetryAfter = 0;
        void Request(double Now, bool bLoaded, int32& Remaining, TFunctionRef<TSharedPtr<FStreamableHandle>()> Start);
    };
    const FMythicNpcMeshClips* ResolveMesh(uint8 Species, uint8 Coat, int32& RemainingLoads);
    TMap<FMythicEntityPresentationInstance, FMassEntityHandle> Visible;
    TMap<FMythicEntityPresentationInstance, TWeakObjectPtr<const AActor>> Riding;
    TMap<uint16, FMythicNpcMeshClips> Meshes;
    TMap<FSoftObjectPath, FProviderLoad> Loads;
    TMap<FMassEntityHandle, FSkinnedMeshInstanceVisualizationDescHandle> PendingWithdrawals;
    double NextLocalRefresh = 0.;
};

UCLASS()
class UMythicMassWildlifeProcessor : public UMassProcessor {
    GENERATED_BODY()
public:
    UMythicMassWildlifeProcessor();
protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
    virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
private:
    FMassEntityQuery Query;
};
