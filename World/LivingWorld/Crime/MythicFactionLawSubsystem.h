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

    TOptional<double> IssueQuestAuthorization(AMythicNPCCharacter *Issuer, AMythicPlayerState *Player,
                                              const UMythicQuestDefinition &Quest);
    void EndQuestAuthorization(AMythicPlayerState *Player, const UMythicQuestDefinition &Quest);
    TOptional<double> GetQuestAuthorizationDeadline(const AMythicPlayerState *Player, const UMythicQuestDefinition &Quest) const;
    bool HasQuestAuthorization(const AMythicPlayerState *Player, const UMythicQuestDefinition &Quest) const {
        return GetQuestAuthorizationDeadline(Player, Quest).IsSet();
    }

    FMythicFactionLawDecision Evaluate(const FMythicFactionLawContext &Context) const;

    /** Returns false and leaves OutDecision untouched for an unchanged assault. Kills always use Evaluate. */
    bool EvaluateAssaultIfChanged(const AMythicPlayerState &Player, const FMythicAssaultLawInput &Input,
                                  FMythicAssaultLawState &State, FMythicFactionLawDecision &OutDecision) const;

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

    struct FGrantCounts {
        int32 Orders = 0;
        int32 Missions = 0;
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

    FGrantCounts PruneGrants(double Now);
    FScope ResolveScope(const AMythicPlayerState *Player, const FString *Key, const FMythicFactionLawContext &Context) const;
    static FMythicFactionId ResolveCommand(const UMythicFactionDatabase &Factions, FMythicFactionId Territory,
        const FServiceOrder *&Order, TConstArrayView<FScopedMissionFact> Missions);

    static FMythicFactionLawDecision EvaluateRules(const FMythicFactionLawContext &Context,
        TConstArrayView<FMythicFactionLawRule> Rules, const UMythicFactionDatabase *Factions, const FServiceOrder *Order,
        const FGameplayTagContainer &ActorFacts = {}, TConstArrayView<FScopedMissionFact> Missions = {});

    TMap<FString, FPlayerGrants> Grants;
    uint64 LastGrantId = 0;
};
