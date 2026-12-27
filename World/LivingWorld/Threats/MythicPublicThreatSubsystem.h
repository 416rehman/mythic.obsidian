#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicPublicThreatSubsystem.generated.h"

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
class MYTHIC_API UMythicPublicThreatSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    /** Records harm already accepted by the authority's damage pipeline. */
    void RecordHarm(const FMythicEntityId& Threat, const FMythicEntityId& Victim);

    /** Declares an authored town threat such as an escaped prisoner. Pass the actor responsible if known. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World|Public Defense")
    bool DeclarePublicThreat(const FMythicEntityId& Threat, AActor *ResponsibleActor);

    /** Ends an authored threat when it surrenders, is captured, or is otherwise resolved. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World|Public Defense")
    bool ClearPublicThreat(const FMythicEntityId& Threat);

    bool CanDefendAgainstThreat(const FMythicEntityId& Threat, const FMythicEntityId& Defender) const;
    void ResolveKilledThreat(const FMythicEntityId& Threat, const FVector& Location, APawn& Defender,
        const FMythicEntityId& DefenderId, bool bDefenderStartedFight);
    void CompleteDefenseWitnessPass(const FMythicPendingActionEvent &Event, TConstArrayView<FMythicEntityId> WitnessIds);
    void DiscardDefenseWitnessPass(const FMythicPendingActionEvent &Event);

    TConstArrayView<FMythicPublicDefenseResolution> GetRecentDefenseResolutions() const { return RecentResolutions; }
    void VisitDefenseMarkers(double Now, bool bIncludeOpen, bool bIncludeResolved,
        TFunctionRef<bool(const FMythicPublicDefenseResolution&)> Visit) const;

private:
    struct FActiveThreat {
        FMythicPublicDefenseResolution Resolution;
        int32 SettlementId = INDEX_NONE;
        /** The player who caused the danger, if anybody did. */
        FMythicEntityId Responsible;
        double ExpiresAt = 0.0;

        bool HasExpired(double Now) const {
            return Resolution.Source == EMythicPublicThreatSource::HarmToResident && ExpiresAt < Now;
        }
    };

    struct FPendingDefense {
        FMythicPublicDefenseResolution Resolution;
        TWeakObjectPtr<APawn> Defender;
        FMythicEntityId DefenderId;
    };

    bool RegisterThreat(const FMythicEntityId& EntityId, const FMythicSettlementData &Settlement,
                        FMythicCellCoord Cell, const FVector &Location, EMythicPublicThreatSource Source,
                        const FMythicEntityId& Responsible);
    bool TakePendingDefense(const FMythicPendingActionEvent &Event, FPendingDefense &Out);
    void PruneExpired(double Now);
    void StoreResolution(FMythicPublicDefenseResolution Resolution);

    double NextExpiry = TNumericLimits<double>::Max();
    TMap<FMythicEntityId, FActiveThreat> ActiveThreats;
    TMap<FGuid, FPendingDefense> PendingDefenses;
    TArray<FMythicPublicDefenseResolution> RecentResolutions;
};
