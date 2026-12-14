#pragma once

#include "CoreMinimal.h"
#include "Replication/MythicMassViewers.h"
#include "Mass/EntityHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "MythicPlayerRegistrySubsystem.generated.h"

class AMythicPlayerState;
class AMythicPlayerController;
class APawn;
class AMythicCharacter;
class UMythicEntityPresentationComponent;

UCLASS()
class MYTHIC_API UMythicPlayerRegistrySubsystem : public UWorldSubsystem {
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject *Outer) const override;
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void PreDeinitialize() override;

    FMassEntityHandle FindPlayerEntity(const FMythicEntityPresentationInstance &Instance) const;

    void TrackGrounding(AMythicCharacter &Pawn);
    void StopGrounding(AMythicCharacter &Pawn);
    bool IsArrivalOccupied(const AMythicCharacter &Pawn, const FVector &Site, float Radius, float HalfHeight) const;

    DECLARE_MULTICAST_DELEGATE_TwoParams(FPawnAvailable, const FString &, APawn *);
    FPawnAvailable OnPawnAvailable;

    DECLARE_MULTICAST_DELEGATE_TwoParams(FPlayerEntityPawnAvailable, const FMythicEntityId &, APawn *);
    FPlayerEntityPawnAvailable OnPlayerEntityPawnAvailable;

    void RegisterPlayer(const FString &CanonicalKey, AMythicPlayerState *PlayerState, AMythicPlayerController *PlayerController);

    void RegisterPlayerEntityIdentity(const FMythicEntityId &EntityId, AMythicPlayerState *PlayerState, AMythicPlayerController *PlayerController);

    void UnregisterPlayer(const FString &CanonicalKey);

    void UnregisterPlayerEntityIdentity(const FMythicEntityId &EntityId);

    void UnregisterObject(UObject *PlayerObject);

    AMythicPlayerState *GetPlayerStateForKey(const FString &CanonicalKey) const;

    AMythicPlayerController *GetPlayerControllerForKey(const FString &CanonicalKey) const;

    APawn *GetPawnForKey(const FString &CanonicalKey) const;

    AMythicPlayerState *GetPlayerStateForEntity(const FMythicEntityId &EntityId) const;

    AMythicPlayerController *GetPlayerControllerForEntity(const FMythicEntityId &EntityId) const;

    APawn *GetPawnForEntity(const FMythicEntityId &EntityId) const;

    /** Borrowed until the next registration change on the game thread. */
    const FString *FindKeyForObject(const UObject *PlayerObject) const;
    bool GetKeyForObject(UObject *PlayerObject, FString &OutCanonicalKey) const;
    FMythicEntityId FindEntityIdForObject(const UObject *PlayerObject) const;

    static AMythicPlayerState* ResolveRegisteredKey(const TMap<FString, TWeakObjectPtr<AMythicPlayerState>>& Map, const FString& Key);
    static AMythicPlayerState *ResolveRegisteredEntity(const TMap<FMythicEntityId, TWeakObjectPtr<AMythicPlayerState>> &Map, const FMythicEntityId &EntityId);

    int32 GetRegisteredCount() const { return RegisteredPlayerStates.Num(); }
    int32 GetRegisteredEntityCount() const { return RegisteredByEntityId.Num(); }

private:
    friend class FMythicMassViewers;
    FMythicMassViewers MassViewers;

    struct FArrivalCapsule {
        FObjectKey Pawn;
        FVector Center;
        float Radius;
        float AxisHalfLength;
    };

    TArray<FArrivalCapsule> Occupied;
    void ReserveArrival(const AMythicCharacter &Pawn);

    TArray<TWeakObjectPtr<AMythicCharacter>> Arrivals;
    TArray<TWeakObjectPtr<AMythicCharacter>> GroundingPass;
    int32 NextArrival = 0;
    void CheckArrivals(double Now, int32 Budget);
    void StopGroundingPass();

    void RegisterPlayerEntity(const FMythicEntityPresentationInstance &Instance, UMythicEntityPresentationComponent *Component);
    void UnregisterPlayerEntity(const FMythicEntityPresentationInstance &Instance, UMythicEntityPresentationComponent *Component);

    struct FPlayerEntity {
        FMassEntityHandle Entity;
        TWeakObjectPtr<AMythicCharacter> Pawn;
    };
    TMap<FMythicEntityPresentationInstance, FPlayerEntity> PlayerEntities;

    TMap<FString, TWeakObjectPtr<AMythicPlayerState>> RegisteredPlayerStates;

    TMap<FString, TWeakObjectPtr<AMythicPlayerController>> RegisteredPlayerControllers;

    TMap<FString, TWeakObjectPtr<APawn>> RegisteredPawns;

    TMap<FObjectKey, FString> ObjectToKeyMap;

    struct FRegisteredPlayer {
        TWeakObjectPtr<AMythicPlayerState> PlayerState;
        TWeakObjectPtr<AMythicPlayerController> PlayerController;
        TWeakObjectPtr<APawn> Pawn;
    };

    TMap<FMythicEntityId, FRegisteredPlayer> RegisteredByEntityId;

    TMap<FObjectKey, FMythicEntityId> ObjectToEntityIdMap;
};
