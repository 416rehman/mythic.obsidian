// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "MythicAwardReading.generated.h"

struct FMythicHudNotice;
class UMythicUnlockRule;

UENUM()
enum class EMythicAwardMark : uint8 {
    Achievement,
    Proficiency,
    Item,
    Title,
    Recipe,
    Rune,
    Ability,
    Modifier,
    Cosmetic
};

/** Each player reads the same grant in their own language and units. */
struct MYTHIC_API FMythicAwardReading {
    FText Title;
    FText Rank;
    FText Detail;
    TSoftObjectPtr<UTexture2D> Icon;
    FSoftObjectPath Portrait;
    FProficiencyGrantPreview Grant;
    EMythicAwardMark Mark = EMythicAwardMark::Achievement;
    bool bMajor = true;

    explicit FMythicAwardReading(const FMythicHudNotice &Notice);

private:
    void ReadRule(const UMythicUnlockRule &Rule, int32 Capacity);
};
