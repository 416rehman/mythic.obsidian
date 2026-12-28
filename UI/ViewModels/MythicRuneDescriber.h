// Copyright Stellar Games. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "MythicRuneDescriber.generated.h"

class UMythicAchievementSet;
class UMythicRuneComponent;
class UMythicRuneDefinition;
class UMythicUnlockRuleSet;

/**
 * Turns a rune's authored text into what the picker and the socket tip draw, so the numbers a designer tunes on the
 * definition are the numbers the player reads. Nothing here is typed twice.
 */
UCLASS()
class MYTHIC_API UMythicRuneDescriber : public UBlueprintFunctionLibrary {
    GENERATED_BODY()

public:
    /**
     * Show the possible effect until first equip and the owner's saved roll afterwards. A
     * placeholder the rune does not roll is left as written, so a typo reads on screen instead of vanishing.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|Runes")
    static FText DescribeBehaviour(const UMythicRuneDefinition *Rune, const UMythicRuneComponent *Owner);

    /**
     * The named achievement and its task for this position. When the rule cannot be resolved,
     * leave the lock in place without exposing internal names.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|Runes")
    static FText DescribeSealedSocket(int32 SlotIndex, const UMythicUnlockRuleSet *Rules,
                                      const UMythicAchievementSet *Achievements, FText &OutDeedName);

    /** "Unlock.Rule.RuneSlot{N+1}", the naming contract the unlock rules already follow. */
    static FString SocketRuleId(int32 SlotIndex);
};
