#pragma once

#include "Engine/NetSerialization.h"
#include "GameplayTagContainer.h"
#include "Itemization/MythicDataAsset.h"
#include "MythicCue.generated.h"

class APlayerController;
class UCameraShakeBase;
class UForceFeedbackEffect;
class UMaterialInterface;
class UNiagaraComponent;
class UNiagaraSystem;
class USoundBase;
struct FMythicEffectContextHandle;

/** Where a cue plays and who caused it. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicCueParameters {
    GENERATED_BODY()

    FMythicCueParameters() = default;
    FMythicCueParameters(const FVector &At, AActor *From) : Location(At), Instigator(From) {}
    /** Plays at the point that was hit, or on the body when nothing was. */
    explicit FMythicCueParameters(const FMythicEffectContextHandle &Context);

    /** World position in cm. Zero plays it at the character the cue belongs to. */
    UPROPERTY(BlueprintReadWrite, Category = "Cue")
    FVector_NetQuantize10 Location = FVector::ZeroVector;

    /** The direction the hit surface faces, or the direction a skill was aimed in. Zero leaves the effect unturned. */
    UPROPERTY(BlueprintReadWrite, Category = "Cue")
    FVector_NetQuantizeNormal Normal = FVector::ZeroVector;

    /** The character who caused it. Shake and vibration can go to their player. */
    UPROPERTY(BlueprintReadWrite, Category = "Cue")
    TObjectPtr<AActor> Instigator = nullptr;
};

UENUM(BlueprintType)
enum class EMythicCuePlace : uint8 {
    Location UMETA(ToolTip = "Stays where it happened"),
    Follow UMETA(ToolTip = "Starts where it happened and then moves with the character"),
    Body UMETA(ToolTip = "Sits on the character and moves with them")
};

UENUM(BlueprintType)
enum class EMythicCueFacing : uint8 {
    World UMETA(ToolTip = "Never turned, for effects that look the same from every side"),
    Normal UMETA(ToolTip = "Points away from the surface that was hit, or along the aim"),
    Heading UMETA(ToolTip = "Turned like Normal, but always level with the ground")
};

/** What players see, hear and feel when something happens. Statuses, skills, runes and the world name it by its tag. */
UCLASS(BlueprintType)
class MYTHIC_API UMythicCueDefinition : public UMythicDataAsset {
    GENERATED_BODY()

public:
    /** The tag gameplay sends to play this. Each tag belongs to one cue. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cue", meta = (Categories = "GameplayCue"))
    FGameplayTag Cue;

    /** Niagara system to show. A cue that lasts, such as an aura, needs a looping one. Leave it empty for none. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Particles")
    TSoftObjectPtr<UNiagaraSystem> Particles;

    /** Where the particles stay once they started: at the spot, with the character from the spot, or on the character. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Particles")
    EMythicCuePlace Place = EMythicCuePlace::Location;

    /** How the particles are turned. Directional effects such as a slash follow the hit or the aim. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Particles")
    EMythicCueFacing Facing = EMythicCueFacing::World;

    /** Niagara user parameter that receives the character who caused the cue, for beams and tethers. Leave it empty for none. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Particles")
    FName InstigatorParameter;

    /** Niagara user parameter that receives the character the cue plays on, for beams and tethers. Leave it empty for none. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Particles")
    FName TargetParameter;

    /** Sound at the spot. Its attenuation asset decides how far it carries. Leave it empty for silence. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sound")
    TSoftObjectPtr<USoundBase> Sound;

    /** Material projected onto the surface that was hit, such as a blood stain. Leave it empty for no mark. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Mark")
    TSoftObjectPtr<UMaterialInterface> Mark;

    /** Size of the mark in cm. X is how deep it reaches into the surface, Y and Z are its width and height. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Mark", meta = (Units = "cm"))
    FVector MarkSize = FVector(64.f, 128.f, 128.f);

    /** Seconds the mark stays before it starts to fade. Raising it leaves more marks in the world at once. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Mark", meta = (ClampMin = "0", Units = "s"))
    float MarkSeconds = 16.f;

    /** Seconds the mark takes to fade away. Zero makes it vanish at once. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Mark", meta = (ClampMin = "0", Units = "s"))
    float MarkFadeSeconds = 8.f;

    /** Camera shake for one player, or for everyone nearby when Outer Radius is positive. Leave it empty for none. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera")
    TSoftClassPtr<UCameraShakeBase> Shake;

    /** Strength before the player's accessibility setting. Zero disables shake and one uses the authored strength. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera", meta = (ClampMin = "0"))
    float ShakeScale = 1.f;

    /** Full shake radius in cm, from zero to Outer Radius. Raising this puts more viewers inside the strongest area. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera", meta = (ClampMin = "0", Units = "cm"))
    float InnerRadius = 0.f;

    /** End of shake in cm. Zero limits shake to one player. Raise it for larger area impacts. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera", meta = (ClampMin = "0", Units = "cm"))
    float OuterRadius = 0.f;

    /** Fade between the two radii. Zero holds full strength and one fades linearly. Higher values fade faster. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera", meta = (ClampMin = "0"))
    float Falloff = 1.f;

    /** Shake the player who caused the cue instead of the player it plays on, such as for landing a critical hit. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera")
    bool bShakeSource = false;

    /** Vibration for one player's controller. Leave it empty to skip vibration. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Controller")
    TSoftObjectPtr<UForceFeedbackEffect> Rumble;

    /** Vibrate for the player who caused the cue instead of the player it plays on. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Controller")
    bool bRumbleSource = false;

    /** How far players see it on an NPC, in cm. Zero uses the world's FX distance. Raising it sends the cue to more players. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cue", meta = (ClampMin = "0", Units = "cm"))
    float ViewDistance = 0.f;

    /** What happened, seen by one player. */
    struct FScene {
        FVector Location = FVector::ZeroVector;
        FVector Normal = FVector::ZeroVector;
        /** The body it plays on. Null for an NPC, whose body can be gone already. */
        AActor *Body = nullptr;
        AActor *Instigator = nullptr;
        /** The viewer is the character it plays on. */
        bool bTarget = false;
        /** The viewer caused it. */
        bool bSource = false;
        /** Keep the particles until Stop. */
        bool bHeld = false;
    };

    /** Plays it for a local player and returns the particles, if there are any. */
    UNiagaraComponent *Play(APlayerController &Viewer, const FScene &Scene) const;
    /** Plays a character's cue for this machine's player. */
    static UNiagaraComponent *Play(const FGameplayTag &Cue, AActor &Body, const FMythicCueParameters &Parameters, bool bHeld = false);
    /** Lets held particles fade. A beam between two characters disappears at once. */
    void Stop(UNiagaraComponent &Particles) const;

    /** Everything the cue needs in memory before it can play. */
    void AppendAssets(TArray<FSoftObjectPath> &Out) const;

    virtual FPrimaryAssetId GetPrimaryAssetId() const override;
#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(class FDataValidationContext &Context) const override;
    virtual void PostEditChangeProperty(FPropertyChangedEvent &Event) override;
#endif
};
