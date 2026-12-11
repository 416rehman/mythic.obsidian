#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicPublicThreatSubsystem.generated.h"

class AMythicNPCCharacter;
class APawn;
class UMythicLivingWorldSubsystem;
struct FMythicPendingActionEvent;
struct FMythicSettlementData;

enum class EMythicPublicThreatSource : uint8 {
    HarmToResident,
    Scripted
};

enum class EMythicPublicDefenseOutcome : uint8 {
    Active,
    AwaitingWitness,
    DefenderInitiated,
    ResponsiblePlayer,
    OutsideJurisdiction,
    NoWitness,
    QueueExpired,
    NoStandingAccount,
    Confirmed,
    Cleared
};

struct FMythicPublicDefenseResolution {
    FGuid IncidentId;
    FMythicEntityId ThreatEntityId;
    FName ThreatActorName;
    FName DefenderActorName;
    FText SettlementName;
    FMythicFactionId Faction;
    FVector Location = FVector::ZeroVector;
    FMythicCellCoord Cell;
    EMythicPublicThreatSource Source = EMythicPublicThreatSource::HarmToResident;
    EMythicPublicDefenseOutcome Outcome = EMythicPublicDefenseOutcome::Active;
    TArray<FMythicEntityId, TInlineAllocator<4>> WitnessIds;
    float StandingGain = 0.0f;
    double WorldTime = 0.0;
};

UCLASS()
class MYTHIC_API UMythicPublicThreatSubsystem : public UWorldSubsystem {
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject *Outer) const override;

    /** Records harm already accepted by the authority's damage pipeline. */
    void RecordHarm(AMythicNPCCharacter &Threat, AMythicNPCCharacter &ProtectedVictim);

    /** Declares an authored town threat such as an escaped prisoner. Pass the actor responsible if known. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World|Public Defense")
    bool DeclarePublicThreat(AMythicNPCCharacter *Threat, AActor *ResponsibleActor);

    /** Ends an authored threat when it surrenders, is captured, or is otherwise resolved. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World|Public Defense")
    bool ClearPublicThreat(AMythicNPCCharacter *Threat);

    bool CanDefendAgainstThreat(const AMythicNPCCharacter &Threat, const FString &PlayerKey) const;
    void ResolveKilledThreat(AMythicNPCCharacter &Threat, APawn &Defender, const FString &DefenderKey,
                             bool bDefenderStartedFight);
    void CompleteDefenseWitnessPass(const FMythicPendingActionEvent &Event, TConstArrayView<FMythicEntityId> WitnessIds);
    void DiscardDefenseWitnessPass(const FMythicPendingActionEvent &Event);

    TConstArrayView<FMythicPublicDefenseResolution> GetRecentDefenseResolutions() const { return RecentResolutions; }
    void VisitDefenseMarkers(double Now, bool bIncludeOpen, bool bIncludeResolved,
        TFunctionRef<bool(const FMythicPublicDefenseResolution&)> Visit) const;

private:
    struct FActiveThreat {
        FMythicPublicDefenseResolution Resolution;
        int32 SettlementId = INDEX_NONE;
        FString ResponsiblePlayerKey;
        double ExpiresAt = 0.0;

        bool HasExpired(double Now) const {
            return Resolution.Source == EMythicPublicThreatSource::HarmToResident && ExpiresAt < Now;
        }
    };

    struct FPendingDefense {
        FMythicPublicDefenseResolution Resolution;
        TWeakObjectPtr<APawn> Defender;
        FString DefenderKey;
        double ExpiresAt = 0.0;
    };

    bool RegisterThreat(const AMythicNPCCharacter &Threat, const FMythicSettlementData &Settlement,
                        FMythicCellCoord Cell, const FVector &Location, EMythicPublicThreatSource Source,
                        FString ResponsiblePlayerKey);
    const FActiveThreat *FindCurrentThreat(const AMythicNPCCharacter &Threat, UMythicLivingWorldSubsystem &LivingWorld) const;
    bool TakePendingDefense(const FMythicPendingActionEvent &Event, FPendingDefense &Out);
    void PruneExpired(double Now);
    void StoreResolution(FMythicPublicDefenseResolution Resolution);

    TMap<FMythicEntityId, FActiveThreat> ActiveThreats;
    TMap<FGuid, FPendingDefense> PendingDefenses;
    TArray<FMythicPublicDefenseResolution> RecentResolutions;
};
