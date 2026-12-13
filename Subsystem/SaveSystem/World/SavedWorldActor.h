#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPath.h"
#include "World/Entity/MythicEntityId.h"
#include "UObject/StrongObjectPtr.h"
#include "SavedWorldActor.generated.h"

class UMythicItemInstance;

USTRUCT(BlueprintType)
struct FSerializedWorldActorData {
    GENERATED_BODY()

    /** Authority identity. The domain distinguishes a placed actor from a spawned actor. */
    UPROPERTY(SaveGame)
    FMythicEntityId ActorId;

    /** Exact actor class captured by the authority; runtime rows may spawn only this validated saveable class. */
    UPROPERTY(BlueprintReadWrite)
    FSoftClassPath ActorClass;

    /** Finite authoritative transform used when a validated runtime actor must be recreated. */
    UPROPERTY(BlueprintReadWrite)
    FTransform Transform;

    /** Bounded SaveGame archive produced by the actor's native Serialize implementation. */
    UPROPERTY(BlueprintReadWrite)
    TArray<uint8> ByteData;

    /** Bounded actor-owned payload for nested UObject state not represented by the main archive. */
    UPROPERTY(BlueprintReadWrite)
    TArray<uint8> CustomData;

    bool IsRuntime() const { return ActorId.GetDomain() == EMythicEntityDomain::Runtime; }
};

/** Authority-only bounded serializer and all-or-nothing preflight for the generic saved-world-actor domain. */
struct FSerializedWorldActorHelper {
    FSerializedWorldActorHelper();
    ~FSerializedWorldActorHelper();
    FSerializedWorldActorHelper(const FSerializedWorldActorHelper &) = delete;
    FSerializedWorldActorHelper &operator=(const FSerializedWorldActorHelper &) = delete;

    /**
     * Captures every live saveable actor, enforcing the same hard bounds and identity contract used by restore.
     * CarryForwardPlaced holds placed records whose World Partition cell never became resident this session; each one
     * whose identity was not captured live is re-emitted unchanged, so an unvisited cell cannot lose its saved state.
     */
    static bool SerializeAll(
        UWorld *World,
        const TArray<FSerializedWorldActorData> &CarryForwardPlaced,
        TArray<FSerializedWorldActorData> &OutActors);

    /**
     * Validates the complete actor domain without changing world state. Runtime classes are synchronously resolved and
     * must be concrete, non-transient actors whose default object implements the saveable interface. A placed identity
     * is not required to be resident: World Partition streams its cell in later, so a non-resident placed record is
     * deferred rather than rejected. An identity claimed by two live actors is still ambiguous and rejects.
     */
    bool PreflightDeserialize(
        UWorld *World,
        const TArray<FSerializedWorldActorData> &InActors,
        FName &OutDiagnosticCode);

    /** Consume the prepared batch once, on this game thread before its source snapshot leaves scope. */
    bool DeserializeAll(TArray<FSerializedWorldActorData> &OutDeferredPlaced);

    /**
     * Applies any deferred placed record owned by the actors in one newly added level, removing each applied record
     * from InOutDeferred. Indexes only the new cell and probes each deferred row once. Returns true when at
     * least one record was applied.
     */
    static bool RestoreDeferredPlacedActors(
        ULevel *Level,
        TArray<FSerializedWorldActorData> &InOutDeferred);

private:
    struct FPreparedActor {
        const FSerializedWorldActorData *Record = nullptr;
        TWeakObjectPtr<AActor> Live;
        UClass *SpawnClass = nullptr;
        TStrongObjectPtr<UMythicItemInstance> Item;
        FMythicEntityId Recipient;
        double PublicAt = 0;
        bool bAutoPickup = false;
    };

    static bool StageItem(FPreparedActor &Row, UObject &Outer, FName &Diagnostic);
    static bool Apply(FPreparedActor &Row, AActor &Target);

    TWeakObjectPtr<UWorld> PreparedWorld;
    TArray<FPreparedActor> PreparedActors;
    TArray<TWeakObjectPtr<AActor>> Orphans;
    TMap<FSoftClassPath, TStrongObjectPtr<UClass>> SpawnClasses;
};
