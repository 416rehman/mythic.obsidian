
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
    FMythicFactionId DefenseFaction;

    FGuid IncidentId;
    FMythicEntityId SubjectEntityId;
    /** Found from the subject when empty, so only somebody who just died needs it. */
    FGameplayTag SubjectRole;
    EMythicViolenceDisposition ViolenceDisposition = EMythicViolenceDisposition::None;
    /** What the law makes of it. UMythicActionEventSubsystem::Judge fills it in once. */
    TOptional<FMythicFactionLawDecision> Judgement;
    /** True for another look at an act that nobody had seen yet. Nobody is shocked by it twice. */
    bool bRepeat = false;

    uint8 VisibilityGroup = 0;
};


struct FMythicWitnessResult {
    FMassEntityHandle WitnessEntity;

    EMythicMoralSeverity Severity = EMythicMoralSeverity::Ignore;

    FMythicMoralAction ActionMoralVector;

    uint16 EventCategoryFlags = 0;

    float EventSignificance = 0.0f;

    double EventWorldTime = 0.0;

    FMythicCellCoord EventCell;
};


struct FMythicPendingActionEvent {
    FMythicWorldEvent WorldEvent;
    FMythicWitnessClaim Claim;
    /** One for each faction that calls it a crime. */
    TArray<FMythicVerdict, TInlineAllocator<1>> Verdicts;
    /** Whoever holds the land. Everybody who condemns the act can report it to them. */
    FMythicFactionId Land;
    FMythicFactionId DefenseFaction;
    FVector IncidentLocation = FVector::ZeroVector;
    TWeakObjectPtr<AActor> Perpetrator;
    TWeakObjectPtr<AActor> Victim;
    bool bFullyProcessed = false;
    bool bAwaitingPawn = false;
    bool bRepeat = false;
    /** Share of the usual distance at which whoever did it was seen at the time. */
    float Share = 1.f;
    /** Finds the act again while its witnesses are being asked. Zero until then, and never saved. */
    uint32 Review = 0;

    bool IsViolent() const { return (WorldEvent.CategoryFlags & EMythicEventCategory::Combat) != 0; }
};
