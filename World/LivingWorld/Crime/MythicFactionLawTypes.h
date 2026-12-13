#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "UObject/SoftObjectPtr.h"
#include "World/LivingWorld/Crime/CrimeTypes.h"
#include "MythicFactionLawTypes.generated.h"

class AMythicPlayerState;
class UMythicQuestDefinition;

UENUM(BlueprintType)
enum class EMythicFactionLawAuthority : uint8 {
    Territory,
    Command
};

UENUM(BlueprintType)
enum class EMythicFactionLawVerdict : uint8 {
    NotApplicable UMETA(Hidden),
    Allow,
    Crime
};

UENUM(BlueprintType)
enum class EMythicFactionServiceKind : uint8 {
    None UMETA(Hidden),
    Enlisted,
    Attached
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicQuestFactionAuthorization {
    GENERATED_BODY()

    /** Choose one faction that may issue the quest. Only a living member of that faction can grant its service or mission permissions. */
    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "Faction"))
    FGameplayTag IssuerFaction;

    /** Optional opposing faction. Select one for service or violence to prevent the quest from excusing acts against everyone. */
    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "Faction"))
    FGameplayTag TargetFaction;

    /** Optional target role. Selecting one narrows the quest to that exact role within its target faction. Leave empty to accept any role. */
    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "NPC.Role"))
    FGameplayTag TargetRole;

    /** Enlisted and Attached give the player one active order. None grants only the listed mission actions. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    EMythicFactionServiceKind ServiceKind = EMythicFactionServiceKind::None;

    /** Duration in world seconds, at least one. Raise to keep the order and mission permissions longer or lower to shorten the patrol deadline. */
    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (ClampMin = "1.0"))
    float DurationSeconds = 0.0f;

    /** Exact actions permitted by this quest. Each extra action consumes one mission exemption and widens what the issuing faction may excuse. */
    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "LivingWorld.Action"))
    FGameplayTagContainer MissionActions;

    bool IsConfigured() const { return IssuerFaction.IsValid(); }
};

UENUM(BlueprintType)
enum class EMythicFactionLawServiceCombatant : uint8 {
    Any,
    Required,
    Excluded
};

UENUM(BlueprintType)
enum class EMythicFactionLawRelation : uint8 {
    Any,
    Allied,
    Friendly,
    Neutral,
    Unfriendly,
    Hostile
};

UENUM(BlueprintType)
enum class EMythicFactionLawCrimeKind : uint8 {
    None,
    Theft,
    Trespass,
    ForbiddenMagic,
    Assault,
    Murder
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicFactionLawRule {
    GENERATED_BODY()

    /** Choose one ruling faction. Only this faction applies the verdict to witnessed actions in its territory or under its command. */
    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "Faction"))
    FGameplayTag JusticeFaction;

    /** Choose one exact action. An assault and a kill need separate rules, even when they belong to one incident. */
    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "LivingWorld.Action"))
    FGameplayTag Action;

    /** Territory judges the act at its location. Command judges the same act under a service order or mission without changing local law. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    EMythicFactionLawAuthority Authority = EMythicFactionLawAuthority::Territory;

    /** Optional faction of the target. Set one to narrow the verdict to that faction or clear it to include every faction. */
    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "Faction"))
    FGameplayTag TargetFaction;

    /** Optional target role. Set one to restrict the verdict to that exact role or clear it to include all roles. */
    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "NPC.Role"))
    FGameplayTag TargetRole;

    /** Current diplomatic stance of the ruling faction toward the target faction. Any keeps the verdict in force as alliances change. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    EMythicFactionLawRelation Relation = EMythicFactionLawRelation::Any;

    /** Required limits the rule to authorized military targets. Excluded protects that group from this rule. Any ignores combatant status. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    EMythicFactionLawServiceCombatant ServiceCombatant = EMythicFactionLawServiceCombatant::Any;

    /** Enable to restrict the verdict to the individual named by an active service order. Disable for rules that apply beyond a named target. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    bool bRequiresDesignatedTarget = false;

    /** Facts the authority must confirm together. Adding tags narrows the rule and removing them allows more incidents to match. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    FGameplayTagContainer RequiredFactsAll;

    /** Optional query over confirmed facts. Use it to combine alternatives or exclusions with all required tags. An empty query adds no restriction. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    FGameplayTagQuery RequiredFacts;

    /** Optional quest asset. Select one to require its active mission grant for this player, action and target. Clear it to remove the asset check. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    TSoftObjectPtr<UMythicQuestDefinition> RequiredMission;

    /** Optional imported quest identifier. Enter an exact ID to require its active mission grant or leave empty to skip this check. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    FString RequiredMissionId;

    /** Allow clears a charge for this authority only. Crime applies the selected offence when the act qualifies. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    EMythicFactionLawVerdict Verdict = EMythicFactionLawVerdict::Crime;

    /** Offence reported when this rule finds a crime. Choose one to replace the incoming grade or None to keep it. Allow ignores this field. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    EMythicFactionLawCrimeKind CrimeKind = EMythicFactionLawCrimeKind::None;
};

struct FMythicFactionLawContext {
    FGameplayTag ActionTag;
    FGameplayTagContainer ActionFacts;
    FMythicEntityId SubjectEntityId;
    FMythicCellCoord Cell;
    FMythicFactionId TerritorialFaction;
    FMythicFactionId TargetFaction;
    FGameplayTag TargetRole;
    EMythicCrimeKind DefaultCrimeKind = EMythicCrimeKind::None;
    FString PerpPlayerKey;
};

struct FMythicAssaultLawInput {
    FMythicEntityId SubjectEntityId;
    FMythicFactionId TargetFaction;
    FGameplayTag TargetRole;
    FMythicFactionId TerritorialFaction;
    FMythicCellCoord Cell;
    EMythicViolenceDisposition Disposition = EMythicViolenceDisposition::None;
    EMythicCrimeKind DefaultCrimeKind = EMythicCrimeKind::None;
};

/** Exact inputs last judged for one incident. A different member of the same group can be in the same legal scope. */
struct FMythicAssaultLawState {
private:
    friend class UMythicFactionLawSubsystem;

    struct FFacts {
        TWeakObjectPtr<const AMythicPlayerState> Player;
        uint32 CharacterRevision = 0;
        int32 Session = INDEX_NONE;
        uint64 Service = 0;
        FMythicCellCoord Cell;
        FMythicFactionId Target;
        FMythicFactionId Territory;
        FMythicFactionId Command;
        FGameplayTag TargetRole;
        FGameplayTag TargetTag;
        FGameplayTag TerritoryTag;
        FGameplayTag CommandTag;
        EMythicFactionLawRelation TerritoryRelation = EMythicFactionLawRelation::Any;
        EMythicFactionLawRelation CommandRelation = EMythicFactionLawRelation::Any;
        EMythicViolenceDisposition Disposition = EMythicViolenceDisposition::None;
        EMythicCrimeKind Grade = EMythicCrimeKind::None;
        bool bRegistered = false;
        bool bSubjectKnown = false;
        bool bTargetKnown = false;
        bool bDesignated = false;

        bool operator==(const FFacts &) const = default;
    };

    FFacts Facts;
    TArray<uint64> Missions;
    uint64 NarrativeRevision = 0;
    int32 StoryFactCount = 0;
    uint32 RuleRevision = 0;
    FGameplayTagContainer ActorFacts;
};

struct FMythicFactionLawRuling {
    FMythicFactionId Faction;
    FGameplayTagContainer Facts;
    EMythicFactionLawVerdict Verdict = EMythicFactionLawVerdict::NotApplicable;
    EMythicCrimeKind CrimeKind = EMythicCrimeKind::None;
    bool bMatchedAuthoredRule = false;
};

struct FMythicFactionLawDecision {
    FGameplayTag ActionTag;
    FMythicEntityId SubjectEntityId;
    FMythicCellCoord Cell;
    FMythicFactionLawRuling Territory;
    FMythicFactionLawRuling Command;
    EMythicFactionServiceKind ServiceKind = EMythicFactionServiceKind::None;
    bool bServiceTargetInScope = false;
    bool bAuthorizedServiceCombatant = false;
    bool bAuthorizedDesignatedTarget = false;
};
