#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "World/LivingWorld/Senses/MythicSenses.h"
#include "World/LivingWorld/Social/MythicTieRules.h"
#include "MythicNpcAssignment.generated.h"

class UMythicContextActionDefinition;
class UMythicEntityIdentityDefinition;
class UObjectiveDefinition;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcAssignment {
    GENERATED_BODY()

    static bool IsAdditionalTrait(FGameplayTag Trait);
    double GetViewCosine() const { return FMath::Cos(FMath::DegreesToRadians(PeripheralVisionAngleDegrees)); }

    /** Select one unique leaf. Requests for its parent can draw any eligible assignment below it. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Assignment", meta = (Categories = "Npc.Trait.Assignment"))
    FGameplayTag Assignment;

    /** Localized title identifying this job in the catalog. Players see the public identity until they learn the NPC's name. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Assignment")
    FText Name;

    /** Occupation that supplies duties, initial possessions and combat training. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Assignment", meta = (Categories = "Npc.Role"))
    FGameplayTag Role;

    /** Starting allegiance. Choose a faction allowed by the role or leave empty for a practice target. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Assignment", meta = (Categories = "Faction"))
    FGameplayTag Faction;

    /** Cover and appearance a stranger sees. Choose a stationary mesh for a practice target. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Assignment")
    TSoftObjectPtr<UMythicEntityIdentityDefinition> PublicIdentityDefinition;

    /** Combat rank used for health, damage, affixes and rewards. Leave empty to inherit the kind's rank. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Combat", meta = (Categories = "AI.Tier"))
    FGameplayTag Tier;

    /** Optional bestiary page for this assignment. Leave empty for the kind's page. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Knowledge", meta = (Categories = "Codex.Bestiary"))
    FGameplayTag Bestiary;

    /** Additional traits read by Decision and combat while the NPC holds this assignment. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity", meta = (Categories = "Npc.Trait"))
    FGameplayTagContainer Traits;

    /** XP the holder has in each proficiency, by its progress stat. Raising it lets them do harder work and strengthens stats that grow with level. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Combat", meta = (ClampMin = "0"))
    TMap<FMythicStat, float> Proficiencies;

    /** Detection distance in centimetres. Set both radii to zero to inherit the kind's senses. Raise to notice more distant opponents. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Perception", meta = (ClampMin = "0", Units = "cm"))
    float SightRadius = 0.f;

    /** Distance in centimetres before losing an opponent. Must cover Sight Radius. Raise for longer pursuit. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Perception", meta = (ClampMin = "0", Units = "cm"))
    float LoseSightRadius = 0.f;

    /** Half of the horizontal sight cone, from 0 to 180 degrees. A wider cone lets the NPC notice movement behind its shoulders. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Perception", meta = (ClampMin = "0", ClampMax = "180", Units = "deg"))
    float PeripheralVisionAngleDegrees = 90.f;

    /** How this job sees in the dark and in bad weather, and how well it hears. Curves left empty come from the kind. Hearing multiplies that of the kind. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Perception")
    FMythicSenses Senses;

    /** Signed points added to diplomacy for each faction. Positive values favour trust and negative values favour hostility. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Relations", meta = (Categories = "Faction"))
    TMap<FGameplayTag, float> AffiliationOverrides;

    /** Willingness to fight each faction from zero to one. Raising it favours fighting over retreat. Leave empty for normal judgement. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Relations", meta = (Categories = "Faction"))
    TMap<FGameplayTag, float> FlightOrFightOverrides;

    /** Allow this NPC to leave their post and travel with a player. Turn off for a permanent duty. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Relations")
    bool bCanJoinParty = true;

    /** Tags a recruiter needs in addition to standing. Leave empty to require standing alone. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Relations")
    FGameplayTagContainer TagsRequiredToRecruit;

    /** Family, friends and rivals that this person has from the start, by their assignments. They mourn, help and tell each other the news. Leave it empty to follow the rules of the role or the settlement alone. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Relations")
    TArray<FMythicAuthoredTie> Ties;

    /** Named speaker for dialogue, talk objectives and deliveries. Leave empty to use the role and faction. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Dialogue")
    FGameplayTag QuestNpcTag;

    /** Optional objective offered when a player talks to this NPC. The tracker checks prerequisites and previous offers. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Dialogue")
    TObjectPtr<UObjectiveDefinition> QuestOffer;

    /** Stationary target with no faction. At zero health the target refills without death, credit or rewards. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Practice")
    bool bPracticeTarget = false;

    /** Read action offered to viewers in range. The action supplies the input and focus rules. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Practice", meta = (EditCondition = "bPracticeTarget"))
    TObjectPtr<UMythicContextActionDefinition> ReadAction;

    /** Short localized reminder displayed to the viewer who chooses Read. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Practice", meta = (EditCondition = "bPracticeTarget"))
    FText PracticeInstructions;
};
