// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"

class APlayerController;
class UMythicItemInstance;

/** The socket filter shares its stacks with the other categories so that transfers use the real slots. */
struct MYTHIC_API FMythicGemSelection {
    static FGameplayTag GetGemType(const UMythicItemInstance *Item, const UMythicItemInstance *Host = nullptr);
    static void CollectGems(const APlayerController *PC, TArray<UMythicItemInstance *> &OutGems,
                            FGameplayTag Restriction = {}, const UMythicItemInstance *Host = nullptr);
    static bool CanSet(const UMythicItemInstance *Item, int32 Index, FGameplayTag Gem);
    static TArray<int32> Destinations(const UMythicItemInstance *Item, FGameplayTag Gem);
};
