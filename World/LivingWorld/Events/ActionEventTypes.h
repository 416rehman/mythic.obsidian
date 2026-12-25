
#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Crime/CrimeTypes.h"
#include "World/LivingWorld/Crime/MythicFactionLawTypes.h"
#include "ActionEventTypes.generated.h"


USTRUCT(BlueprintType)
struct MYTHIC_API FMythicActionEvent {
    GENERATED_BODY()

    UPROPERTY()
    TWeakObjectPtr<AActor> Perpetrator;

    UPROPERTY()
    TWeakObjectPtr<AActor> Victim;

    /** Who did it. Found from Perpetrator when empty, so only an NPC, which has no actor, needs it. */
    FMythicEntityId PerpetratorId;

    FMythicWitnessClaim Claim;
    FMythicMoralAction MoralVector;

    /** Gameplay tag describing the action (e.g. "Action.Combat.MeleeKill") */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Action Event", meta=(Categories="World.Action"))
    FGameplayTag ActionTag;

    /** Category for magic/ability classification (maps to moral axes) */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Action Event")
    EMythicActionCategory ActionCategory = EMythicActionCategory::Melee;

    uint16 CategoryFlags = 0;

    /** How significant this event is [0.0, 1.0]. Affects propagation priority and significance scoring. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Action Event", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float Significance = 0.5f;

    FMythicCellCoord OverrideCell = FMythicCellCoord(-1, -1);
    TOptional<FVector> IncidentLocation;

    FMythicFactionId PerpFactionOverride;
    FMythicFactionId VictimFactionOverride;
    FMythicFactionId CrimeJurisdictionOverride;
    FMythicFactionId DefenseFaction;

    FGuid IncidentId;
    FMythicEntityId SubjectEntityId;
    EMythicCrimeKind CrimeKind = EMythicCrimeKind::None;
    EMythicViolenceDisposition ViolenceDisposition = EMythicViolenceDisposition::None;
    FMythicFactionLawDecision FactionLawDecision;
    bool bFactionLawEvaluated = false;

    FString PerpPlayerKey;

    uint8 VisibilityGroup = 0;

    float StealthPerceptionScale = 1.0f;
};


enum class EMythicViolenceReportOutcome : uint8 {
    NotReportable,
    AwaitingWitness,
    NoWitness,
    Confirmed,
    Upgraded,
    Duplicate,
    Rejected
};

struct FMythicViolenceDecision {
    FGuid IncidentId;
    FMythicEntityId SubjectEntityId;
    FString PerpPlayerKey;
    FName PerpetratorActorName;
    FName VictimActorName;
    FVector Location = FVector::ZeroVector;
    FMythicCellCoord Cell;
    FGameplayTag ActionTag;
    EMythicViolenceDisposition Disposition = EMythicViolenceDisposition::None;
    EMythicCrimeKind CrimeKind = EMythicCrimeKind::None;
    FMythicFactionId Jurisdiction;
    EMythicViolenceReportOutcome ReportOutcome = EMythicViolenceReportOutcome::NotReportable;
    int32 DirectWitnessCount = 0;
    bool bVictimReported = false;
    TArray<FMythicEntityId, TInlineAllocator<4>> BystanderWitnessIds;
    double WorldTime = 0.0;
};

struct FMythicFactionLawReportStatus {
    EMythicViolenceReportOutcome Outcome = EMythicViolenceReportOutcome::NotReportable;
    int32 DirectWitnessCount = 0;
    bool bVictimReported = false;
};

struct FMythicFactionLawReview {
    FGuid IncidentId;
    FMythicEntityId SubjectEntityId;
    FMythicCellCoord Cell;
    FGameplayTag ActionTag;
    double WorldTime = 0.0;
    FMythicFactionLawDecision Decision;
    FMythicFactionLawReportStatus TerritoryReport;
    FMythicFactionLawReportStatus CommandReport;
};

struct FMythicWitnessResult {
    FMassEntityHandle WitnessEntity;

    EMythicMoralSeverity Severity = EMythicMoralSeverity::Ignore;

    FMythicMoralAction ActionMoralVector;

    uint16 EventCategoryFlags = 0;

    float EventSignificance = 0.0f;

    double EventWorldTime = 0.0;

    FMythicCellCoord EventCell;

    FMythicFactionId PerpFaction;
};


struct FMythicPendingActionEvent {
    FMythicWorldEvent WorldEvent;
    FMythicWitnessClaim Claim;

    FGuid IncidentId;
    FMythicEntityId SubjectEntityId;
    EMythicCrimeKind CrimeKind = EMythicCrimeKind::None;
    EMythicViolenceDisposition ViolenceDisposition = EMythicViolenceDisposition::None;
    FMythicFactionId Jurisdiction;
    FMythicFactionId DefenseFaction;
    FVector IncidentLocation = FVector::ZeroVector;
    TWeakObjectPtr<AActor> Perpetrator;
    TWeakObjectPtr<AActor> Victim;

    bool bFullyProcessed = false;
    bool bAwaitingPawn = false;
    bool bProjectWitnessReactions = true;

    FString PerpPlayerKey;

    float WitnessRadius = 0.0f;
    float StealthPerceptionScale = 1.0f;
};
