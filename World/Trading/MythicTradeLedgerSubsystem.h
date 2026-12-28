#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Trading/MythicTradeLedger.h"
#include "MythicTradeLedgerSubsystem.generated.h"

class UMythicLivingWorldSubsystem;
class AMythicPlayerController;

UCLASS()
class MYTHIC_API UMythicTradeLedgerSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void OnWorldBeginPlay(UWorld &InWorld) override;
    virtual void Deinitialize() override;

    void SubmitTradeBeat(const FGameplayTag &EventTag, FMythicFactionId PrimaryFaction, const FVector &Location,
                         const FMythicEntityId &Trader = {});


    float ComputeCargoValueForPlayer(AMythicPlayerController *PC) const;

    /** How much a player's cargo tempts raiders where they stand, from zero to one. Zero in safe country. */
    UFUNCTION(BlueprintCallable, Category = "Trading")
    float FindRaidTemptation(AMythicPlayerController *PC) const;

    /** The most tempting cargo that any player carries within reach of a raid at Location, from zero to one. */
    UFUNCTION(BlueprintCallable, Category = "Trading")
    float FindRaidTemptationAt(const FVector &Location) const;

private:
    void HandleWorldSimCommitted();

    void SampleLedger();
    void EmitRumorBeat(double NowSeconds);
    /** Lets residents shop at every player's stall once a shopping round has passed. */
    void ShopAtStalls(double NowSeconds);

    bool IsAuthority() const;

    bool ResolveSettlementAnchor(int32 SettlementId, FVector &OutAnchor) const;

    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> LivingWorld = nullptr;

    FDelegateHandle CommitHandle;

    TMap<int32, FMythicTradeLedgerEntry> LiveLedger;
    int64 LastShoppingRound = INDEX_NONE;

    double LastRumorBeatSeconds[ResourceTypeCount] = {-1.0e18, -1.0e18, -1.0e18, -1.0e18};
};
