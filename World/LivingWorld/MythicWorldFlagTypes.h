#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicWorldFlagTypes.generated.h"

/** What makes the world raise a flag by itself, and what takes it down again. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicWorldFlagRule {
    GENERATED_BODY()

    /** The flag that encounters, plots and stories can wait for. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Flag", meta = (Categories = "World.Flag"))
    FGameplayTag Flag;

    /** Events that raise it for the faction they happen to. A tag also covers the tags below it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Flag", meta = (Categories = "LivingWorld.Event,World.Event"))
    FGameplayTagContainer RaisedBy;

    /** Events that end it for that faction. The flag stays up until it has ended for every faction. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Flag", meta = (Categories = "LivingWorld.Event,World.Event"))
    FGameplayTagContainer ClearedBy;
};

/** One reason why a flag is up. */
USTRUCT()
struct FMythicRaisedWorldFlag {
    GENERATED_BODY()

    UPROPERTY()
    FGameplayTag Flag;

    /** The faction it is about, or none for a flag that a story raised. */
    UPROPERTY()
    FMythicFactionId Faction;

    bool operator==(const FMythicRaisedWorldFlag &Other) const { return Flag == Other.Flag && Faction == Other.Faction; }
};
