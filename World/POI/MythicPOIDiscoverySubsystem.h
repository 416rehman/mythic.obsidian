#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Subsystem/SaveSystem/World/SavedWorldFlags.h"
#include "MythicPOIDiscoverySubsystem.generated.h"

class AMythicPOIReplicator;
class APawn;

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
    bool ServerUnlockPOI(int32 Id, const FVector &Anchor, FGameplayTag Tag, const FText &Name, float Radius);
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
