#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Templates/PimplPtr.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicCorpseHazard.h"
#include "MythicCorpseHazardSubsystem.generated.h"

class AMythicCorpse;
class UMythicLivingWorldSubsystem;
class UMythicTerritoryGrid;
class UMythicStatusEffectDefinition;

UCLASS()
class MYTHIC_API UMythicCorpseHazardSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;

    void RegisterCorpse(AMythicCorpse *Corpse);

    void UnregisterCorpse(AMythicCorpse *Corpse);

    float GetSanitationPenaltyForLocation(const FVector &SettlementLocation) const;

    float GetSanitationPenaltyForSettlement(const FMythicCellCoord &SettlementCell) const;

    void CollectCarrion(const UMythicTerritoryGrid &Grid, TMap<FMythicCellCoord, float> &Out) const;

    void GetCorpsesNear(const FVector &Origin, float Radius, TArray<AMythicCorpse *> &Out) const;

    const FMythicCorpseHazardConfig &GetConfig() const { return Config; }

    int32 GetRegisteredCorpseCount() const;
    TConstArrayView<TWeakObjectPtr<AMythicCorpse>> GetRegisteredCorpses() const { return Corpses; }

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FMythicMassExposureTest;
#endif
    void RefreshCadence();
    void TickHazards();

    void EnforceCorpseCap();

    UMythicLivingWorldSubsystem *ResolveLivingWorld() const;

    UPROPERTY()
    TArray<TWeakObjectPtr<AMythicCorpse>> Corpses;

    UPROPERTY()
    TObjectPtr<UMythicStatusEffectDefinition> Disease;

    FMythicCorpseHazardConfig Config;
    FName CadenceId;
    uint64 HazardCadence = 0;
    float DiseaseDurationSeconds = 0.f;

    struct FExposureBatch;
    TPimplPtr<FExposureBatch> Exposure;
};
