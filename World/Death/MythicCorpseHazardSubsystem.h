#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Templates/PimplPtr.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicCorpseHazard.h"
#include "MythicCorpseHazardSubsystem.generated.h"

class UMythicTerritoryGrid;
class UMythicStatusEffectDefinition;

UCLASS()
class MYTHIC_API UMythicCorpseHazardSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;

    /** Starts spreading disease from the bodies in the world. It stops by itself when none is left. */
    void Watch();

    float GetSanitationPenaltyForLocation(const FVector &SettlementLocation) const;

    void CollectCarrion(const UMythicTerritoryGrid &Grid, TMap<FMythicCellCoord, float> &Out) const;

    const FMythicCorpseHazardConfig &GetConfig() const { return Config; }

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FMythicMassExposureTest;
#endif
    void TickHazards();
    void Rest();

    UPROPERTY()
    TObjectPtr<UMythicStatusEffectDefinition> Disease;

    FMythicCorpseHazardConfig Config;
    FName CadenceId;
    uint64 HazardCadence = 0;
    float DiseaseDurationSeconds = 0.f;

    struct FExposureBatch;
    TPimplPtr<FExposureBatch> Exposure;
};
