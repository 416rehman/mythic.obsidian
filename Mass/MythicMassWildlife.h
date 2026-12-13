#pragma once

#include "Components/ActorComponent.h"
#include "AI/Creatures/MythicCreatureAnimInstance.h"
#include "Engine/DeveloperSettings.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicMassWildlife.generated.h"

class AMythicCreatureCharacter;
class UAnimSequenceTransformProviderData;
class UMythicMassWildlifeView;
struct FStreamableHandle;

UCLASS(Config=Mass, DefaultConfig, meta=(DisplayName="LivingWorld Mass Wildlife"))
class UMythicMassWildlifeSettings : public UDeveloperSettings {
    GENERATED_BODY()
public:
    UPROPERTY(Config, EditAnywhere, Category="Presentation")
    TMap<uint8, TSoftObjectPtr<UAnimSequenceTransformProviderData>> SpeciesProviders;

    UPROPERTY(Config, EditAnywhere, Category="Presentation", meta=(ClampMin="0"))
    float EnterDistance = 4500.f;

    UPROPERTY(Config, EditAnywhere, Category="Presentation", meta=(ClampMin="0"))
    float ExitDistance = 3500.f;

    UPROPERTY(Config, EditAnywhere, Category="Presentation", meta=(ClampMin="0"))
    float MaxDistance = 18000.f;

    UPROPERTY(Config, EditAnywhere, Category="Budgets", meta=(ClampMin="0",ClampMax="128"))
    int32 MaxInstancesPerView = 32;

    UPROPERTY(Config, EditAnywhere, Category="Budgets", meta=(ClampMin="0",ClampMax="1024"))
    int32 MaxRetainedAnimals = 128;
};

USTRUCT()
struct FMythicMassAnimal : public FFastArraySerializerItem {
    GENERATED_BODY()
    UPROPERTY() FMythicEntityPresentationInstance Instance;
    UPROPERTY() FVector_NetQuantize10 Location;
    UPROPERTY() FRotator Rotation = FRotator::ZeroRotator;
    UPROPERTY() FVector3f Scale = FVector3f::OneVector;
    UPROPERTY() uint8 Species = 0;
    UPROPERTY() uint8 Coat = 0;
    UPROPERTY() uint8 Phase = 0;
};

USTRUCT()
struct FMythicMassAnimalArray : public FFastArraySerializer {
    GENERATED_BODY()
    UPROPERTY() TArray<FMythicMassAnimal> Items;
    bool NetDeltaSerialize(FNetDeltaSerializeInfo& Params) {
        return FastArrayDeltaSerialize<FMythicMassAnimal, FMythicMassAnimalArray>(Items, Params, *this);
    }
};

template<> struct TStructOpsTypeTraits<FMythicMassAnimalArray> : TStructOpsTypeTraitsBase2<FMythicMassAnimalArray> {
    enum { WithNetDeltaSerializer = true };
};

// Lives on the owning player controller. Each connection receives only its visible range of resting wildlife.
UCLASS()
class UMythicMassWildlifeView : public UActorComponent {
    GENERATED_BODY()
public:
    UMythicMassWildlifeView();
    virtual void OnRegister() override;
    virtual void OnUnregister() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    void SetVisible(TConstArrayView<const FMythicMassAnimal*> Selected);
    void RemoveVisible(const FMythicEntityPresentationInstance& Instance);
    const TArray<FMythicMassAnimal>& GetVisible() const { return Animals.Items; }
private:
    UPROPERTY(Replicated) FMythicMassAnimalArray Animals;
    TSet<FMythicEntityPresentationInstance> Desired;
};

USTRUCT(BlueprintType)
struct FMythicMassWildlifeStats {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly, Category="Mass") int32 Retained = 0;
    UPROPERTY(BlueprintReadOnly, Category="Mass") int32 OwnerOnlyRows = 0;
    UPROPERTY(BlueprintReadOnly, Category="Mass") int32 Instances = 0;
    UPROPERTY(BlueprintReadOnly, Category="Mass") int32 ReplacedBodies = 0;
};

USTRUCT()
struct FMythicMassAnimalVisual : public FMassFragment {
    GENERATED_BODY()
    FSkinnedMeshInstanceVisualizationDescHandle Mesh;
    TWeakObjectPtr<AMythicCreatureCharacter> Body;
    FMythicEntityPresentationInstance Instance;
    FTransform LastTransform;
    float Phase = 0.f;
    float IdleLength = 0.f;
    float AlertLength = 0.f;
    FMythicCreatureGroundPlayback GroundPose;
    float WalkInput = 0.f;
    float RunInput = 0.f;
    float WalkLength = 0.f;
    float RunLength = 0.f;
    uint8 SavedVisibilityTick = 0;
    bool bHasLocomotionBlend = false;
    bool bEmbodied = false;
    bool bHidMesh = false;
    bool bSubmitted = false;
    bool bNativeVisible = false;
};

UCLASS()
class UMythicMassWildlifeSubsystem : public UWorldSubsystem {
    GENERATED_BODY()
public:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void OnWorldBeginPlay(UWorld& InWorld) override;
    virtual void OnWorldEndPlay(UWorld& InWorld) override;
    virtual void Deinitialize() override;
    void Remember(FMassEntityHandle Entity, AMythicCreatureCharacter& Body);
    bool GetRestingPlacement(FMassEntityHandle Entity, FMythicCellCoord Cell, FTransform& OutBody) const;
    void Forget(FMassEntityHandle Entity);
    UFUNCTION(BlueprintPure, Category="LivingWorld|Mass")
    FMythicMassWildlifeStats GetPresentationStats() const { return Stats; }
private:
    friend class UMythicMassWildlifeProcessor;
    friend class FMythicWildlifeAdmissionTest;
    friend UMythicMassWildlifeView;
    friend class FMythicMassViewRegistrationTest;
    TMap<TWeakObjectPtr<const APlayerController>, TWeakObjectPtr<UMythicMassWildlifeView>> Views;
    struct FSelection {
        const FMythicMassAnimal* Sample;
        double DistanceSquared;
    };
    TArray<FSelection> Ranked;
    TArray<const FMythicMassAnimal*> Selected;
    struct FCandidate {
        FMythicMassAnimal Sample;
        AMythicCreatureCharacter* Body = nullptr;
        double DistanceSquared = 0;
    };
    TMap<FMythicEntityPresentationInstance, FCandidate> Candidates;
    TArray<FCandidate*> Sorted;
    TSet<FMythicEntityPresentationInstance> Keep;
    FMythicMassWildlifeStats Stats;
    struct FRestingAnimal {
        FMythicMassAnimal Sample;
        FTransform BodyTransform;
        FMythicCellCoord Cell;
        TWeakObjectPtr<UPrimitiveComponent> Floor;
        double ReleasedAt = 0;
    };
    void RefreshLocal(float DeltaSeconds);
    void RefreshAuthority();
    void RefreshPresentation();
    void WithdrawNative(FMassEntityHandle Entity, FMythicMassAnimalVisual& Visual);
    void WithdrawNative(FMassEntityHandle Entity, FMythicMassAnimalVisual& Visual, FMassInstancedSkinnedMeshInfo* Info);
    void FinishWithdrawals(UWorld* World, ELevelTick TickType, float DeltaSeconds);
    void RestoreBody(FMythicMassAnimalVisual& Visual) const;
    struct FProviderLoad {
        TSharedPtr<FStreamableHandle> Handle;
        double RetryAfter = 0;
        void Request(double Now, bool bLoaded, int32& Remaining, TFunctionRef<TSharedPtr<FStreamableHandle>()> Start);
    };
    FSkinnedMeshInstanceVisualizationDescHandle ResolveMesh(uint8 Species, uint8 Coat, int32& RemainingLoads);
    bool BindBody(FMythicMassAnimalVisual& Visual, AMythicCreatureCharacter* Body, const FMythicMassAnimal& Sample) const;
    void OnRegistered(const FMythicEntityPresentationInstance& Instance, UMythicEntityPresentationComponent* Component);
    void OnUnregistered(const FMythicEntityPresentationInstance& Instance, UMythicEntityPresentationComponent* Component);
    TMap<FMassEntityHandle, FRestingAnimal> Resting;
    TMap<FMythicEntityPresentationInstance, FMassEntityHandle> Visible;
    TMap<FMythicEntityPresentationInstance, TWeakObjectPtr<AMythicCreatureCharacter>> Bodies;
    TMap<uint16, FSkinnedMeshInstanceVisualizationDescHandle> Meshes;
    TMap<uint8, FProviderLoad> Loads;
    TMap<FMassEntityHandle, FSkinnedMeshInstanceVisualizationDescHandle> PendingWithdrawals;
    double NextLocalRefresh = 0.;
    int32 OverflowCandidate = 0;
    FTimerHandle RefreshTimer;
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
