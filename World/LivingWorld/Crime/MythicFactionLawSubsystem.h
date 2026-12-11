#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/LivingWorld/Crime/MythicFactionLawTypes.h"
#include "MythicFactionLawSubsystem.generated.h"

class AMythicNPCCharacter;
class AMythicPlayerState;
class UMythicFactionDatabase;
class UMythicQuestDefinition;

UCLASS()
class MYTHIC_API UMythicFactionLawSubsystem : public UWorldSubsystem {
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject *Outer) const override;

    /** Issues a formal enlistment or temporary attachment. A named target narrows the order to that individual. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World|Faction Law")
    bool IssuePlayerServiceOrder(AMythicNPCCharacter *Issuer, AMythicPlayerState *Player, FGameplayTag OpposingFaction,
                                 EMythicFactionServiceKind ServiceKind, float DurationSeconds,
                                 AMythicNPCCharacter *DesignatedTarget = nullptr);

    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World|Faction Law")
    bool RevokePlayerServiceOrder(AMythicNPCCharacter *Issuer, AMythicPlayerState *Player);

    /** Grants a specific mission action while this exact quest is active in the player's journal. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World|Faction Law")
    bool GrantMissionExemption(AMythicNPCCharacter *Issuer, AMythicPlayerState *Player, const UMythicQuestDefinition *Quest,
                               FGameplayTag Action, float DurationSeconds, FGameplayTag TargetFaction,
                               AMythicNPCCharacter *DesignatedTarget = nullptr);

    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World|Faction Law")
    int32 RevokeMissionExemptions(AMythicNPCCharacter *Issuer, AMythicPlayerState *Player, const UMythicQuestDefinition *Quest);

    bool IssueQuestAuthorization(AMythicNPCCharacter *Issuer, AMythicPlayerState *Player, const UMythicQuestDefinition &Quest);
    void EndQuestAuthorization(AMythicPlayerState *Player, const UMythicQuestDefinition &Quest);
    bool HasQuestAuthorization(const AMythicPlayerState *Player, const UMythicQuestDefinition &Quest) const;

    FMythicFactionLawDecision Evaluate(const FMythicFactionLawContext &Context) const;

private:
#if WITH_AUTOMATION_WORKER
    friend class FMythicFactionLawRulingsTest;
#endif

    struct FServiceOrder {
        FMythicFactionId Faction;
        FMythicFactionId OpposingFaction;
        FMythicEntityId IssuerId;
        FMythicEntityId DesignatedTargetId;
        EMythicFactionServiceKind Kind = EMythicFactionServiceKind::None;
        double ExpiresAt = 0.0;
        FGameplayTag TargetRole;
        TWeakObjectPtr<const UMythicQuestDefinition> SourceQuest;
    };

    struct FMissionExemption {
        FString PlayerKey;
        TWeakObjectPtr<const UMythicQuestDefinition> Quest;
        FMythicFactionId Faction;
        FGameplayTag Action;
        FMythicFactionId TargetFaction;
        FMythicEntityId DesignatedTargetId;
        double ExpiresAt = 0.0;
        FGameplayTag TargetRole;
    };

    struct FScopedMissionFact {
        FMythicFactionId Faction;
        FSoftObjectPath Quest;
        FString NarrativeId;
    };

    static FMythicFactionLawDecision EvaluateRules(const FMythicFactionLawContext &Context,
        TConstArrayView<FMythicFactionLawRule> Rules, const UMythicFactionDatabase *Factions, const FServiceOrder *Order,
        const FGameplayTagContainer &ActorFacts = {}, TConstArrayView<FScopedMissionFact> Missions = {});

    TMap<FString, FServiceOrder> ServiceOrders;
    TArray<FMissionExemption> MissionExemptions;
};
