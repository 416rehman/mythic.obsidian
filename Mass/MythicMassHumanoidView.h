#pragma once

#include "Character/Appearance/MythicAppearanceTypes.h"
#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "Mass/MythicMassRowEvents.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "Replication/MythicIrisReplication.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicMassHumanoidView.generated.h"

class AMythicNPCCharacter;
class UMythicLivingWorldSubsystem;
class UMythicMassHumanoidSubsystem;
struct FMythicMassHumanoidArray;

USTRUCT()
struct MYTHIC_API FMythicMassHumanoidSample : public FFastArraySerializerItem {
    GENERATED_BODY()
    UPROPERTY() FMythicEntityPresentationInstance Instance;
    UPROPERTY() bool bEngaged = false;
    UPROPERTY() FVector_NetQuantize10 Location;
    UPROPERTY() FRotator Rotation = FRotator::ZeroRotator;
    UPROPERTY() FVector3f Scale = FVector3f::OneVector;
    UPROPERTY() FMythicAppearancePublicState Outfit;
    UPROPERTY() uint32 MotionEpoch = 0;
    UPROPERTY() uint16 SpeedCmS = 0;
    UPROPERTY() float LastBraceServerTime = -1.f;
    UPROPERTY() FMythicMassRowEventChannel RowEvents;
    UPROPERTY() bool bEmbodied = false;
    UPROPERTY() bool bNeedsBody = false;
    UPROPERTY() FMythicEntityPresentationInstance ReplacementInstance;

    static bool IsHardStop(float Previous, float Current) { return Previous > 200.f && Current < 50.f; }
    void PostReplicatedAdd(const FMythicMassHumanoidArray& Array) { PostReplicatedChange(Array); }
    void PostReplicatedChange(const FMythicMassHumanoidArray& Array);
private:
    float ForwardedBraceServerTime = -1.f;
    uint32 ForwardedRowEventSequence = 0;
};

USTRUCT()
struct MYTHIC_API FMythicMassHumanoidAck {
    GENERATED_BODY()
    UPROPERTY() FMythicEntityPresentationInstance Instance;
    UPROPERTY() FGuid OutfitIncarnation;
    UPROPERTY() int32 OutfitRevision = 0;
    UPROPERTY() uint32 MotionEpoch = 0;
    UPROPERTY() FMythicEntityPresentationInstance ReplacementInstance;
    UPROPERTY() bool bEmbodied = false;
    static FMythicMassHumanoidAck FromSample(const FMythicMassHumanoidSample& Sample);
    bool operator==(const FMythicMassHumanoidAck& Other) const = default;
};

USTRUCT()
struct FMythicMassHumanoidArray : public FFastArraySerializer {
    GENERATED_BODY()
    UPROPERTY() TArray<FMythicMassHumanoidSample> Items;
    TWeakObjectPtr<UMythicMassHumanoidSubsystem> Presentation;
    bool NetDeltaSerialize(FNetDeltaSerializeInfo& Params) {
        return FastArrayDeltaSerialize<FMythicMassHumanoidSample, FMythicMassHumanoidArray>(Items, Params, *this);
    }
};

template<> struct TStructOpsTypeTraits<FMythicMassHumanoidArray> : TStructOpsTypeTraitsBase2<FMythicMassHumanoidArray> {
    enum { WithNetDeltaSerializer = true };
};

UCLASS()
class MYTHIC_API UMythicMassHumanoidView : public UActorComponent {
    GENERATED_BODY()
public:
    UMythicMassHumanoidView();
    virtual void OnRegister() override;
    virtual void OnUnregister() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    const TArray<FMythicMassHumanoidSample>& GetVisible() const { return Humanoids.Items; }
    void SubmitRendered(TConstArrayView<FMythicMassHumanoidAck> Rendered);
    bool IsConfirmed(const FMythicEntityPresentationInstance& Instance) const;
    bool ShouldSuppress(const AMythicNPCCharacter& Body, const AActor* ViewTarget, const FVector& ViewLocation) const;
private:
    friend class UMythicMassHumanoidInterestSubsystem;
    friend class FMythicHumanoidViewLeaseTest;
    friend class FMythicRetainedHumanoidTest;
    friend class FMythicRowEventProducersTest;
    void SetVisible(TConstArrayView<const FMythicMassHumanoidSample*> Selected, const TSet<FMythicEntityPresentationInstance>& NeedsBody);
    void RemoveVisible(const FMythicEntityPresentationInstance& Instance);
    void PushRowEvent(const FMythicEntityPresentationInstance& Instance, const FMythicMassRowEvent& Event, int32 MaxEvents, bool bRevokeLease = false);
    bool HasDistantVisibleRow(const FMythicEntityPresentationInstance& Instance) const;
    void SyncIrisSuppression(const TSet<const AActor*>& DesiredSuppressed);
    void ClearIrisSuppression();
    void LinkReplacement(const FMythicEntityPresentationInstance& Previous, const FMythicEntityPresentationInstance& Replacement);
    bool HasAcknowledgedReplacement(const FMythicEntityPresentationInstance& Previous, const FMythicEntityPresentationInstance& Replacement) const;
    UPROPERTY(Replicated) FMythicMassHumanoidArray Humanoids;
    UFUNCTION(Server, Reliable) void ServerSubmitRendered(const TArray<FMythicMassHumanoidAck>& Rendered);
    UFUNCTION(Server, Reliable) void ServerRenewRendered();
    UFUNCTION(Client, Reliable) void ClientRequestRendered();
    FMythicIrisViewerExclusion IrisExclusion;
    TMap<FMythicEntityPresentationInstance, FMythicMassHumanoidAck> Confirmed;
    struct FPendingMapping { FMythicEntityPresentationInstance Previous; double Expires; };
    TMap<FMythicEntityPresentationInstance, FPendingMapping> PendingMappings;
    TSet<FMythicEntityPresentationInstance> Desired;
    TMap<FMythicEntityPresentationInstance, int32> RowIndices;
    TArray<FMythicMassHumanoidAck> LastSubmitted;
    bool bResendRendered = false;
    double LastSubmitTime = -100.;
    double LeaseUntil = 0.;
};

UCLASS()
class MYTHIC_API UMythicMassHumanoidInterestSubsystem : public UWorldSubsystem {
    GENERATED_BODY()
public:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void OnWorldEndPlay(UWorld& World) override;
    void Remember(FMassEntityHandle Entity, AMythicNPCCharacter& Body);
    void RegisterBody(FMassEntityHandle Entity, AMythicNPCCharacter& Body);
    void UnregisterBody(FMassEntityHandle Entity);
    void SyncViewSuppression(UMythicMassHumanoidView& View) const;
    bool RecordRowEvent(FMassEntityHandle Entity, EMythicMassRowEventKind Kind, uint8 Variant = 0, float DurationSeconds = 0.f);
    bool RecordRowEventByInstance(const FMythicEntityPresentationInstance& Instance, EMythicMassRowEventKind Kind, uint8 Variant = 0, float DurationSeconds = 0.f);
    bool GetRestingPlacement(FMassEntityHandle Entity, const FMythicEntityId& Identity, FMythicCellCoord Cell, FTransform& Out) const;
    bool IsRestingRepresentationConfirmed(FMassEntityHandle Entity, const FMythicEntityId& Id, FMythicCellCoord Cell,
        const FVector& CapsuleCenter, const APlayerController& Viewer, const AMythicNPCCharacter* PreparedBody) const;
    static bool CanReleaseIdleBody(const AMythicNPCCharacter& Body);
    void Forget(FMassEntityHandle Entity);
    int32 GetRetainedCount() const { return Retained.Num(); }
    int32 GetNearReturningCount() const { return NearReturningCount; }
    int32 GetOwnerOnlyRowCount() const { return OwnerOnlyRows; }
private:
    friend class FMythicRetainedHumanoidTest;
    friend UMythicMassHumanoidView;
    friend UMythicMassHumanoidSubsystem;
    friend class FMythicMassViewRegistrationTest;
    friend class FMythicRowEventProducersTest;
    TMap<TWeakObjectPtr<const APlayerController>, TWeakObjectPtr<UMythicMassHumanoidView>> Views;
    struct FSelection {
        const FMythicMassHumanoidSample* Sample;
        double DistanceSquared;
        bool bNeedsBody;
    };
    TArray<FSelection> Ranked;
    TArray<const FMythicMassHumanoidSample*> Selected;
    TSet<FMythicEntityPresentationInstance> NeedsBody;
    TSet<FMythicEntityPresentationInstance> PendingReplacements;
    struct FRetained {
        FMythicMassHumanoidSample Sample;
        FMythicEntityId Identity;
        FTransform BodyTransform;
        FMythicCellCoord Cell;
        TWeakObjectPtr<UPrimitiveComponent> Floor;
        FTransform FloorTransform;
        double ReleasedAt = 0.;
        double ReplacementStarted = 0.;
    };
    struct FActive {
        TWeakObjectPtr<AMythicNPCCharacter> Body;
        FMythicMassHumanoidSample Sample;
        double RegisteredAt = 0.;
        bool bEligible = false;
        bool bSampled = false;
    };
    struct FDying {
        FMythicMassHumanoidSample Sample;
        double ExpiresAt = 0.;
    };
    bool PushSampleEvent(const FMythicEntityPresentationInstance& Instance, FMythicMassRowEventChannel& Channel,
        EMythicMassRowEventKind Kind, uint8 Variant, float DurationSeconds);
    double CurrentServerTime() const;
    void Refresh();
    TMap<FMassEntityHandle, FRetained> Retained;
    TMap<FMassEntityHandle, FActive> Active;
    TMap<FMassEntityHandle, FDying> Dying;
    FTimerHandle RefreshTimer;
    int32 OwnerOnlyRows = 0;
    int32 NearReturningCount = 0;
    uint32 NextMotionEpoch = 1;
    uint32 NextRowEventSequence = 1;
};
