#pragma once

#include "CoreMinimal.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "GameplayTagContainer.h"
#include "GameFramework/Info.h"
#include "MythicPOIReplicator.generated.h"

class AGameStateBase;
class AMythicGameState;
class AMythicPOIReplicator;
struct FSerializedPOIUnlock;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicPOIProxyItem : public FFastArraySerializerItem {
    GENERATED_BODY()

    // Stable POI id (the dedup key). Set once when unlocked; a POI is never removed (permanent discovery).
    UPROPERTY(BlueprintReadOnly, Category = "POI")
    int32 POIId = INDEX_NONE;

    // World anchor the fast-travel path teleports to / the compass points at.
    UPROPERTY(BlueprintReadOnly, Category = "POI")
    FVector Anchor = FVector::ZeroVector;

    // Category/identity tag (POI.Landmark by default; a designer may set a more specific POI.* tag).
    UPROPERTY(BlueprintReadOnly, Category = "POI")
    FGameplayTag POITag;

    // Player-facing name ("Sunken Temple") for the discovery toast / map label.
    UPROPERTY(BlueprintReadOnly, Category = "POI")
    FText DisplayName;
};

USTRUCT()
struct MYTHIC_API FMythicPOIProxyArray : public FFastArraySerializer {
    GENERATED_BODY()

    UPROPERTY()
    TArray<FMythicPOIProxyItem> Items;

    TWeakObjectPtr<AMythicPOIReplicator> OwnerReplicator;
    void PostReplicatedReceive(const FFastArraySerializer::FPostReplicatedReceiveParameters &Parameters);

    bool NetDeltaSerialize(FNetDeltaSerializeInfo &DeltaParms) {
        return FFastArraySerializer::FastArrayDeltaSerialize<FMythicPOIProxyItem, FMythicPOIProxyArray>(Items, DeltaParms, *this);
    }
};

template <>
struct TStructOpsTypeTraits<FMythicPOIProxyArray> : public TStructOpsTypeTraitsBase2<FMythicPOIProxyArray> {
    enum { WithNetDeltaSerializer = true };
};


UCLASS(NotBlueprintable, Transient)
class MYTHIC_API AMythicPOIReplicator : public AInfo {
    GENERATED_BODY()

public:
    AMythicPOIReplicator();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    static const AMythicPOIReplicator *ForWorld(const UWorld *World);
    TConstArrayView<FMythicPOIProxyItem> GetAllPOIs() const { return POIProxies.Items; }

private:
    friend class UMythicPOIDiscoverySubsystem;
    friend struct FMythicPOIProxyArray;

    void SetGameState(AGameStateBase *NewState);
    void NotifyChanged() const;
    void AddProjection(const FSerializedPOIUnlock &Row);
    void ReplaceProjection(TConstArrayView<FSerializedPOIUnlock> Rows);

    TWeakObjectPtr<AMythicGameState> BoundState;

    UPROPERTY(Replicated)
    FMythicPOIProxyArray POIProxies;
};
