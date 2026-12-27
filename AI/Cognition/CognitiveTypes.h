
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/Entity/MythicEntityId.h"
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


/** How strongly somebody feels each thing. */
struct MYTHIC_API FMythicFeelings {
    float Values[PressureChannelCount] = {};

    float &operator[](EMythicPressureChannel Feeling) { return Values[static_cast<int32>(Feeling)]; }
    float operator[](EMythicPressureChannel Feeling) const { return Values[static_cast<int32>(Feeling)]; }

    void Add(const FMythicFeelings &Other);
    float Total() const;
    bool IsZero() const;
    /** Each feeling weakens at its own authored rate. */
    void Fade(double Seconds);
};

struct FMythicWorldEvent;

/** Something that somebody saw or was told. */
struct MYTHIC_API FMythicBelief {
    FGameplayTag EventTag;
    /** Whom it happened to. Unset for news about a place or a faction. */
    FMythicEntityId Subject;
    /** Who did it. Unset for somebody who does not know. */
    FMythicEntityId Culprit;
    FMythicCellCoord Cell;
    FMythicFactionId InvolvedFaction;
    /** How sure they were when they learned it. */
    float Confidence = 1.0f;
    /** World time at which they learned it. */
    double FormationTime = 0.0;
    /** World time at which it happened. Zero until they learn it, for something that is happening then. */
    double HappenedAt = 0.0;
    uint32 SourceEventId = 0;
    uint8 PropagationHops = 0;
    /** True when it concerns somebody they know, or themselves. They remember that for longer. */
    bool bPersonal = false;

    /** What Event says to somebody who did not see who did it. */
    static FMythicBelief About(const FMythicWorldEvent &Event, float Confidence);

    bool IsSet() const { return EventTag.IsValid(); }
    bool IsSame(const FMythicBelief &Other) const;
    /** True for the news that somebody is dead, however it came out. */
    bool IsDeath() const;
    /** How sure they still are at Now. */
    float Recall(double Now) const;
    /** How much it still alarms them. That passes sooner than the memory, and nobody is alarmed by something long ago. */
    float FindAlarm(double Now) const;
    /** True while it is worth telling somebody else. */
    bool IsNews(double Now) const;
    /** Takes over what Other knows better. True when that names a culprit who was unknown until now. */
    bool Merge(const FMythicBelief &Other);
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
