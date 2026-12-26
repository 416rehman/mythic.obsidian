
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MythicCemeteryRules.generated.h"

class UMythicContextActionDefinition;
class UMythicEntityIdentityDefinition;

USTRUCT(BlueprintType)
struct FMythicCemeteryConfig {
    GENERATED_BODY()

    /** NPC roles that receive a grave in the Cemetery even when nobody misses them, matched inclusively down the tag hierarchy. Everybody with a friend or relative gets a grave anyway. Adding a role also commemorates its loners, while clearing it relies on friends and the significance gate below. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cemetery|Notability", meta = (Categories = "NPC.Role"))
    FGameplayTagContainer NotableRoleTags;

    /** Minimum combat significance tier at or above which an NPC gets a grave in the Cemetery even when nobody misses them, nonnegative. Raise to reserve such graves for bosses or lower to memorialize lesser champions and fighters. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cemetery|Notability", meta = (ClampMin = "0.0"))
    float NotabilityGate = 0.0f;

    /** Centre-to-centre spacing in centimetres between adjacent graves inside a settlement Cemetery grid, above zero. Raise to spread headstones further apart or lower to pack plots more tightly. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cemetery|Layout", meta = (ClampMin = "1.0", Units = "cm"))
    float GraveSpacing = 0.0f;

    /** Maximum grave columns per row before the Cemetery wraps to a new row, at least one. Raise for wider yards or lower to lay out narrower cemetery strips. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cemetery|Layout", meta = (ClampMin = "1"))
    int32 GravesPerRow = 0;

    /** World offset in centimetres from a settlement origin where its Cemetery grid starts, placed beside towns. Change any axis to shift headstones away from settlement buildings and paths; unaligned wild deaths bury locally. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cemetery|Layout", meta = (Units = "cm"))
    FVector CemeteryAnchorOffset = FVector::ZeroVector;

    /** The name of a grave and, as its Stationary Mesh, the headstone that stands on it. The base material needs Used with Instanced Static Meshes. */
    UPROPERTY(EditAnywhere, Category = "Cemetery|Headstone")
    TSoftObjectPtr<UMythicEntityIdentityDefinition> Stone;

    /** The action that shows a player the epitaph. It sets the key, the range in centimeters and the line of sight. */
    UPROPERTY(EditAnywhere, Category = "Cemetery|Headstone")
    TSoftObjectPtr<UMythicContextActionDefinition> ReadAction;

    /** What an epitaph calls the dead when nobody knew their name. It takes the place of {name} in the line. */
    UPROPERTY(EditAnywhere, Category = "Cemetery|Headstone")
    FText Nameless;

#if WITH_EDITOR
    /** Says what a designer still has to fill in. */
    void FindProblems(TArray<FText>& Problems) const;
#endif
};

struct FMythicCemeteryRules {
    static bool IsNotableDeath(FGameplayTag RoleTag, float Significance, const FMythicCemeteryConfig &Config) {
        if (RoleTag.IsValid()) {
            for (const FGameplayTag &Notable : Config.NotableRoleTags) {
                if (Notable.IsValid() && RoleTag.MatchesTag(Notable)) {
                    return true;
                }
            }
        }
        return Significance >= Config.NotabilityGate;
    }

    static FVector ComputeGraveSlotOffset(int32 GraveIndex, float Spacing, int32 PerRow) {
        if (GraveIndex < 0) {
            GraveIndex = 0;
        }
        const int32 Row = (PerRow > 0) ? (GraveIndex / PerRow) : GraveIndex;
        const int32 Col = (PerRow > 0) ? (GraveIndex % PerRow) : 0;
        return FVector(static_cast<float>(Row) * Spacing, static_cast<float>(Col) * Spacing, 0.0f);
    }

    static int32 WorldDayForSeconds(double DeathTimeSeconds, double SecondsPerWorldDay) {
        if (SecondsPerWorldDay <= 0.0) {
            return 1;
        }
        const double Days = DeathTimeSeconds / SecondsPerWorldDay;
        return 1 + FMath::Max(0, FMath::FloorToInt(Days));
    }
};
