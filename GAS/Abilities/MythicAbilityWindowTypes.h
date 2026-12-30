#pragma once
#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "GAS/Combat/MythicReactionPath.h"
#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicAbilityWindowTypes.generated.h"

/** The owner receives a reason, never the identity or position of an invalid target. */
UENUM()
enum class EMythicSkillRefusal : uint8 {
    None, Unavailable, AlreadyActive, Cooldown, Stamina, Health, MissingItem, NoTarget, Blocked
};

UENUM(BlueprintType)
enum class EMythicAbilityIntent : uint8 { Self, Ground, Hostile, Party };
UENUM(BlueprintType)
enum class EMythicAbilityWindowEnd : uint8 { NaturalExpiry, Released, Completed, Cancelled, AvatarLost, Invalidated };

USTRUCT(BlueprintType)
struct FMythicAbilityHealResult {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly) float Attempted = 0;
    UPROPERTY(BlueprintReadOnly) float Gained = 0;
    UPROPERTY(BlueprintReadOnly) float Unused = 0;
};

/** Opaque server target for an ability window. A Mass row keeps its serial and identity across callbacks. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicAbilityRecipient {
    GENERATED_BODY()

    FMythicAbilityRecipient() = default;
    explicit FMythicAbilityRecipient(AActor *Target);
    explicit FMythicAbilityRecipient(const struct FMythicCombatQueryHit &Hit);

    TWeakObjectPtr<AActor> Actor;
    FMassEntityHandle Entity;
    FMythicEntityId Id;

    bool IsMass() const { return Entity.IsSet() && Id.IsValid(); }
    bool operator==(const FMythicAbilityRecipient &Other) const {
        if (Id.IsValid() || Other.Id.IsValid()) return Id == Other.Id;
        return Actor == Other.Actor;
    }
    friend uint32 GetTypeHash(const FMythicAbilityRecipient &Target) {
        return Target.Id.IsValid() ? GetTypeHash(Target.Id) : GetTypeHash(Target.Actor);
    }
    bool Precedes(const FMythicAbilityRecipient &Other) const;
};

template <>
struct TStructOpsTypeTraits<FMythicAbilityRecipient> : TStructOpsTypeTraitsBase2<FMythicAbilityRecipient> {
    enum { WithIdenticalViaEquality = true };
};

USTRUCT(BlueprintType)
struct FMythicAbilityQuery {
    GENERATED_BODY()
    UPROPERTY(EditAnywhere,BlueprintReadWrite) float Radius = 500;
    UPROPERTY(EditAnywhere,BlueprintReadWrite) float AngleDegrees = 360;
    /** Use yaw for the cone angle while retaining full three-dimensional range and line of sight. */
    UPROPERTY(EditAnywhere,BlueprintReadWrite) bool bHorizontalArc = false;
    /** Number of distinct recipients for this action. Zero reaches everyone eligible. A higher positive count adds targets in rank order. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0"))
    int32 MaxTargets = 0;
    UPROPERTY(EditAnywhere,BlueprintReadWrite) bool bParty = false;
    UPROPERTY(EditAnywhere,BlueprintReadWrite) bool bRequireLOS = true;
    UPROPERTY(EditAnywhere,BlueprintReadWrite) bool bLowestHealthFirst = false;
    UPROPERTY(EditAnywhere,BlueprintReadWrite) bool bPrioritizeSelf = false;
};

USTRUCT(BlueprintType)
struct FMythicAbilitySignal {
    GENERATED_BODY()
    /** Raw observations have no causal effect context and cannot originate offensive child actions. */
    bool bHasReactionLineage = true;
    FMythicReactionPath Reactions;
    UPROPERTY(BlueprintReadOnly) FName Name;
    UPROPERTY(BlueprintReadOnly) TObjectPtr<AActor> Source;
    UPROPERTY(BlueprintReadOnly) TObjectPtr<AActor> Target;
    /** Server identity survives removal of the defeated character's body. */
    UPROPERTY(BlueprintReadOnly) FMythicEntityId TargetId;
    UPROPERTY(BlueprintReadOnly) TObjectPtr<AActor> Actor;
    UPROPERTY(BlueprintReadOnly) FVector Location = FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly) FVector PreviousLocation = FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly) float Magnitude = 0;
    UPROPERTY(BlueprintReadOnly) bool bCritical = false;
    UPROPERTY(BlueprintReadOnly) bool bDirectWeapon = false;
    UPROPERTY(BlueprintReadOnly) FGameplayTag Origin;
    UPROPERTY(BlueprintReadOnly) int32 Generation = 0;
    UPROPERTY(BlueprintReadOnly) FGuid ActivationId;
    /** The protected party member, even when there is no actor to put in Target. */
    UPROPERTY(BlueprintReadOnly) FMythicAbilityRecipient ShieldRecipient;
    UPROPERTY(BlueprintReadOnly) FGuid ShieldHandle;
    UPROPERTY(BlueprintReadOnly) FGuid Receipt;
};

struct FMythicOwnedShieldAbsorption {
    FGuid Handle;
    float Amount = 0;
};
