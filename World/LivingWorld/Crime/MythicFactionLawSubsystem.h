#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "World/LivingWorld/Crime/MythicFactionLawTypes.h"
#include "MythicFactionLawSubsystem.generated.h"

class AMythicPlayerState;
class UMythicFactionDatabase;
class UMythicQuestDefinition;
class UMythicReputation;

UCLASS()
class MYTHIC_API UMythicFactionLawSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    /** Issues a formal enlistment or temporary attachment. A named target narrows the order to that individual. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World|Faction Law")
    bool IssuePlayerServiceOrder(const FMythicEntityId &Issuer, AMythicPlayerState *Player, FGameplayTag OpposingFaction,
                                 EMythicFactionServiceKind ServiceKind, float DurationSeconds,
                                 const FMythicEntityId &DesignatedTarget);

    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World|Faction Law")
    bool RevokePlayerServiceOrder(const FMythicEntityId &Issuer, AMythicPlayerState *Player);

    /** Grants a specific mission action while this exact quest is active in the player's journal. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World|Faction Law")
    bool GrantMissionExemption(const FMythicEntityId &Issuer, AMythicPlayerState *Player, const UMythicQuestDefinition *Quest,
                               FGameplayTag Action, float DurationSeconds, FGameplayTag TargetFaction,
                               const FMythicEntityId &DesignatedTarget);

    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Living World|Faction Law")
    int32 RevokeMissionExemptions(const FMythicEntityId &Issuer, AMythicPlayerState *Player, const UMythicQuestDefinition *Quest);

    TOptional<double> IssueQuestAuthorization(const FMythicEntityId &Issuer, AMythicPlayerState *Player,
                                              const UMythicQuestDefinition &Quest);
    void EndQuestAuthorization(AMythicPlayerState *Player, const UMythicQuestDefinition &Quest);
    TOptional<double> GetQuestAuthorizationDeadline(const AMythicPlayerState *Player, const UMythicQuestDefinition &Quest) const;
    bool HasQuestAuthorization(const AMythicPlayerState *Player, const UMythicQuestDefinition &Quest) const {
        return GetQuestAuthorizationDeadline(Player, Quest).IsSet();
    }

    /** What every faction with a say makes of an act. UMythicActionEventSubsystem asks this once for each act. */
    FMythicFactionLawDecision Evaluate(const FMythicFactionLawContext &Context) const;

    /** The faction that a player serves under an order, whose officer they are for as long as it lasts. */
    FMythicFactionId FindService(const FMythicEntityId &Player) const;

private:
#if WITH_AUTOMATION_WORKER
    friend class FMythicFactionLawRulingsTest;
#endif

    struct FServiceOrder {
        uint64 Id = 0;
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
        uint64 Id = 0;
        TWeakObjectPtr<const UMythicQuestDefinition> Quest;
        FMythicFactionId Faction;
        FGameplayTag Action;
        FMythicFactionId TargetFaction;
        FMythicEntityId DesignatedTargetId;
        double ExpiresAt = 0.0;
        FGameplayTag TargetRole;
    };

    struct FPlayerGrants {
        TOptional<FServiceOrder> Order;
        TArray<FMissionExemption> Missions;
        bool IsEmpty() const { return !Order && Missions.IsEmpty(); }
    };

    struct FScopedMissionFact {
        FMythicFactionId Faction;
        const UMythicQuestDefinition *Quest;
        FStringView NarrativeId;
        uint64 Id = 0;
    };

    struct FScope {
        const FServiceOrder *Order = nullptr;
        TArray<FScopedMissionFact, TInlineAllocator<4>> Missions;
    };

    void PruneGrants(const FMythicEntityId &Player, double Now);
    FScope ResolveScope(const AMythicPlayerState *Player, const FMythicFactionLawContext &Context) const;
    static FMythicFactionId ResolveCommand(const UMythicFactionDatabase &Factions, FMythicFactionId Territory,
        const FServiceOrder *&Order, TConstArrayView<FScopedMissionFact> Missions);

    static FMythicFactionLawDecision EvaluateRules(const FMythicFactionLawContext &Context,
        TConstArrayView<FMythicFactionLawRule> Rules, const UMythicFactionDatabase *Factions, const FServiceOrder *Order,
        const FGameplayTagContainer &ActorFacts = {}, TConstArrayView<FScopedMissionFact> Missions = {},
        const UMythicReputation *Reputation = nullptr);

    TMap<FMythicEntityId, FPlayerGrants> Grants;
    uint64 LastGrantId = 0;
};
