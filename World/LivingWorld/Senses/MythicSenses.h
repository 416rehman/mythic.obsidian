#pragma once

#include "Curves/CurveFloat.h"
#include "GameplayTagContainer.h"
#include "MythicSenses.generated.h"

class FMythicInfluenceField;
class UMythicContextActionDefinition;

/** How well a kind of NPC, or somebody in a job, sees in bad light and hears. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSenses {
    GENERATED_BODY()

    /** Share of sight that is left in the dark. Time is how dark it is where the other one stands, from 0 by day to 1 in a moonless night, and
     * Value goes from 0 for blind to 1 for unhindered. Leave it empty to see like most others do. */
    UPROPERTY(EditAnywhere, Category = "Senses")
    FRuntimeFloatCurve InTheDark;

    /** Share of sight that is left in rain, snow and mist. Time is the Haze of the weather from 0 to 1 and Value goes from 0 for blind to 1 for
     * unhindered. Leave it empty to see like most others do. */
    UPROPERTY(EditAnywhere, Category = "Senses")
    FRuntimeFloatCurve InHaze;

    /** How far noises reach these ears, as a multiple of what they reach for most people. Raise it for a watchdog or a deer. Zero is deaf. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Senses", meta = (ClampMin = "0"))
    float Hearing = 1.f;

    /** Share of sight that is left when the other one stands in this much light and this weather. */
    float ReadClarity(float Light, float Haze) const;
    /** Fills curves that a designer left empty. */
    void FillFrom(const FMythicSenses& Other);
    bool IsValid() const;
};

/** What a sign tells somebody who notices it. */
USTRUCT()
struct MYTHIC_API FMythicSignRule {
    GENERATED_BODY()

    /** The sign. An act can stand here too, such as Vandalism, and then makes this noise whoever does it. The row with the closest tag counts. */
    UPROPERTY(EditAnywhere, Category = "Signs")
    FGameplayTag Tag;

    /** How far it can be heard on open ground, in centimeters. Zero makes no noise. Steps take their reach from Step Noise instead. */
    UPROPERTY(EditAnywhere, Category = "Signs", meta = (ClampMin = "0", Units = "cm"))
    float Reach = 0.f;

    /** How much somebody wants to know what it was, from 0 to 1. Raise it so that they leave other things for it. Near zero they only turn their head. */
    UPROPERTY(EditAnywhere, Category = "Signs", meta = (ClampMin = "0", ClampMax = "1"))
    float Urgency = 0.f;

    /** Whether friends of whoever makes it look too, as for a call for help. Leave it off for steps and work, or a town never comes to rest. */
    UPROPERTY(EditAnywhere, Category = "Signs")
    bool bFromFriends = false;

    /** Whether everybody who notices it can go there, as for a call for help. Off, one person goes to look and the others leave it to them. */
    UPROPERTY(EditAnywhere, Category = "Signs")
    bool bForMany = false;
};

/** What everybody can see and hear, and what they do about it. */
USTRUCT()
struct MYTHIC_API FMythicSensesConfig {
    GENERATED_BODY()

    /** How bright the sky makes the world. Time is the hour of the day from 0 to 24 and Value goes from 0 for a dark night to 1 for daylight. */
    UPROPERTY(EditAnywhere, Category = "Sight")
    FRuntimeFloatCurve Daylight;

    /** The senses of every kind and job that sets none of its own. Both curves are needed here. */
    UPROPERTY(EditAnywhere, Category = "Sight")
    FMythicSenses Ordinary;

    /** Share of the usual distance at which a crouching player is seen, from 0 to 1. Lower it to make sneaking stronger. */
    UPROPERTY(EditAnywhere, Category = "Sight", meta = (ClampMin = "0", ClampMax = "1"))
    float CrouchedShare = 0.f;

    /** How much farther than they can tell who it is people still notice that somebody is there, from 1. It never reaches beyond the sight that
     * they have by day. Raise it for more suspicious looks at night and at players who sneak. */
    UPROPERTY(EditAnywhere, Category = "Sight", meta = (ClampMin = "1"))
    float GlimpseFactor = 1.f;

    /** Share of a lamp's attenuation radius inside which others see who stands there, from 0 to 1. Lower it for darker nights around lamps. Maps need a cook before a package follows. */
    UPROPERTY(EditAnywhere, Category = "Sight", meta = (ClampMin = "0", ClampMax = "1"))
    float LampShare = 0.f;

    /** Seconds for which the nameplate of an NPC shows a crouching player that it noticed them. Above zero, or players never learn it. */
    UPROPERTY(EditAnywhere, Category = "Sight", meta = (ClampMin = "0", Units = "s"))
    float AwarenessSeconds = 0.f;

    /** How far steps are heard. Time is the speed in centimeters per second and Value the distance in centimeters. Crouching makes none. */
    UPROPERTY(EditAnywhere, Category = "Hearing")
    FRuntimeFloatCurve StepNoise;

    /** Share of its reach that a noise keeps through a wall or a closed door, from 0 to 1. Lower it to let players hide their noise indoors. */
    UPROPERTY(EditAnywhere, Category = "Hearing", meta = (ClampMin = "0", ClampMax = "1"))
    float WallShare = 0.f;

    /** What makes people look, and how badly they want to know. A new noise is one row here. */
    UPROPERTY(EditAnywhere, Category = "Signs")
    TArray<FMythicSignRule> Signs;

    /** World seconds for which somebody still wants to look into a sign, above zero. Raise it to keep people searching for longer. */
    UPROPERTY(EditAnywhere, Category = "Signs", meta = (ClampMin = "0", Units = "s"))
    float SignSeconds = 0.f;

    /** World seconds for which somebody stops and looks toward a sign before they decide whether to walk there. Raise it to give players longer to hide. */
    UPROPERTY(EditAnywhere, Category = "Signs", meta = (ClampMin = "0", Units = "s"))
    float WatchSeconds = 0.f;

    /** World seconds before the same person can make the same kind of sign again, above zero. Raise it to save server work in long fights. */
    UPROPERTY(EditAnywhere, Category = "Signs", meta = (ClampMin = "0", Units = "s"))
    float RepeatSeconds = 0.f;

    /** What somebody does at the place where they heard or saw something. Its range says how close they go. Without it nobody goes to look. */
    UPROPERTY(EditAnywhere, Category = "Signs")
    TSoftObjectPtr<UMythicContextActionDefinition> LookAction;

    /** People that can be asked per frame whether they saw a crime, at least one. Raise it to have busy streets react sooner or lower it to spread the work. */
    UPROPERTY(EditAnywhere, Category = "Witnesses", meta = (ClampMin = "1"))
    int32 MaxWitnessEvalsPerFrame = 0;

    static const FMythicSensesConfig& Get();
    /** The row with the closest tag, or null. */
    const FMythicSignRule* FindSign(FGameplayTag Tag) const;
    float ReadStepNoise(float Speed) const;
    void FindProblems(TArray<FString>& Errors) const;
};

/** Light and weather at one moment. Everybody who looks around in the same moment uses the same one, on any thread. */
struct MYTHIC_API FMythicAir {
    static FMythicAir Read(const UWorld& World);

    /** From 0 in a dark night to 1 by day. */
    float Light = 1.f;
    /** From 0 in clear air to 1. */
    float Haze = 0.f;
    /** Share of its reach that a noise keeps in this weather. */
    float Quiet = 1.f;
    TSharedPtr<const FMythicInfluenceField> Influences;
};

/** What there is to see and hear of somebody. */
struct MYTHIC_API FMythicPresence {
    void ReadLight(const FMythicAir& Air, const FVector& Place, bool bBurns);

    /** Concealment and Noise are the stats of that name. */
    void Move(float Speed, bool bCrouched, float Concealment, float Noise);

    /** From 0 in the dark to 1 in daylight or beside a fire. */
    float Light = 1.f;
    /** Share of the usual distance at which they are seen. */
    float Share = 1.f;
    /** How far their steps are heard, in centimeters. */
    float Steps = 0.f;
};

enum class EMythicSight : uint8 {
    Missed,
    /** Too poorly to know who it is. */
    Glimpsed,
    Seen
};

/** Where somebody stands and which way they look. */
struct FMythicViewpoint {
    FVector Eye = FVector::ZeroVector;
    /** Level with the ground. */
    FVector Facing = FVector::ForwardVector;
    /** Cosine of the half angle of the view. -1 looks all around. */
    double Cosine = -1.;
    /** Farthest they can see somebody by day and in clear air, in centimeters. */
    float Sight = 0.f;
    const FMythicSenses* Senses = nullptr;
    /** Share of the sight that is left for whoever stands in no other light than that of the sky. */
    float Clarity = 1.f;
};

/**
 * The one rule for whether somebody can make out somebody else. Fights, witnesses, officers and passers-by all use it.
 * It leaves out walls, because only a trace can answer that.
 */
struct MYTHIC_API FMythicSightCheck {
    static FMythicSightCheck Make(const FMythicViewpoint& Viewer, const FVector& Place, const FMythicPresence& Other, const FMythicAir& Air);

    /** Shares of the sight that are left, from 0 to 1. */
    float Clarity = 1.f;
    float Presence = 1.f;
    float Smoke = 1.f;
    float Sight = 0.f;
    float Distance = 0.f;
    bool bInView = false;

    float GetReach() const { return Sight * Clarity * Presence * Smoke; }
    EMythicSight Judge() const;
};
