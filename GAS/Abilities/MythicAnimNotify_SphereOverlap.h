
#pragma once

#include "Animation/AnimNotifies/AnimNotify.h"
#include "CollisionQueryParams.h"
#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MythicAnimNotify_SphereOverlap.generated.h"

struct FMythicWeaponHitSample;

/** One point in the local-space sweep of an authorized attack section. */
UCLASS(NotBlueprintable, meta = (DisplayName = "Mythic Sphere Overlap"))
class MYTHIC_API UMythicAnimNotify_SphereOverlap final : public UAnimNotify {
    GENERATED_BODY()

public:
    /** Local-space offset from the attacker used as the center of the authoritative overlap sphere. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hitbox",
              meta = (ToolTip = "Local-space offset from the attacker used as the overlap-sphere center."))
    FVector HitboxLocationOffset = FVector::ZeroVector;

    /** Radius in centimetres of the authoritative overlap sphere; zero disables the notify. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hitbox",
              meta = (ClampMin = "0.0",
                      ToolTip = "Radius in centimetres of the authoritative overlap sphere. Zero disables the notify."))
    float HitboxRadius = 100.0f;

    /** Exact gameplay-event tag raised on the attacker's ASC; an empty tag disables the notify. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hitbox",
              meta = (ToolTip = "Exact gameplay-event tag raised on the attacker's ASC. Empty disables the notify."))
    FGameplayTag SendToEventWithTag;

    /** Section limit across all samples. Zero keeps every distinct target. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hitbox",
              meta = (ClampMin = "0",
                      ToolTip = "Distinct targets for this swing, nearest first at each sample. Zero allows all contacts."))
    int32 MaxTargets = 0;

    virtual void Notify(USkeletalMeshComponent *MeshComp, UAnimSequenceBase *Animation,
                        const FAnimNotifyEventReference &EventReference) override;

    FMythicWeaponHitSample Sweep(const FTransform &Frame, const UMythicAnimNotify_SphereOverlap *Previous) const;

    /** Returns whether serialized query data is finite and safe to execute at runtime. */
    static bool IsRuntimeQueryConfigurationValid(
        float Radius, const FVector &LocationOffset, int32 TargetCap);

    /** Builds the one canonical melee object mask, including the resource ISMs' Destructible object channel. */
    static FCollisionObjectQueryParams BuildRuntimeObjectQueryParams();


    /** Drops hits the session rules refuse for this attacker, so a swing never targets what it could not hurt. */
    static void RemoveRefusedTargets(TArray<FHitResult> &Hits, const AActor *Attacker);
};
