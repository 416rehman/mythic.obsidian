#pragma once

#include "World/Death/MythicCorpseTypes.h"
#include "MythicCorpseConfig.generated.h"

class UAnimSequence;
class UInventoryProfile;
class UMythicContextActionDefinition;
class UProficiencyDefinition;
class USkeletalMesh;

/** The body that physics moves for people of one body type. The clothes follow it. */
USTRUCT()
struct FMythicCorpseRig {
    GENERATED_BODY()

    /** A whole body with a Physics Asset. The clothes of this body type need the same bone names. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    TSoftObjectPtr<USkeletalMesh> Mesh;

    /** The animation that holds the pose a person falls from. It needs the skeleton of the mesh. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    TSoftObjectPtr<UAnimSequence> Stance;

    /** Seconds into the animation at which the fall takes its pose, from 0 up. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.0", Units = "s"))
    float StanceSeconds = 0.f;

    /** Body mass index of the mesh, above 0. Heavier people rest on thicker physics shapes than the mesh has, and slimmer people
     * on thinner ones. Lower it when heavy bodies sink into the ground, raise it when they float. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "10", ClampMax = "50"))
    float BodyMassIndex = 0.f;
};

/** The bones that a falling person's body needs, by their names in the meshes of the Rigs. */
USTRUCT()
struct FMythicCorpseBones {
    GENERATED_BODY()

    /** The bone the whole body turns around. The prompt of the body moves to where it comes to rest. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    FName Pelvis;

    /** The upper spine, which bends a little as a standing body tips over. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    FName Chest;

    /** The far end of the torso. Its height above the pelvis tells whether a body still stands. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    FName Head;

    /** The left shoulder, which swings outward as a standing body tips over. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    FName LeftUpperArm;

    /** The right shoulder, which swings outward as a standing body tips over. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    FName RightUpperArm;

    /** The left elbow, which bends as a standing body tips over. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    FName LeftForearm;

    /** The right elbow, which bends as a standing body tips over. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    FName RightForearm;

    /** The left knee, which bends as a standing body tips over. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    FName LeftCalf;

    /** The right knee, which bends as a standing body tips over. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    FName RightCalf;

    /** The left ankle. It keeps the foot above the ground when the body lands. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    FName LeftFoot;

    /** The right ankle. It keeps the foot above the ground when the body lands. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    FName RightFoot;
};

/** What a body spreads as it rots. */
USTRUCT()
struct FMythicCorpseInfluence {
    GENERATED_BODY()

    /** Mythic World Simulation says under Influences what this does: Disease sickens, Filth spoils a town's Food and Carrion draws scavengers. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (Categories = "Influence"))
    FGameplayTag Tag;

    /** How far it reaches in centimeters, above zero. Raise it so that one body matters to more people, or to more of a town. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0", Units = "cm"))
    float Radius = 0.f;

    /** Strength while the body is fresh, zero or higher. Zero spreads nothing until it rots. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0"))
    float Fresh = 0.f;

    /** Strength while the body is bloated, zero or higher. Raise it to make the first signs of rot count for more. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0"))
    float Bloated = 0.f;

    /** Strength while the body is decayed, zero or higher. Raise it to make a body that nobody buried a bigger problem. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0"))
    float Decayed = 0.f;

    /** Strength once only bones are left, zero or higher. Lower it to let old battlefields come clean by themselves. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0"))
    float Skeletal = 0.f;

    float ReadStrength(EMythicDecompStage Stage) const;
};

/** How the bodies of dead NPCs fall, lie, are searched and go away. */
USTRUCT()
struct FMythicCorpseConfig {
    GENERATED_BODY()

    static const FMythicCorpseConfig& Get();

#if WITH_EDITOR
    /** Names every setting that would leave bodies without goods, prompts or falls. */
    void FindProblems(TArray<FText>& Problems) const;
#endif

    /** The prompt that opens a body with goods on it. The action sets its text, key and range. The range counts from where
     * the NPC died, and a thrown body can land about 100 cm away, so allow for that. Without an action, nobody can search
     * bodies. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    TSoftObjectPtr<UMythicContextActionDefinition> SearchAction;

    /** The prompt that skins a body once its goods are gone. Only kinds with Harvest Yields offer it. Its range
     * counts like that of Search Action. Without an action, nobody can skin bodies. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    TSoftObjectPtr<UMythicContextActionDefinition> SkinAction;

    /** What a predator does with a body that its kind preys on. Its range counts like that of Search Action. Without an action, nothing eats from bodies. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    TSoftObjectPtr<UMythicContextActionDefinition> FeedAction;

    /** Nourishment in each liter of a body, from 0 up. The Radius, Half Height and size of its kind say how large it is. A person is about 600 liters, and a full meal is the Nourishment Capacity of Mythic Values. Raise it to feed more predators from one body. What they eat is missing from the hides and the meat. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.0"))
    float NourishmentPerLiter = 0.f;

    /** World seconds that a predator stands over a body after it ate, from 0 up. Raise it to give people longer to come across it. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.0", Units = "s"))
    float FeedSeconds = 0.f;

    /** The skill that skinning uses. A higher level gives more and better hides. Without it everybody skins like a beginner. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    TSoftObjectPtr<UProficiencyDefinition> HuntingSkill;

    /** Slots in the window of a body. What does not fit follows once the first goods are taken. Let players take from the
     * slots and not put anything in. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    TSoftObjectPtr<UInventoryProfile> Slots;

    /** Centimeters a player or an NPC can move away before the search ends. Keep it above the range of both actions, so
     * searching at arm's length does not end at once. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.0", Units = "cm"))
    float Reach = 0.f;

    /** Centimeters between the top of a lying body and its prompt, from 1 up. Raise it when prompts sink into bodies.
     * Whoever searches the body, player or NPC, must see this point. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "1.0", Units = "cm"))
    float PromptClearance = 0.f;

    /** Seconds a normal body lies in the world, above 0. Raise it to give players longer to come back for the goods. More
     * bodies then draw predators, spread disease and dirty settlements at the same time. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "1.0", Units = "s"))
    float LifetimeSeconds = 0.f;

    /** Seconds each rank above normal adds to the lifetime, from 0 up. Raise it so elites and bosses lie longer. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.0", Units = "s"))
    float LifetimePerTierSeconds = 0.f;

    /** Ages in seconds, in rising order, at which a body turns Bloated, Decayed and Skeletal. Later stages give worse hides
     * and spread more disease. Lower them for faster rot. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    TArray<float> StageAges;

    /** What an unburied body does to the place around it at each stage. Burying it or waiting until it is gone ends all of it. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    TArray<FMythicCorpseInfluence> Influences;

    /** Seconds between checks on a body that is due to go while somebody searches or watches it, above 0. Lower it so
     * bodies go sooner after players turn away. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.1", Units = "s"))
    float RetrySeconds = 0.f;

    /** Longest time in seconds that being watched keeps a body that is due to go, from 0 up. Raise it so fewer bodies
     * vanish in plain sight. A body that somebody searches always stays. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.0", Units = "s"))
    float WatchedSeconds = 0.f;

    /** Shortest time in seconds a body takes to settle on the ground it fell on, above 0. Raise it for softer landings on
     * slopes. A drop from a height takes as long as the fall does. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.05", Units = "s"))
    float SettleSeconds = 0.f;

    /** How a lethal hit and the victim's own speed throw a person's body. Other kinds play their own death animation. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    FMythicCorpseMotionSettings Throw;

    /** The body that physics moves for each body type of the outfits, such as Male and Female. People of a body type
     * without one play the shared death animation. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    TMap<FName, FMythicCorpseRig> Rigs;

    /** The bones that falling bodies use. Every mesh in Rigs needs them. */
    UPROPERTY(EditAnywhere, Category = "Bodies")
    FMythicCorpseBones Bones;

    /** Farthest a death can be from a player's camera to fall with physics, in centimeters. Bodies farther away play the
     * shared death animation, which costs much less. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.0", Units = "cm"))
    float ViewDistance = 0.f;

    /** Distance from a player's camera, in centimeters, at which a body goes back to the shared death pose. Keep it well above
     * View Distance, because the body changes its pose there. Raise it if players notice. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.0", Units = "cm"))
    float KeepDistance = 0.f;

    /** Most bodies that fall with physics at the same time on one machine, from 0 up. The others play the shared death
     * animation. Raise it for livelier battles, which costs frame time while many die at once. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0"))
    int32 MaxFalls = 0;

    /** Oldest death in seconds that can still start a fall, above 0. It lets players with a slow connection see falls. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.0", Units = "s"))
    float MaxStartAge = 0.f;

    /** Shortest fall in seconds, above 0. Raise it if bodies freeze before they touch the ground. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.0", Units = "s"))
    float MinFallSeconds = 0.f;

    /** Longest fall in seconds of game time, above Min Fall Seconds. Raise it if bodies freeze while they still roll. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.0", Units = "s"))
    float MaxFallSeconds = 0.f;

    /** Longest fall in seconds of real time, above Max Fall Seconds. It ends falls on slow machines and in slow motion. */
    UPROPERTY(EditAnywhere, Category = "Bodies", meta = (ClampMin = "0.0", Units = "s"))
    float MaxRealFallSeconds = 0.f;
};
