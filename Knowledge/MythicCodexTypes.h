
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "GAS/MythicTags_GAS.h"
#include "Knowledge/MythicTags_Knowledge.h"
#include "MythicCodexTypes.generated.h"

UENUM(BlueprintType)
enum class EMythicCodexTier : uint8 {
    Unknown,
    Sighted,
    Basic,
    Full
};

USTRUCT(BlueprintType)
struct FMythicBestiaryRecord {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadWrite, Category = "Knowledge|Bestiary")
    FGameplayTag Key;

    UPROPERTY(BlueprintReadWrite, Category = "Knowledge|Bestiary")
    int32 KillCount = 0;

    UPROPERTY(BlueprintReadWrite, Category = "Knowledge|Bestiary")
    bool bEncountered = false;
};

struct FMythicBestiaryRules {
    static EMythicCodexTier TierForKills(int32 Kills, bool bEncountered, int32 T1, int32 T2) {
        T1 = FMath::Max(1, T1);
        T2 = FMath::Max(T1, T2);
        if (Kills >= T2) {
            return EMythicCodexTier::Full;
        }
        if (Kills >= T1) {
            return EMythicCodexTier::Basic;
        }
        if (bEncountered || Kills > 0) {
            return EMythicCodexTier::Sighted;
        }
        return EMythicCodexTier::Unknown;
    }

    static bool RevealsResistances(EMythicCodexTier Tier) {
        return Tier == EMythicCodexTier::Full;
    }

    static FGameplayTag MakeBestiaryKeyFromOwnedTags(const FGameplayTagContainer &OwnedTags) {
        for (const FGameplayTag &Tag : OwnedTags) {
            if (Tag != CODEX_BESTIARY_ROOT && Tag.MatchesTag(CODEX_BESTIARY_ROOT)) return Tag;
        }

        if (OwnedTags.HasTag(AI_KIND_CREATURE)) {
            return CODEX_BESTIARY_CREATURE_GENERIC.GetTag();
        }
        if (OwnedTags.HasTag(AI_KIND_HUMANOID)) {
            return CODEX_BESTIARY_HUMANOID_GENERIC.GetTag();
        }
        return FGameplayTag();
    }
};
