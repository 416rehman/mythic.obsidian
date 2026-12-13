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

    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "Faction"))
    FGameplayTag IssuerFaction;

    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "Faction"))
    FGameplayTag TargetFaction;

    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "NPC.Role"))
    FGameplayTag TargetRole;

    UPROPERTY(EditAnywhere, Category = "Faction Law")
    EMythicFactionServiceKind ServiceKind = EMythicFactionServiceKind::None;

    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (ClampMin = "1.0"))
    float DurationSeconds = 0.0f;

    /** Each exact action receives a mission grant restricted to TargetFaction and TargetRole. */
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

    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "Faction"))
    FGameplayTag JusticeFaction;

    UPROPERTY(EditAnywhere, Category = "Faction Law")
    FGameplayTag Action;

    UPROPERTY(EditAnywhere, Category = "Faction Law")
    EMythicFactionLawAuthority Authority = EMythicFactionLawAuthority::Territory;

    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "Faction"))
    FGameplayTag TargetFaction;

    UPROPERTY(EditAnywhere, Category = "Faction Law", meta = (Categories = "NPC.Role"))
    FGameplayTag TargetRole;

    /** Optional current relationship of the ruling faction toward the target's faction. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    EMythicFactionLawRelation Relation = EMythicFactionLawRelation::Any;

    UPROPERTY(EditAnywhere, Category = "Faction Law")
    EMythicFactionLawServiceCombatant ServiceCombatant = EMythicFactionLawServiceCombatant::Any;

    /** Applies only to the individual named in an active service order. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    bool bRequiresDesignatedTarget = false;

    /** Each tag must be present among the authority-confirmed action facts. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    FGameplayTagContainer RequiredFactsAll;

    /** Condition over the current authority's confirmed action facts. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    FGameplayTagQuery RequiredFacts;

    /** Requires an active grant for this exact player quest, action, and target scope. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    TSoftObjectPtr<UMythicQuestDefinition> RequiredMission;

    /** Stable quest ID for an imported narrative quest. */
    UPROPERTY(EditAnywhere, Category = "Faction Law")
    FString RequiredMissionId;

    UPROPERTY(EditAnywhere, Category = "Faction Law")
    EMythicFactionLawVerdict Verdict = EMythicFactionLawVerdict::Crime;

    /** None uses the incoming action's existing crime grade. */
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
