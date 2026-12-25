#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Narrative/MythicStoryCondition.h"
#include "Rewards/RewardBase.h"
#include "MythicSecretTypes.generated.h"

UENUM(BlueprintType)
enum class EMythicSecretTrigger : uint8 {
    Location UMETA(DisplayName = "Location (enter volume)"),
    Interact UMETA(DisplayName = "Interact (pull/examine)"),
};

USTRUCT(BlueprintType)
struct FMythicSecretDef {
    GENERATED_BODY()

    // Stable designer id — used only for logs / identification. Not gameplay state (the FoundTag is the persisted latch).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Secret")
    FName SecretId;

    // Precondition over the finder's OWNED story tags. Empty (default) = ungated ("anyone standing here finds it"). Author
    // a prior secret's FoundTag in RequireAll to build an ordered CHAIN/ritual; author a quest/faction tag to interleave
    // with the narrative graph. Evaluated by the shared FMythicStoryCondition::Evaluate.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Secret")
    FMythicStoryCondition RequireCondition;

    /** Story tag saved on the finder. Required for per-character examination. Leave empty only for a shared one-shot or a session-only volume. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Secret")
    FGameplayTag FoundTag;

    /** The line the finder reads on screen, such as what gave way or what lies here. Empty shows the Secret Found Text from Mythic Knowledge. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Secret")
    FText FoundText;

    // What the finder receives — the SAME reward struct quests/dig-sites use. Any subset (XP/item/loot/ability/attribute/
    // renown/paragon) or none. Delivered private + at player level, dropped at the reveal location.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Secret")
    FRewardsToGive Rewards;

    // OPTIONAL codex/glossary term this find discovers (ServerDiscoverTerm — idempotent). A lore secret unlocks a page.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Secret")
    FGameplayTag LoreTermTag;

    // OPTIONAL story tag stamped on reveal for an ACHIEVEMENT/unlock rule to consume (ServerSetStoryTag). Distinct from
    // FoundTag so a secret can drive an achievement without also being the latch (or vice-versa), though FoundTag alone
    // already feeds the achievement engine via OnStoryTagEarned.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Secret")
    FGameplayTag AchievementStoryTag;

    // OPTIONAL override for the reveal cue. UNSET = the default GameplayCue.World.SecretRevealed. Firing it is a safe
    // no-op until content authors a matching GameplayCueNotify (VFX/SFX/camera-shake).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Secret")
    FGameplayTag RevealCueTag;
};

struct FMythicSecretRules {
    static bool CanExamine(const FMythicSecretDef &Secret, bool bOneShot, bool bConsumed) {
        return bOneShot ? !bConsumed : Secret.FoundTag.IsValid();
    }

    static bool CanReveal(bool bAlreadyFound, const FMythicStoryCondition &Cond, const FGameplayTagContainer &OwnedTags) {
        if (bAlreadyFound) {
            return false;
        }
        return FMythicStoryCondition::Evaluate(Cond, OwnedTags);
    }
};
