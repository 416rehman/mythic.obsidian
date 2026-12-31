// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ProficiencyAward.generated.h"

struct FMilestone;
struct FMythicRewardReceipt;

/** The owner receives indices in the authored track. Grant text and art stay local. */
USTRUCT()
struct FProficiencyAward {
    GENERATED_BODY()

    UPROPERTY()
    int32 Level = 0;

    /** INDEX_NONE marks the level itself, which comes before any special grants. */
    UPROPERTY()
    int32 Grant = INDEX_NONE;

    /** Quantity delivered. For a level, zero means the stat gain failed and must stay off the notice. */
    UPROPERTY()
    int32 Count = 0;

    UPROPERTY()
    bool bDroppedNearby = false;

    static void Record(TArray<FProficiencyAward> &Out, int32 First, const FMilestone &Step,
        int32 Index, const FMythicRewardReceipt &Receipt);
};
