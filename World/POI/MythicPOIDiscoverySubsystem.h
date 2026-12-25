#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Subsystem/SaveSystem/World/SavedWorldFlags.h"
#include "MythicPOIDiscoverySubsystem.generated.h"

class AMythicPOIReplicator;
class APawn;
struct FMythicEntityId;

class FMythicPOIRegistry {
public:
    bool Load(TConstArrayView<FSerializedPOIUnlock> Saved);

private:
    friend class UMythicPOIDiscoverySubsystem;

    bool Add(FSerializedPOIUnlock Row);

    TArray<FSerializedPOIUnlock> Rows;
    TMap<int32, int32> IndexById;
};

UCLASS()
class MYTHIC_API UMythicPOIDiscoverySubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    /** Puts a landmark on the map of this world. False when it is already there. */
    bool Discover(const FMythicEntityId &Landmark, const FSphere &Place, FGameplayTag Kind, const FText &Name);
    bool IsPOIUnlocked(int32 Id) const { return Registry.IndexById.Contains(Id); }
    bool ResolvePOIAnchor(int32 Id, FVector &OutAnchor) const;
    int32 ResolveCurrentPOI(const FVector &Location) const;
    void ServerFastTravelToPOI(APawn *TravelingPawn, int32 DestPOIId);

    const TArray<FSerializedPOIUnlock> &GetUnlockedPOIsForSave() const { return Registry.Rows; }
    bool Restore(FMythicPOIRegistry &&Loaded);

private:
    bool EnsureReplicator();

    FMythicPOIRegistry Registry;
    TWeakObjectPtr<AMythicPOIReplicator> Replicator;
};
