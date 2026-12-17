
#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Mass/EntityHandle.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/EmergentQuests/MythicApexHuntRules.h"
#include "World/Hunting/MythicSpoorRules.h"
#include "MythicApexHuntSubsystem.generated.h"

class UObjectiveDefinition;
class AMythicPlayerController;
class APawn;
class UMythicNpcKindDefinition;

UCLASS()
class MYTHIC_API UMythicApexHuntSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void OnWorldBeginPlay(UWorld &InWorld) override;
    virtual void Deinitialize() override;

    int32 GetActiveOfferCount() const { return ActiveOffers.Num(); }

private:
    struct FMythicActiveApexOffer {
        int32 TargetIndex = INDEX_NONE;
        UObjectiveDefinition *Objective = nullptr;
        FMassEntityHandle Apex;
        uint32 EncounterId = 0;
    };

    void HandleCheck();

    bool TryOfferTarget(int32 TargetIndex);

    UObjectiveDefinition *BuildApexObjective(const FMythicApexHuntTarget &HuntTarget,
        const UMythicNpcKindDefinition &Kind, const FVector &HuntSite);

    void SpawnTrailStart(const FVector &HunterLocation, const FVector &HuntSite);

    void HandleApexDeath(FName Signal, TConstArrayView<FMassEntityHandle> Entities);
    void RetireOffer(int32 OfferIndex);

    void SubmitApexChronicle(const FVector &NearLocation, bool bCompleted) const;

    bool IsAuthority() const;
    double Now() const;
    bool IsRainingNow() const;

    TArray<FMythicActiveApexOffer> ActiveOffers;
    TMap<int32, double> LastOfferEndTimeByTarget;
    uint64 CheckCadenceHandle = 0;

    UPROPERTY()
    TArray<TObjectPtr<UObjectiveDefinition>> ActiveObjectiveRoots;

    FMythicSpoorConfig SpoorConfig;
    bool bEnabled = false;
    bool bWarnedMissingContent = false;
};
