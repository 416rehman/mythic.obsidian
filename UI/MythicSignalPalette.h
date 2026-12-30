// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "MythicSignalPalette.generated.h"

enum class EMythicPingIntent : uint8;

UENUM(BlueprintType)
enum class EMythicSignalRole : uint8 {
    Harm,
    Recovery,
    Ward,
    Ally,
    Danger
};

/** Local interface ink. A null palette preserves the individual colours supplied by the game. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSignalPalette {
    GENERATED_BODY()

    /** Colour for damage, healing, protection, allies and danger. Omit a role to keep its original colour. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Signals")
    TMap<EMythicSignalRole, FLinearColor> Marks;

    /** Colours of item slots and notices from Common to Mythic. Missing tiers keep their original colour. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Signals")
    TArray<FLinearColor> Ranks;

    static int32 Selected();
    static const FMythicSignalPalette *Find(int32 Choice);
    static FLinearColor Signal(EMythicSignalRole Role, FLinearColor Authored);
    static FLinearColor Rank(int32 Tier, FLinearColor Authored);
    static FSlateBrush PartyMark(EMythicPingIntent Intent, const FSlateBrush &Artwork);

    FLinearColor Ink(EMythicSignalRole Role, FLinearColor Authored) const;
    FLinearColor Grade(int32 Tier, FLinearColor Authored) const;
};
