
#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "AI/Cognition/CognitiveTypes.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicPartyTypes.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMythParty, Log, All);

USTRUCT()
struct FMythicPartyMember {
    GENERATED_BODY()

    FMassEntityHandle SourceEntity;

    FMythicFactionId OriginalFaction;

    float LoyaltyScore = 0.5f;

    float BetrayalPressure = 0.0f;

    TArray<FMythicBelief> SharedBeliefs;

    double JoinTime = 0.0;

    bool bInRestPhase = false;

    FText CachedDisplayName;

    FMythicEntityId PersistedEntityId;
    FMythicFactionId PersistedTrueFaction;
    FMythicCellCoord PersistedSpawnCell;
    FGameplayTag PersistedRoleTag;

    FVector Position = FVector::ZeroVector;
    FVector RallyPoint = FVector::ZeroVector;
    bool bFollowing = true;
};


UENUM(BlueprintType)
enum class EMythicCompanionOrder : uint8 {
    Follow UMETA(DisplayName = "Follow"),

    Hold UMETA(DisplayName = "Hold"),

    MoveTo UMETA(DisplayName = "Move To"),

    AttackTarget UMETA(DisplayName = "Attack Target")
};


UENUM(BlueprintType)
enum class EMythicPartyEventType : uint8 {
    PlayerActionWitnessed UMETA(DisplayName = "PlayerActionWitnessed"),

    RestPhaseStarted UMETA(DisplayName = "RestPhaseStarted"),

    SharedCombat UMETA(DisplayName = "SharedCombat"),

    ForcedCompliance UMETA(DisplayName = "ForcedCompliance"),

    FactionEventWitnessed UMETA(DisplayName = "FactionEventWitnessed")
};
