#pragma once

#include "Character/Appearance/MythicAppearanceTypes.h"
#include "Engine/DeveloperSettings.h"
#include "MassEntityQuery.h"
#include "Mass/MythicMassGroundPose.h"
#include "MassProcessor.h"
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
class UMaterialInterface;
class UMythicAppearanceRenderer;
class UMythicAppearanceCatalog;
class USkeletalMesh;
struct FStreamableHandle;
struct FMythicAppearancePart;
struct FMythicMassHumanoidSample;

UCLASS(Config=Mass, DefaultConfig, meta=(DisplayName="LivingWorld Mass Humanoids"))
class UMythicMassHumanoidSettings : public UDeveloperSettings {
    GENERATED_BODY()
public:
    UPROPERTY(Config, EditAnywhere, Category="Animation")
    TMap<TSoftObjectPtr<USkeletalMesh>, TSoftObjectPtr<UAnimSequenceTransformProviderData>> PartProviders;
    UPROPERTY(Config, EditAnywhere, Category="Appearance")
    TMap<TSoftObjectPtr<UMaterialInterface>, TSoftObjectPtr<UMaterialInterface>> PaletteMaterials;
    UPROPERTY(Config, EditAnywhere, Category="Distance", meta=(ClampMin="0")) float EnterDistance = 4500.f;
    UPROPERTY(Config, EditAnywhere, Category="Distance", meta=(ClampMin="0")) float ExitDistance = 3500.f;
    UPROPERTY(Config, EditAnywhere, Category="Distance", meta=(ClampMin="0")) float MaxDistance = 18000.f;
    UPROPERTY(Config, EditAnywhere, Category="Budgets", meta=(ClampMin="0", ClampMax="128")) int32 MaxInstancesPerView = 32;
    UPROPERTY(Config, EditAnywhere, Category="Budgets", meta=(ClampMin="0", ClampMax="1024")) int32 MaxRetainedHumanoids = 128;
};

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
};

USTRUCT()
struct FMythicMassHumanoidVisual : public FMassFragment {
    GENERATED_BODY()
    FMythicEntityPresentationInstance Instance;
    FMythicEntityPresentationInstance BodyInstance;
    TWeakObjectPtr<AMythicNPCCharacter> Body;
    TWeakObjectPtr<UMythicAppearanceRenderer> Renderer;
    TArray<FSkinnedMeshInstanceVisualizationDescHandle, TInlineAllocator<8>> Meshes;
    TArray<TArray<float>, TInlineAllocator<8>> Palettes;
    TWeakObjectPtr<UAnimSequence> Idle;
    TWeakObjectPtr<UBlendSpace> Gait;
    FTransform LastTransform;
    FTransform NetworkTransform;
    FGuid OutfitIncarnation;
    uint32 MotionEpoch = 0;
    float NetworkSpeed = 0.f;
    float RestingTimeLeft = 0.f;
    float LastBraceServerTime = -1.f;
    float ConsumedBraceServerTime = -1.f;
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
    double ReturnStart = -1.;
    uint32 ReturnRevision = 0;
    bool bReturnSeeded = false;
    bool bReturnAligned = false;
    bool bReturnDrawMatched = false;
    bool bEntryOffsetCaptured = false;
    int32 Revision = 0;
    bool bWasFalling = false;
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
    FMassEntityHandle FindVisual(const FMythicEntityPresentationInstance& Instance) const { return Visible.FindRef(Instance); }
    void OnBodyAppearanceReady(AMythicNPCCharacter& Body, UMythicAppearanceRenderer& Renderer);
    void QueueReplicatedBrace(const FMythicMassHumanoidSample& Sample);
    UFUNCTION(BlueprintPure, Category="LivingWorld|Mass")
    FMythicMassHumanoidStats GetPresentationStats() const { return Stats; }
private:
    friend class UMythicMassHumanoidProcessor;
    friend class FMythicReplicatedContactTest;
    struct FPendingBrace {
        FGuid OutfitIncarnation;
        uint32 MotionEpoch;
        float ServerTime;
    };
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
