
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "CognitiveTypes.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMythCognition, Log, All);


UENUM(BlueprintType)
enum class EMythicDesireType : uint8 {
    Survive UMETA(DisplayName = "Survive"),

    Defend UMETA(DisplayName = "Defend"),

    Avenge UMETA(DisplayName = "Avenge"),

    Patrol UMETA(DisplayName = "Patrol"),

    Trade UMETA(DisplayName = "Trade"),

    Socialize UMETA(DisplayName = "Socialize"),

    JoinPlayer UMETA(DisplayName = "JoinPlayer"),

    Flee UMETA(DisplayName = "Flee"),

    Rest UMETA(DisplayName = "Rest"),

    Exploit UMETA(DisplayName = "Exploit"),

    Rally UMETA(DisplayName = "Rally"),

    Report UMETA(DisplayName = "Report"),

    FollowSchedule UMETA(DisplayName = "FollowSchedule"),

    COUNT UMETA(Hidden)
};

static constexpr int32 DesireTypeCount = static_cast<int32>(EMythicDesireType::COUNT);


USTRUCT()
struct FMythicBelief {
    GENERATED_BODY()

    FGameplayTag EventTag;

    FMythicCellCoord Cell;

    FMythicFactionId InvolvedFaction;

    float Confidence = 1.0f;

    double FormationTime = 0.0;

    double LastDecayTime = 0.0;

    uint8 PropagationHops = 0;

    uint32 SourceEventId = 0;
};

// A companion takes the same memories into the party save and brings them back on leaving.
struct FMythicNpcMemory {
    TArray<FMythicBelief> Beliefs;
    uint64 RecordEpoch = 0;
    uint32 LastObservedRecord = 0;
};

namespace MythicBrain {
    enum EEmotion : uint8 {
        Despair = 1 << 0,
        Fear = 1 << 1,
        Grief = 1 << 2,
        Joy = 1 << 3
    };

    void VisitEmotions(uint8 Mask, TFunctionRef<void(uint8, FGameplayTag)> Visit);
}

struct FMythicIntention {
    double Expires = 0.;
    FMythicCellCoord TargetCell;
    float Utility = 0.f;
    EMythicDesireType Type = EMythicDesireType::COUNT;

    bool IsActive(double Now) const { return Type != EMythicDesireType::COUNT && Now < Expires; }
};
