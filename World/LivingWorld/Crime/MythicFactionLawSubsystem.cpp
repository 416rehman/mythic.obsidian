#include "World/LivingWorld/Crime/MythicFactionLawSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"

#include "AbilitySystemComponent.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "Mythic.h"
#include "Narrative/MythicNarrativeStateComponent.h"
#include "Narrative/MythicQuestDefinition.h"
#include "Narrative/MythicQuestJournalComponent.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

namespace {
bool HasMilitaryRole(FGameplayTag Role) {
    return Role.MatchesTag(TAG_NPC_ROLE_GUARD) || Role.MatchesTag(TAG_NPC_ROLE_SOLDIER);
}

bool IsViolentAction(FGameplayTag Action) {
    return Action.MatchesTag(TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK) || Action.MatchesTag(TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL);
}

const UMythicFactionDatabase *FindLawFactionDatabase(const UWorld *World) {
    const UGameInstance *GameInstance = World && World->GetNetMode() != NM_Client ? World->GetGameInstance() : nullptr;
    const UMythicLivingWorldSubsystem *LivingWorld = GameInstance ? GameInstance->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    return LivingWorld && LivingWorld->IsSystemActive() ? LivingWorld->GetFactionDatabase() : nullptr;
}

const UMythicCognitiveBrainComponent *FindLivingNpcBrain(const AMythicNPCCharacter *NPC, const UWorld *World) {
    if (!IsValid(NPC) || NPC->GetWorld() != World || !NPC->HasAuthority() || NPC->IsHidden()
        || NPC->IsA<AMythicCreatureCharacter>() || !NPC->GetNPCDataRef().EntityId.IsValid()
        || !NPC->LifeComponent || !NPC->LifeComponent->IsInitialized() || NPC->LifeComponent->IsDead()
        || NPC->LifeComponent->IsDowned() || NPC->LifeComponent->GetHealth() <= 0.0f) {
        return nullptr;
    }
    return NPC->FindComponentByClass<UMythicCognitiveBrainComponent>();
}

FString FindRegisteredPlayerKey(const AMythicPlayerState *Player, const UWorld *World) {
    if (!World || World->GetNetMode() == NM_Client || !IsValid(Player) || Player->GetWorld() != World || !Player->HasAuthority()) {
        return {};
    }
    const UMythicPlayerRegistrySubsystem *Registry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    const FString Key = Player->GetCanonicalPlayerKey();
    return Registry && !Key.IsEmpty() && Registry->GetPlayerStateForKey(Key) == Player ? Key : FString();
}

bool HasActiveQuest(const AMythicPlayerState &Player, const UMythicQuestDefinition *Quest) {
    const UMythicQuestJournalComponent *Journal = Player.GetQuestJournal();
    return IsValid(Quest) && Journal && Journal->GetQuestState(Quest) == EMythicQuestState::Active;
}

template <typename FVisit>
int32 VisitActorFacts(const UWorld &World, const AMythicPlayerState *Player, bool bIncludeStory, FVisit &&Visit) {
    const UGameInstance *GameInstance = World.GetGameInstance();
    if (const auto *Environment = GameInstance ? GameInstance->GetSubsystem<UMythicEnvironmentSubsystem>() : nullptr) {
        const FGameplayTag Time = Environment->GetDayTimeTag();
        if (Time.IsValid()) {
            Visit(Time);
            if (Time == Environment_Time_Night) {
                Visit(TAG_Law_Night);
            }
        }
    }
    if (!Player) {
        return 0;
    }
    int32 StoryCount = 0;
    if (const auto *Narrative = Player->GetNarrativeState(); bIncludeStory && Narrative) {
        for (const FGameplayTag Tag : Narrative->GetOwnedTags()) {
            if (Tag.MatchesTag(TAG_Law_Story)) {
                ++StoryCount;
                Visit(Tag);
            }
        }
    }
    if (const UAbilitySystemComponent *Abilities = Player->GetAbilitySystemComponent()) {
        const FGameplayTagContainer &Owned = Abilities->GetOwnedGameplayTags();
        if (Owned.HasTag(TAG_Law_ActorRole)) {
            for (const FGameplayTag Tag : Owned) {
                if (Tag.MatchesTag(TAG_Law_ActorRole)) {
                    Visit(Tag);
                }
            }
        }
    }
    return StoryCount;
}

int32 CollectActorFacts(const UWorld &World, const AMythicPlayerState *Player, FGameplayTagContainer &Facts) {
    Facts.Reset();
    return VisitActorFacts(World, Player, true, [&](FGameplayTag Tag) { Facts.AddTag(Tag); });
}

bool MatchesActorFacts(const UWorld &World, const AMythicPlayerState *Player, const FGameplayTagContainer &Facts,
                       bool bCheckStory, int32 StoryCount) {
    int32 Count = bCheckStory ? 0 : StoryCount;
    bool bMatch = true;
    VisitActorFacts(World, Player, bCheckStory, [&](FGameplayTag Tag) {
        ++Count;
        bMatch &= Facts.HasTagExact(Tag);
    });
    return bMatch && Count == Facts.Num();
}

EMythicCrimeKind ResolveCrimeKind(EMythicFactionLawCrimeKind Grade, EMythicCrimeKind DefaultGrade) {
    switch (Grade) {
    case EMythicFactionLawCrimeKind::Theft: return EMythicCrimeKind::Theft;
    case EMythicFactionLawCrimeKind::Trespass: return EMythicCrimeKind::Trespass;
    case EMythicFactionLawCrimeKind::ForbiddenMagic: return EMythicCrimeKind::ForbiddenMagic;
    case EMythicFactionLawCrimeKind::Assault: return EMythicCrimeKind::Assault;
    case EMythicFactionLawCrimeKind::Murder: return EMythicCrimeKind::Murder;
    case EMythicFactionLawCrimeKind::None: return DefaultGrade;
    }
    return EMythicCrimeKind::None;
}

EMythicFactionLawRelation ResolveLawRelation(EMythicFactionRelation Relation) {
    switch (Relation) {
    case EMythicFactionRelation::Allied: return EMythicFactionLawRelation::Allied;
    case EMythicFactionRelation::Friendly: return EMythicFactionLawRelation::Friendly;
    case EMythicFactionRelation::Neutral: return EMythicFactionLawRelation::Neutral;
    case EMythicFactionRelation::Unfriendly: return EMythicFactionLawRelation::Unfriendly;
    case EMythicFactionRelation::Hostile: return EMythicFactionLawRelation::Hostile;
    }
    return EMythicFactionLawRelation::Any;
}

void ApplyFactionRules(TConstArrayView<FMythicFactionLawRule> Rules, const UMythicFactionDatabase &Factions,
                       const FMythicFactionLawContext &Context, const FMythicFactionLawDecision &Decision,
                       EMythicFactionLawAuthority Authority, TConstArrayView<FSoftObjectPath> Missions,
                       TConstArrayView<FStringView> MissionIds,
                       FMythicFactionLawRuling &Ruling) {
    const UMythicFactionDatabase::FReadScope Read(Factions);
    const FMythicFactionData *JusticeFaction = Read.Find(Ruling.Faction);
    if (!JusticeFaction || !JusticeFaction->FactionTag.IsValid()) {
        return;
    }

    const FMythicFactionData *TargetFaction = Read.Find(Context.TargetFaction);
    if (TargetFaction) {
        Ruling.Facts.AddTag(Context.TargetFaction == Ruling.Faction ? TAG_Law_TargetMember : TAG_Law_TargetOutsider);
    }
    if (!Missions.IsEmpty()) {
        Ruling.Facts.AddTag(TAG_Law_MissionAuthorized);
    }
    const EMythicFactionLawRelation Relation = TargetFaction
        ? ResolveLawRelation(Factions.GetRelationship(Ruling.Faction, Context.TargetFaction)) : EMythicFactionLawRelation::Any;
    for (const FMythicFactionLawRule &Rule : Rules) {
        const bool bRequiresMission = !Rule.RequiredMission.IsNull() || !Rule.RequiredMissionId.IsEmpty();
        if (Rule.Authority != Authority || Rule.JusticeFaction != JusticeFaction->FactionTag || !Rule.Action.IsValid()
            || Rule.Action != Context.ActionTag || (Rule.TargetFaction.IsValid() && (!TargetFaction || Rule.TargetFaction != TargetFaction->FactionTag))
            || (Rule.TargetRole.IsValid() && Rule.TargetRole != Context.TargetRole)
            || (Rule.Relation != EMythicFactionLawRelation::Any && Rule.Relation != Relation)
            || (Rule.ServiceCombatant == EMythicFactionLawServiceCombatant::Required && !Decision.bAuthorizedServiceCombatant)
            || (Rule.ServiceCombatant == EMythicFactionLawServiceCombatant::Excluded && Decision.bAuthorizedServiceCombatant)
            || (Rule.bRequiresDesignatedTarget && !Decision.bAuthorizedDesignatedTarget)
            || (!Rule.RequiredMission.IsNull() && !Missions.Contains(Rule.RequiredMission.ToSoftObjectPath()))
            || (!Rule.RequiredMissionId.IsEmpty() && !MissionIds.Contains(FStringView(Rule.RequiredMissionId)))
            || !Ruling.Facts.HasAll(Rule.RequiredFactsAll)
            || (!Rule.RequiredFacts.IsEmpty() && !Rule.RequiredFacts.Matches(Ruling.Facts))) {
            continue;
        }

        if (Rule.Verdict == EMythicFactionLawVerdict::Allow) {
            const bool bServiceAllows = Decision.bAuthorizedDesignatedTarget ? Rule.bRequiresDesignatedTarget
                                                                             : Decision.bAuthorizedServiceCombatant;
            if (Authority == EMythicFactionLawAuthority::Command && !bServiceAllows && !bRequiresMission) {
                continue;
            }
            Ruling.Verdict = Rule.Verdict;
            Ruling.CrimeKind = EMythicCrimeKind::None;
            Ruling.bMatchedAuthoredRule = true;
            return;
        }

        if (Rule.Verdict == EMythicFactionLawVerdict::Crime) {
            const EMythicCrimeKind Grade = ResolveCrimeKind(Rule.CrimeKind, Context.DefaultCrimeKind);
            if (Grade != EMythicCrimeKind::None) {
                Ruling.Verdict = Rule.Verdict;
                Ruling.CrimeKind = Grade;
                Ruling.bMatchedAuthoredRule = true;
                return;
            }
        }
    }
}
}

bool UMythicFactionLawSubsystem::ShouldCreateSubsystem(UObject *Outer) const {
    const UWorld *World = Cast<UWorld>(Outer);
    return World && World->IsGameWorld() && World->GetNetMode() != NM_Client;
}

UMythicFactionLawSubsystem::FGrantCounts UMythicFactionLawSubsystem::PruneGrants(double Now) {
    FGrantCounts Counts;
    for (auto It = Grants.CreateIterator(); It; ++It) {
        FPlayerGrants &Player = It.Value();
        if (Player.Order && (Player.Order->ExpiresAt <= Now || Player.Order->SourceQuest.IsStale())) {
            Player.Order.Reset();
        }
        Player.Missions.RemoveAll([Now](const FMissionExemption &Entry) { return Entry.ExpiresAt <= Now || !Entry.Quest.IsValid(); });
        if (Player.IsEmpty()) {
            It.RemoveCurrent();
        } else {
            Counts.Orders += Player.Order.IsSet();
            Counts.Missions += Player.Missions.Num();
        }
    }
    return Counts;
}

bool UMythicFactionLawSubsystem::IssuePlayerServiceOrder(AMythicNPCCharacter *Issuer, AMythicPlayerState *Player,
                                                        FGameplayTag OpposingFaction, EMythicFactionServiceKind ServiceKind,
                                                        float DurationSeconds, AMythicNPCCharacter *DesignatedTarget) {
    const UWorld *World = GetWorld();
    const UMythicFactionDatabase *Factions = FindLawFactionDatabase(World);
    const UMythicCognitiveBrainComponent *IssuerBrain = FindLivingNpcBrain(Issuer, World);
    const FString PlayerKey = FindRegisteredPlayerKey(Player, World);
    if (!Factions || !IssuerBrain || !HasMilitaryRole(IssuerBrain->GetRole()) || PlayerKey.IsEmpty()
        || (ServiceKind != EMythicFactionServiceKind::Enlisted && ServiceKind != EMythicFactionServiceKind::Attached)
        || !FMath::IsFinite(DurationSeconds) || DurationSeconds <= 0.0f) {
        return false;
    }

    FMythicFactionData CommissioningFaction;
    FMythicFactionData Opponent;
    FMythicFactionId OpponentId;
    const FMythicFactionId IssuerFaction = IssuerBrain->GetFaction();
    if (!Factions->GetFaction(IssuerFaction, CommissioningFaction) || !CommissioningFaction.bAlive
        || !Factions->FindFactionByTag(OpposingFaction, Opponent, &OpponentId) || !Opponent.bAlive || IssuerFaction == OpponentId) {
        return false;
    }

    FMythicEntityId DesignatedId;
    if (DesignatedTarget) {
        const UMythicCognitiveBrainComponent *TargetBrain = FindLivingNpcBrain(DesignatedTarget, World);
        if (!TargetBrain || TargetBrain->GetFaction() != OpponentId) {
            return false;
        }
        DesignatedId = DesignatedTarget->GetNPCDataRef().EntityId;
    }

    const double Now = UMythicClockSubsystem::Now(*World);
    const FGrantCounts Counts = PruneGrants(Now);
    const FPlayerGrants *Existing = Grants.Find(PlayerKey);
    const auto *Previous = Existing ? Existing->Order.GetPtrOrNull() : nullptr;
    if (Previous ? Previous->Faction != IssuerFaction
                 : !UMythicRelationsAndLawSettings::Get().CanIssueServiceOrder(Counts.Orders)) {
        return false;
    }

    FServiceOrder &Order = Grants.FindOrAdd(PlayerKey).Order.Emplace();
    Order.Id = ++LastGrantId;
    Order.Faction = IssuerFaction;
    Order.OpposingFaction = OpponentId;
    Order.IssuerId = Issuer->GetNPCDataRef().EntityId;
    Order.DesignatedTargetId = DesignatedId;
    Order.Kind = ServiceKind;
    Order.ExpiresAt = Now + DurationSeconds;
    return true;
}

bool UMythicFactionLawSubsystem::RevokePlayerServiceOrder(AMythicNPCCharacter *Issuer, AMythicPlayerState *Player) {
    const UWorld *World = GetWorld();
    const UMythicCognitiveBrainComponent *IssuerBrain = FindLivingNpcBrain(Issuer, World);
    const FString PlayerKey = FindRegisteredPlayerKey(Player, World);
    FPlayerGrants *Active = Grants.Find(PlayerKey);
    if (!IssuerBrain || !HasMilitaryRole(IssuerBrain->GetRole()) || !Active || !Active->Order
        || Active->Order->Faction != IssuerBrain->GetFaction()) {
        return false;
    }
    Active->Order.Reset();
    if (Active->IsEmpty()) {
        Grants.Remove(PlayerKey);
    }
    return true;
}

bool UMythicFactionLawSubsystem::GrantMissionExemption(AMythicNPCCharacter *Issuer, AMythicPlayerState *Player,
    const UMythicQuestDefinition *Quest, FGameplayTag Action, float DurationSeconds, FGameplayTag TargetFaction,
    AMythicNPCCharacter *DesignatedTarget) {
    const UWorld *World = GetWorld();
    const UMythicFactionDatabase *Factions = FindLawFactionDatabase(World);
    const UMythicCognitiveBrainComponent *IssuerBrain = FindLivingNpcBrain(Issuer, World);
    const FString PlayerKey = FindRegisteredPlayerKey(Player, World);
    if (!Factions || !IssuerBrain || PlayerKey.IsEmpty() || !Action.IsValid() || !HasActiveQuest(*Player, Quest)
        || !FMath::IsFinite(DurationSeconds) || DurationSeconds <= 0.0f) {
        return false;
    }

    const FMythicFactionId IssuerFaction = IssuerBrain->GetFaction();
    FMythicFactionData IssuerData;
    if (!Factions->GetFaction(IssuerFaction, IssuerData) || !IssuerData.bAlive) {
        return false;
    }
    const FMythicFactionId TargetFactionId = TargetFaction.IsValid() ? Factions->FindFactionId(TargetFaction) : FMythicFactionId();
    if ((TargetFaction.IsValid() && !TargetFactionId.IsValid())
        || (!TargetFactionId.IsValid() && !DesignatedTarget && IsViolentAction(Action))) {
        return false;
    }

    FMythicEntityId DesignatedId;
    if (DesignatedTarget) {
        const UMythicCognitiveBrainComponent *TargetBrain = FindLivingNpcBrain(DesignatedTarget, World);
        if (!TargetBrain || (TargetFactionId.IsValid() && TargetBrain->GetFaction() != TargetFactionId)) {
            return false;
        }
        DesignatedId = DesignatedTarget->GetNPCDataRef().EntityId;
    }

    const double Now = UMythicClockSubsystem::Now(*World);
    const FGrantCounts Counts = PruneGrants(Now);
    FPlayerGrants *Active = Grants.Find(PlayerKey);
    FMissionExemption *Entry = Active ? Active->Missions.FindByPredicate([&](const FMissionExemption &Existing) {
        return Existing.Faction == IssuerFaction && Existing.Quest.Get() == Quest
            && Existing.Action == Action && Existing.TargetFaction == TargetFactionId && Existing.DesignatedTargetId == DesignatedId;
    }) : nullptr;
    if (!Entry) {
        if (!UMythicRelationsAndLawSettings::Get().CanGrantMissionActions(Counts.Missions, 1)) {
            return false;
        }
        Entry = &Grants.FindOrAdd(PlayerKey).Missions.AddDefaulted_GetRef();
        Entry->Id = ++LastGrantId;
        Entry->Quest = Quest;
        Entry->Faction = IssuerFaction;
        Entry->Action = Action;
        Entry->TargetFaction = TargetFactionId;
        Entry->DesignatedTargetId = DesignatedId;
    }
    Entry->ExpiresAt = Now + DurationSeconds;
    return true;
}

int32 UMythicFactionLawSubsystem::RevokeMissionExemptions(AMythicNPCCharacter *Issuer, AMythicPlayerState *Player,
                                                        const UMythicQuestDefinition *Quest) {
    const UWorld *World = GetWorld();
    const UMythicCognitiveBrainComponent *IssuerBrain = FindLivingNpcBrain(Issuer, World);
    const FString PlayerKey = FindRegisteredPlayerKey(Player, World);
    if (!IssuerBrain || !IssuerBrain->GetFaction().IsValid() || PlayerKey.IsEmpty() || !IsValid(Quest)) {
        return 0;
    }
    FPlayerGrants *Active = Grants.Find(PlayerKey);
    if (!Active) {
        return 0;
    }
    const int32 Removed = Active->Missions.RemoveAll([&](const FMissionExemption &Entry) {
        return Entry.Faction == IssuerBrain->GetFaction() && Entry.Quest.Get() == Quest;
    });
    if (Active->IsEmpty()) {
        Grants.Remove(PlayerKey);
    }
    return Removed;
}

TOptional<double> UMythicFactionLawSubsystem::IssueQuestAuthorization(
    AMythicNPCCharacter *Issuer, AMythicPlayerState *Player, const UMythicQuestDefinition &Quest) {
    const UWorld *World = GetWorld();
    const UMythicFactionDatabase *Factions = FindLawFactionDatabase(World);
    const UMythicCognitiveBrainComponent *IssuerBrain = FindLivingNpcBrain(Issuer, World);
    const FString PlayerKey = FindRegisteredPlayerKey(Player, World);
    const FMythicQuestFactionAuthorization &Scope = Quest.FactionAuthorization;
    const bool bService = Scope.ServiceKind == EMythicFactionServiceKind::Enlisted
        || Scope.ServiceKind == EMythicFactionServiceKind::Attached;
    if (!Factions || !IssuerBrain || PlayerKey.IsEmpty() || !Player->GetPawn() || !Issuer->IsActorInTradeRange(Player->GetPawn())
        || !Scope.IsConfigured() || !FMath::IsFinite(Scope.DurationSeconds) || Scope.DurationSeconds <= 0.0f
        || (!bService && Scope.MissionActions.IsEmpty()) || (bService && !HasMilitaryRole(IssuerBrain->GetRole()))) {
        return {};
    }

    const FMythicFactionId IssuerFaction = IssuerBrain->GetFaction();
    FMythicFactionData IssuerData;
    if (!Factions->GetFaction(IssuerFaction, IssuerData) || !IssuerData.bAlive || IssuerData.FactionTag != Scope.IssuerFaction) {
        return {};
    }
    FMythicFactionData TargetData;
    FMythicFactionId TargetFaction;
    if ((Scope.TargetFaction.IsValid() && (!Factions->FindFactionByTag(Scope.TargetFaction, TargetData, &TargetFaction) || !TargetData.bAlive))
        || (bService && (!TargetFaction.IsValid() || TargetFaction == IssuerFaction))) {
        return {};
    }
    for (const FGameplayTag &Action : Scope.MissionActions) {
        if (!TargetFaction.IsValid() && IsViolentAction(Action)) {
            return {};
        }
    }

    const double Now = UMythicClockSubsystem::Now(*World);
    const FGrantCounts Counts = PruneGrants(Now);
    const FPlayerGrants *Existing = Grants.Find(PlayerKey);
    const auto &Policy = UMythicRelationsAndLawSettings::Get();
    if ((bService && ((Existing && Existing->Order) || !Policy.CanIssueServiceOrder(Counts.Orders)))
        || !Policy.CanGrantMissionActions(Counts.Missions, Scope.MissionActions.Num())) {
        return {};
    }

    FPlayerGrants &Active = Grants.FindOrAdd(PlayerKey);
    const double ExpiresAt = Now + Scope.DurationSeconds;
    if (bService) {
        FServiceOrder &Order = Active.Order.Emplace();
        Order.Id = ++LastGrantId;
        Order.Faction = IssuerFaction;
        Order.OpposingFaction = TargetFaction;
        Order.IssuerId = Issuer->GetNPCDataRef().EntityId;
        Order.Kind = Scope.ServiceKind;
        Order.ExpiresAt = ExpiresAt;
        Order.TargetRole = Scope.TargetRole;
        Order.SourceQuest = &Quest;
    }
    for (const FGameplayTag &Action : Scope.MissionActions) {
        FMissionExemption &Grant = Active.Missions.AddDefaulted_GetRef();
        Grant.Id = ++LastGrantId;
        Grant.Quest = &Quest;
        Grant.Faction = IssuerFaction;
        Grant.Action = Action;
        Grant.TargetFaction = TargetFaction;
        Grant.TargetRole = Scope.TargetRole;
        Grant.ExpiresAt = ExpiresAt;
    }
    UE_LOG(Myth, Log, TEXT("FactionLaw: issued quest authorization '%s' from %s against %s role %s for %.0f seconds"),
        *Quest.NarrativeId, *Scope.IssuerFaction.ToString(), *Scope.TargetFaction.ToString(), *Scope.TargetRole.ToString(), Scope.DurationSeconds);
    return ExpiresAt;
}

void UMythicFactionLawSubsystem::EndQuestAuthorization(AMythicPlayerState *Player, const UMythicQuestDefinition &Quest) {
    const FString PlayerKey = FindRegisteredPlayerKey(Player, GetWorld());
    if (FPlayerGrants *Active = Grants.Find(PlayerKey)) {
        if (Active->Order && Active->Order->SourceQuest.Get() == &Quest) {
            Active->Order.Reset();
        }
        Active->Missions.RemoveAll([&](const FMissionExemption &Entry) { return Entry.Quest.Get() == &Quest; });
        if (Active->IsEmpty()) {
            Grants.Remove(PlayerKey);
        }
    }
}

TOptional<double> UMythicFactionLawSubsystem::GetQuestAuthorizationDeadline(
    const AMythicPlayerState *Player, const UMythicQuestDefinition &Quest) const {
    const UWorld *World = GetWorld();
    const FString PlayerKey = FindRegisteredPlayerKey(Player, World);
    const FPlayerGrants *Active = Grants.Find(PlayerKey);
    if (!Active || !HasActiveQuest(*Player, &Quest)) {
        return {};
    }

    const double Now = UMythicClockSubsystem::Now(*World);
    TOptional<double> Deadline;
    if (Quest.FactionAuthorization.ServiceKind != EMythicFactionServiceKind::None) {
        if (Active->Order && Active->Order->SourceQuest.Get() == &Quest && Active->Order->ExpiresAt > Now) {
            Deadline = Active->Order->ExpiresAt;
        }
    } else {
        for (const FMissionExemption &Entry : Active->Missions) {
            if (Entry.Quest.Get() == &Quest && Entry.ExpiresAt > Now && (!Deadline || Entry.ExpiresAt > *Deadline)) {
                Deadline = Entry.ExpiresAt;
            }
        }
    }
    return Deadline;
}

UMythicFactionLawSubsystem::FScope UMythicFactionLawSubsystem::ResolveScope(
    const AMythicPlayerState *Player, const FString *Key, const FMythicFactionLawContext &Context) const {
    FScope Scope;
    const FPlayerGrants *Active = Player && Key ? Grants.Find(*Key) : nullptr;
    if (!Active) {
        return Scope;
    }
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    if (Active->Order && Active->Order->ExpiresAt > Now) {
        const FServiceOrder &Order = *Active->Order;
        if (Order.SourceQuest.IsExplicitlyNull() || HasActiveQuest(*Player, Order.SourceQuest.Get())) {
            Scope.Order = &Order;
        }
    }
    for (const FMissionExemption &Entry : Active->Missions) {
        if (Entry.ExpiresAt <= Now || Entry.Action != Context.ActionTag
            || (Entry.TargetFaction.IsValid() && Entry.TargetFaction != Context.TargetFaction)
            || (Entry.TargetRole.IsValid() && Entry.TargetRole != Context.TargetRole)
            || (Entry.DesignatedTargetId.IsValid() && Entry.DesignatedTargetId != Context.SubjectEntityId)) {
            continue;
        }
        const UMythicQuestDefinition *Quest = Entry.Quest.Get();
        if ((Quest && Scope.Order && Scope.Order->SourceQuest.Get() == Quest) || HasActiveQuest(*Player, Quest)) {
            Scope.Missions.Add({Entry.Faction, Quest, FStringView(Quest->NarrativeId), Entry.Id});
        }
    }
    return Scope;
}

FMythicFactionId UMythicFactionLawSubsystem::ResolveCommand(const UMythicFactionDatabase &Factions,
    FMythicFactionId Territory, const FServiceOrder *&Order, TConstArrayView<FScopedMissionFact> Missions) {
    const UMythicFactionDatabase::FReadScope Read(Factions);
    if (Order) {
        if (const auto *Faction = Read.Find(Order->Faction); Faction && Faction->bAlive) {
            return Order->Faction;
        }
        Order = nullptr;
    }
    FMythicFactionId Command;
    for (const FScopedMissionFact &Mission : Missions) {
        if (Mission.Faction == Territory || Mission.Faction == Command) {
            continue;
        }
        if (const auto *Faction = Read.Find(Mission.Faction); Faction && Faction->bAlive) {
            if (Command.IsValid()) {
                return {};
            }
            Command = Mission.Faction;
        }
    }
    return Command;
}

FMythicFactionLawDecision UMythicFactionLawSubsystem::Evaluate(const FMythicFactionLawContext &Context) const {
    const UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return {};
    }

    const UMythicFactionDatabase *Factions = FindLawFactionDatabase(World);
    const UMythicPlayerRegistrySubsystem *Registry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    const AMythicPlayerState *Player = Registry ? Registry->GetPlayerStateForKey(Context.PerpPlayerKey) : nullptr;
    const FScope Scope = ResolveScope(Player, &Context.PerpPlayerKey, Context);
    FGameplayTagContainer Facts;
    CollectActorFacts(*World, Player, Facts);
    return EvaluateRules(Context, UMythicRelationsAndLawSettings::Get().FactionLawRules, Factions, Scope.Order, Facts, Scope.Missions);
}

bool UMythicFactionLawSubsystem::EvaluateAssaultIfChanged(const AMythicPlayerState &Player, const FMythicAssaultLawInput &Input,
    FMythicAssaultLawState &State, FMythicFactionLawDecision &OutDecision) const {
    const UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client || !IsValid(&Player) || !Player.HasAuthority() || Player.GetWorld() != World) {
        State = {};
        return false;
    }

    FMythicFactionLawContext Context;
    Context.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Context.SubjectEntityId = Input.SubjectEntityId;
    Context.TargetFaction = Input.TargetFaction;
    Context.TargetRole = Input.TargetRole;
    Context.TerritorialFaction = Input.TerritorialFaction;
    Context.Cell = Input.Cell;
    Context.DefaultCrimeKind = Input.DefaultCrimeKind;

    FMythicAssaultLawState::FFacts Current;
    Current.Player = &Player;
    Current.CharacterRevision = Player.GetCharacterKeyRevision();
    Current.Session = Player.GetPlayerId();
    Current.Cell = Input.Cell;
    Current.Target = Input.TargetFaction;
    Current.TargetRole = Input.TargetRole;
    Current.Territory = Input.TerritorialFaction;
    Current.bSubjectKnown = Input.SubjectEntityId.IsValid();
    Current.Disposition = Input.Disposition;
    Current.Grade = Input.DefaultCrimeKind;

    const auto *Registry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    const FString &Character = Player.GetPersistentCharacterId();
    const FString *Key = Character.IsEmpty() && Registry ? Registry->FindKeyForObject(&Player) : &Character;
    Current.bRegistered = Registry && Key && Registry->GetPlayerStateForKey(*Key) == &Player;
    if (Current.bRegistered && Character.IsEmpty() && (!State.Facts.bRegistered || State.Facts.Player != Current.Player
        || State.Facts.CharacterRevision != Current.CharacterRevision || State.Facts.Session != Current.Session)) {
        Current.bRegistered = *Key == Player.GetCanonicalPlayerKey();
    }
    const AMythicPlayerState *Registered = Current.bRegistered ? &Player : nullptr;
    const UMythicFactionDatabase *Factions = FindLawFactionDatabase(World);
    FScope Scope = ResolveScope(Registered, Key, Context);

    // A publication pins diplomacy through the ruling. Unrelated faction writes cannot reopen this incident.
    TOptional<UMythicFactionDatabase::FReadScope> Read;
    if (Factions) {
        Read.Emplace(*Factions);
        Current.Command = ResolveCommand(*Factions, Current.Territory, Scope.Order, Scope.Missions);
        if (Scope.Order) {
            Current.Service = Scope.Order->Id;
            Current.bDesignated = Current.bSubjectKnown && Scope.Order->DesignatedTargetId == Input.SubjectEntityId;
        }
        if (const auto *Target = Read->Find(Current.Target)) {
            Current.bTargetKnown = true;
            Current.TargetTag = Target->FactionTag;
        }
        if (const auto *Territory = Read->Find(Current.Territory)) {
            Current.TerritoryTag = Territory->FactionTag;
            if (Current.bTargetKnown) {
                Current.TerritoryRelation = ResolveLawRelation(Factions->GetRelationship(Current.Territory, Current.Target));
            }
        }
        if (const auto *Command = Read->Find(Current.Command)) {
            Current.CommandTag = Command->FactionTag;
            if (Current.bTargetKnown) {
                Current.CommandRelation = ResolveLawRelation(Factions->GetRelationship(Current.Command, Current.Target));
            }
        }
    }

    const auto *Narrative = Registered ? Registered->GetNarrativeState() : nullptr;
    const uint64 Revision = Narrative ? Narrative->GetTagRevision() : 0;
    const auto &Policy = UMythicRelationsAndLawSettings::Get();
    if (Current == State.Facts && Scope.Missions.Num() == State.Missions.Num() && State.RuleRevision == Policy.GetRuleRevision()) {
        int32 Index = 0;
        while (Index < Scope.Missions.Num() && Scope.Missions[Index].Id == State.Missions[Index]) {
            ++Index;
        }
        if (Index == Scope.Missions.Num()
            && MatchesActorFacts(*World, Registered, State.ActorFacts, State.NarrativeRevision != Revision, State.StoryFactCount)) {
            State.NarrativeRevision = Revision;
            return false;
        }
    }

    State.RuleRevision = Policy.GetRuleRevision();
    State.Facts = Current;
    State.Missions.Reset(Scope.Missions.Num());
    for (const FScopedMissionFact &Mission : Scope.Missions) {
        State.Missions.Add(Mission.Id);
    }
    State.NarrativeRevision = Revision;
    State.StoryFactCount = CollectActorFacts(*World, Registered, State.ActorFacts);
    if (Input.Disposition == EMythicViolenceDisposition::DefenseOfOthers) {
        Context.ActionFacts.AddTag(TAG_LAW_TARGET_PUBLIC_THREAT);
    }
    OutDecision = EvaluateRules(Context, Policy.FactionLawRules, Factions, Scope.Order, State.ActorFacts, Scope.Missions);
    return true;
}

FMythicFactionLawDecision UMythicFactionLawSubsystem::EvaluateRules(const FMythicFactionLawContext &Context,
    TConstArrayView<FMythicFactionLawRule> Rules, const UMythicFactionDatabase *Factions, const FServiceOrder *Order,
    const FGameplayTagContainer &ActorFacts, TConstArrayView<FScopedMissionFact> Missions) {
    FMythicFactionLawDecision Decision;
    Decision.ActionTag = Context.ActionTag;
    Decision.SubjectEntityId = Context.SubjectEntityId;
    Decision.Cell = Context.Cell;
    Decision.Territory.Faction = Context.TerritorialFaction;
    FGameplayTagContainer SharedFacts = ActorFacts;
    SharedFacts.AppendTags(Context.ActionFacts);
    Decision.Territory.Facts = SharedFacts;
    if (Context.TerritorialFaction.IsValid()) {
        Decision.Territory.CrimeKind = Context.DefaultCrimeKind;
        Decision.Territory.Verdict = Context.DefaultCrimeKind == EMythicCrimeKind::None
            ? EMythicFactionLawVerdict::Allow : EMythicFactionLawVerdict::Crime;
    }
    if (!Factions) {
        return Decision;
    }

    const UMythicFactionDatabase::FReadScope Read(*Factions);
    Decision.Command.Faction = ResolveCommand(*Factions, Context.TerritorialFaction, Order, Missions);
    if (Order) {
        Decision.ServiceKind = Order->Kind;
        const bool bNamedOrder = Order->DesignatedTargetId.IsValid();
        const bool bKnownFaction = Context.TargetFaction.IsValid();
        const bool bMatchesFaction = bKnownFaction && Order->OpposingFaction == Context.TargetFaction;
        const bool bMatchesNamedTarget = bNamedOrder && Order->DesignatedTargetId == Context.SubjectEntityId;
        const bool bMatchesRole = !Order->TargetRole.IsValid() || Order->TargetRole == Context.TargetRole;
        Decision.bServiceTargetInScope = bMatchesFaction && bMatchesRole && (!bNamedOrder || bMatchesNamedTarget);
        Decision.bAuthorizedServiceCombatant = Decision.bServiceTargetInScope && Context.SubjectEntityId.IsValid()
            && HasMilitaryRole(Context.TargetRole);
        Decision.bAuthorizedDesignatedTarget = Decision.bServiceTargetInScope && bMatchesNamedTarget;
        if (Decision.bServiceTargetInScope) {
            SharedFacts.AddTag(TAG_Law_ServiceTargetInScope);
        } else if ((bKnownFaction && (!bMatchesFaction || !bMatchesRole)) || (bNamedOrder && Context.SubjectEntityId.IsValid() && !bMatchesNamedTarget)) {
            SharedFacts.AddTag(TAG_Law_ServiceTargetOutsideScope);
        }
    }
    if (Decision.ServiceKind == EMythicFactionServiceKind::Enlisted) {
        SharedFacts.AddTag(TAG_Law_ServiceEnlisted);
    } else if (Decision.ServiceKind == EMythicFactionServiceKind::Attached) {
        SharedFacts.AddTag(TAG_Law_ServiceAttached);
    }
    if (Decision.bAuthorizedServiceCombatant) {
        SharedFacts.AddTag(TAG_Law_ServiceCombatant);
    }
    if (Decision.bAuthorizedDesignatedTarget) {
        SharedFacts.AddTag(TAG_Law_ServiceDesignatedTarget);
    }

    const auto ApplyRules = [&](EMythicFactionLawAuthority Authority, FMythicFactionLawRuling &Ruling) {
        Ruling.Facts = SharedFacts;
        TArray<FSoftObjectPath, TInlineAllocator<4>> FactionMissions;
        TArray<FStringView, TInlineAllocator<4>> FactionMissionIds;
        for (const FScopedMissionFact &Mission : Missions) {
            if (Mission.Faction == Ruling.Faction) {
                FactionMissions.AddUnique(FSoftObjectPath(Mission.Quest));
                if (!Mission.NarrativeId.IsEmpty()) {
                    FactionMissionIds.AddUnique(Mission.NarrativeId);
                }
            }
        }
        ApplyFactionRules(Rules, *Factions, Context, Decision, Authority, FactionMissions, FactionMissionIds, Ruling);
    };
    if (Decision.Territory.Faction.IsValid()) {
        ApplyRules(EMythicFactionLawAuthority::Territory, Decision.Territory);
    }
    if (Decision.Command.Faction.IsValid()) {
        ApplyRules(EMythicFactionLawAuthority::Command, Decision.Command);
    }
    return Decision;
}
