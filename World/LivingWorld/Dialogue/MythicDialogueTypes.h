
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Engine/DataAsset.h"
#include "MythicDialogueTypes.generated.h"

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicDialogueTemplate {
    GENERATED_BODY()

    /** Unique tag identifying this template for cross-referencing */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (Categories = "NPC.Dialogue"))
    FGameplayTag TemplateTag;

    /** NPC role required to use this template (empty = any role) */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (Categories = "NPC.Role"))
    FGameplayTag RequiredRole;

    /** Faction tag required (empty = universal for all factions) */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (Categories = "Faction"))
    FGameplayTag RequiredFaction;

    /** The speaker only says this while they remember one of these, whether they saw it, heard of it or found a body. The text can name it with
     * {recent_event}. Leave it empty for a line that fits at any time. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (Categories = "LivingWorld,World.Event"))
    FGameplayTagContainer Remembers;

    /** Turn on for a line about something that the listening player did. The speaker has to know that it was them, by seeing their face or being told. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    bool bAboutListener = false;

    /** Moral axis filter — template only valid when the relevant pressure channel is active */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    uint8 MoralAxisFilter = 0xFF; // 0xFF = any axis

    /** Minimum severity required for this template to be eligible */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    uint8 MinSeverity = 0;

    /** Maximum severity allowed (0xFF = no cap) */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    uint8 MaxSeverity = 0xFF;

    /**
     * Template text with variable placeholders.
     * Variables: {faction_name}, {recent_event}, {player_reputation_descriptor},
     * {npc_name}, {settlement_name}, {speaker_mood}, {target_name}
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    FText DialogueText;

    /** Priority when multiple templates match — higher wins */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0", ClampMax = "100"))
    int32 Priority = 50;

    /** Is this a companion commentary template? (triggered by player actions) */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    bool bIsCompanionCommentary = false;

    /**
     * For companion commentary: moral severity threshold above which this comment fires.
     * The companion comments when the player's action scores above this on their moral surface.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float CommentaryMoralThreshold = 0.5f;
};

UCLASS(BlueprintType, Const)
class MYTHIC_API UMythicNpcDialogueDefinition : public UPrimaryDataAsset {
    GENERATED_BODY()

public:
    /** Line and eligibility rules used when choosing a greeting or reacting to a companion's actions. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Dialogue", meta = (ShowOnlyInnerProperties))
    FMythicDialogueTemplate Dialogue;

    static const FPrimaryAssetType PrimaryAssetType;
    virtual FPrimaryAssetId GetPrimaryAssetId() const override;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
