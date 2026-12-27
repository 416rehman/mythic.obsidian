#include "World/LivingWorld/Crime/MythicFactionLawSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"

#include "GAS/MythicCombatComponent.h"
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntityView.h"
#include "Engine/World.h"
#include "World/Entity/MythicCurrencyResolver.h"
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
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "GAS/MythicTagComponent.h"
#include "World/LivingWorld/Relations/MythicReputation.h"

namespace {
bool HasMilitaryRole(FGameplayTag Role) {
    const auto* Definition = MythicNpcSpawner::GetRoles().Find(Role);
    return Definition && Definition->IsMilitary();
}

bool IsViolentAction(FGameplayTag Action) {
    return Action.MatchesTag(TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK) || Action.MatchesTag(TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL);
}

const UMythicFactionDatabase *FindLawFactionDatabase(const UWorld *World) {
    const UMythicLivingWorldSubsystem *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    return LivingWorld && LivingWorld->IsSystemActive() ? LivingWorld->GetFactionDatabase() : nullptr;
}

const FMythicIdentityFragment *FindLivingNpc(const FMythicEntityId &Id, const UWorld *World) {
    const auto *Living = World ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    if (!Living) return nullptr;
    const auto Row = MythicCurrency::ResolveNpc(*World, Id);
    return Living->CanRespond(Row, Id, UMythicClockSubsystem::Now(*World))
        ? Row.GetFragmentDataPtr<FMythicIdentityFragment>() : nullptr;
}

/** Unset for anybody who has no identity in this world yet. */
FMythicEntityId FindRegisteredPlayer(const AMythicPlayerState *Player, const UWorld *World) {
    if (!World || World->GetNetMode() == NM_Client || !IsValid(Player) || Player->GetWorld() != World || !Player->HasAuthority()) {
        return {};
    }
    const UMythicPlayerRegistrySubsystem *Registry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    const FMythicEntityId &Id = Player->GetPersistentEntityId();
    return Registry && Id.IsValid() && Registry->GetPlayerStateForEntity(Id) == Player ? Id : FMythicEntityId();
}

bool HasActiveQuest(const AMythicPlayerState &Player, const UMythicQuestDefinition *Quest) {
    const UMythicQuestJournalComponent *Journal = Player.GetQuestJournal();
    return IsValid(Quest) && Journal && Journal->GetQuestState(Quest) == EMythicQuestState::Active;
}

void CollectActorFacts(const UWorld &World, const AMythicPlayerState *Player, FGameplayTagContainer &Facts) {
    Facts.Reset();
    if (const auto *Environment = World.GetSubsystem<UMythicEnvironmentSubsystem>()) {
        const FGameplayTag Time = Environment->GetDayTimeTag();
        if (Time.IsValid()) {
            Facts.AddTag(Time);
            if (Time == Environment_Time_Night) {
                Facts.AddTag(TAG_Law_Night);
            }
        }
    }
    if (!Player) {
        return;
    }
    if (const auto *Narrative = Player->GetNarrativeState()) {
        for (const FGameplayTag Tag : Narrative->GetOwnedTags()) {
            if (Tag.MatchesTag(TAG_Law_Story)) {
                Facts.AddTag(Tag);
            }
        }
    }
    if (const UMythicCombatComponent *Abilities = Player->GetCombatComponent()) {
        const FGameplayTagContainer &Owned = UMythicTagComponent::Read(Abilities);
        if (Owned.HasTag(TAG_Law_ActorRole)) {
            for (const FGameplayTag Tag : Owned) {
                if (Tag.MatchesTag(TAG_Law_ActorRole)) {
                    Facts.AddTag(Tag);
                }
            }
        }
    }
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

/** True when fighting Target is no crime to Judge, because it is an enemy or is wanted. */
bool IsEnemyOf(FMythicFactionId Judge, const FMythicFactionLawContext &Context, const UMythicFactionDatabase *Factions,
               const UMythicReputation *Reputation) {
    if (Factions && Context.TargetFaction.IsValid() && Context.TargetFaction != Judge
        && Factions->GetRelationship(Judge, Context.TargetFaction) == EMythicFactionRelation::Hostile) {
        return true;
    }
    const auto *Known = Reputation ? Reputation->Find(Context.SubjectEntityId, Judge) : nullptr;
    return Known && (Known->bWanted || UMythicRelationsAndLawSettings::Get().GetWord(Known->Standing).Stance == EMythicStance::Hostile);
}

/** What a faction makes of an act before its own rules are read. */
void JudgeByDefault(const FMythicFactionLawContext &Context, const UMythicFactionDatabase *Factions, const UMythicReputation *Reputation,
                    FMythicFactionLawRuling &Ruling) {
    const auto *Crime = UMythicRelationsAndLawSettings::Get().FindCrimeFor(Context.ActionTag);
    // Defending others is only lawful where a rule of the faction allows it.
    const bool bAttack = Context.Disposition == EMythicViolenceDisposition::Unlawful
        || Context.Disposition == EMythicViolenceDisposition::DefenseOfOthers;
    const bool bUnprotected = Context.bOutlaw && Context.TargetFaction != Ruling.Faction;
    const bool bExcused = Crime && Crime->bViolent && (!bAttack || bUnprotected || IsEnemyOf(Ruling.Faction, Context, Factions, Reputation));
    const bool bTheirsToJudge = Crime && (Crime->bLandJudges || !Context.TargetFaction.IsValid() || Context.TargetFaction == Ruling.Faction);
    const bool bCrime = Crime && !bExcused && bTheirsToJudge;
    Ruling.Crime = bCrime ? Crime->Crime : FGameplayTag();
    Ruling.Verdict = bCrime ? EMythicFactionLawVerdict::Crime : EMythicFactionLawVerdict::Allow;
}

void ApplyFactionRules(TConstArrayView<FMythicFactionLawRule> Rules, const UMythicFactionDatabase &Factions,
                       const FMythicFactionLawContext &Context, const FMythicFactionLawDecision &Decision,
                       EMythicFactionLawAuthority Authority, FGameplayTag DefaultCrime, TConstArrayView<FSoftObjectPath> Missions,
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
            Ruling.Crime = {};
            Ruling.bMatchedAuthoredRule = true;
            return;
        }

        if (Rule.Verdict == EMythicFactionLawVerdict::Crime) {
            const FGameplayTag Crime = Rule.Crime.IsValid() ? Rule.Crime : DefaultCrime;
            if (Crime.IsValid()) {
                Ruling.Verdict = Rule.Verdict;
                Ruling.Crime = Crime;
                Ruling.bMatchedAuthoredRule = true;
                return;
            }
        }
    }
}
}

void UMythicFactionLawSubsystem::PruneGrants(const FMythicEntityId &PlayerId, double Now) {
    auto *Active = Grants.Find(PlayerId);
    if (!Active) return;
    if (Active->Order && (Active->Order->ExpiresAt <= Now || Active->Order->SourceQuest.IsStale())) {
        Active->Order.Reset();
    }
    Active->Missions.RemoveAll([Now](const FMissionExemption &Entry) {
        return Entry.ExpiresAt <= Now || !Entry.Quest.IsValid();
    });
    if (Active->IsEmpty()) Grants.Remove(PlayerId);
}

bool UMythicFactionLawSubsystem::IssuePlayerServiceOrder(const FMythicEntityId &Issuer, AMythicPlayerState *Player,
                                                        FGameplayTag OpposingFaction, EMythicFactionServiceKind ServiceKind,
                                                        float DurationSeconds, const FMythicEntityId &DesignatedTarget) {
    const UWorld *World = GetWorld();
    const UMythicFactionDatabase *Factions = FindLawFactionDatabase(World);
    const auto *Authority = FindLivingNpc(Issuer, World);
    const FMythicEntityId PlayerId = FindRegisteredPlayer(Player, World);
    if (!Factions || !Authority || !HasMilitaryRole(Authority->GetRoleTag()) || !PlayerId.IsValid()
        || (ServiceKind != EMythicFactionServiceKind::Enlisted && ServiceKind != EMythicFactionServiceKind::Attached)
        || !FMath::IsFinite(DurationSeconds) || DurationSeconds <= 0.0f) {
        return false;
    }

    FMythicFactionData CommissioningFaction;
    FMythicFactionData Opponent;
    FMythicFactionId OpponentId;
    const FMythicFactionId IssuerFaction = Authority->GetFaction();
    if (!Factions->GetFaction(IssuerFaction, CommissioningFaction) || !CommissioningFaction.bAlive
        || !Factions->FindFactionByTag(OpposingFaction, Opponent, &OpponentId) || !Opponent.bAlive || IssuerFaction == OpponentId) {
        return false;
    }

    if (DesignatedTarget.IsValid()) {
        const auto *Target = FindLivingNpc(DesignatedTarget, World);
        if (!Target || Target->GetFaction() != OpponentId) return false;
    }

    const double Now = UMythicClockSubsystem::Now(*World);
    PruneGrants(PlayerId, Now);
    const FPlayerGrants *Existing = Grants.Find(PlayerId);
    const auto *Previous = Existing ? Existing->Order.GetPtrOrNull() : nullptr;
    if (Previous && Previous->Faction != IssuerFaction) {
        return false;
    }

    FServiceOrder &Order = Grants.FindOrAdd(PlayerId).Order.Emplace();
    Order.Id = ++LastGrantId;
    Order.Faction = IssuerFaction;
    Order.OpposingFaction = OpponentId;
    Order.IssuerId = Issuer;
    Order.DesignatedTargetId = DesignatedTarget;
    Order.Kind = ServiceKind;
    Order.ExpiresAt = Now + DurationSeconds;
    return true;
}

bool UMythicFactionLawSubsystem::RevokePlayerServiceOrder(const FMythicEntityId &Issuer, AMythicPlayerState *Player) {
    const UWorld *World = GetWorld();
    const auto *Authority = FindLivingNpc(Issuer, World);
    const FMythicEntityId PlayerId = FindRegisteredPlayer(Player, World);
    FPlayerGrants *Active = Grants.Find(PlayerId);
    if (!Authority || !HasMilitaryRole(Authority->GetRoleTag()) || !Active || !Active->Order
        || Active->Order->Faction != Authority->GetFaction()) {
        return false;
    }
    Active->Order.Reset();
    if (Active->IsEmpty()) {
        Grants.Remove(PlayerId);
    }
    return true;
}

bool UMythicFactionLawSubsystem::GrantMissionExemption(const FMythicEntityId &Issuer, AMythicPlayerState *Player,
    const UMythicQuestDefinition *Quest, FGameplayTag Action, float DurationSeconds, FGameplayTag TargetFaction,
    const FMythicEntityId &DesignatedTarget) {
    const UWorld *World = GetWorld();
    const UMythicFactionDatabase *Factions = FindLawFactionDatabase(World);
    const auto *Authority = FindLivingNpc(Issuer, World);
    const FMythicEntityId PlayerId = FindRegisteredPlayer(Player, World);
    if (!Factions || !Authority || !PlayerId.IsValid() || !Action.IsValid() || !HasActiveQuest(*Player, Quest)
        || !FMath::IsFinite(DurationSeconds) || DurationSeconds <= 0.0f) {
        return false;
    }

    const FMythicFactionId IssuerFaction = Authority->GetFaction();
    FMythicFactionData IssuerData;
    if (!Factions->GetFaction(IssuerFaction, IssuerData) || !IssuerData.bAlive) {
        return false;
    }
    const FMythicFactionId TargetFactionId = TargetFaction.IsValid() ? Factions->FindFactionId(TargetFaction) : FMythicFactionId();
    if ((TargetFaction.IsValid() && !TargetFactionId.IsValid())
        || (!TargetFactionId.IsValid() && !DesignatedTarget.IsValid() && IsViolentAction(Action))) {
        return false;
    }

    if (DesignatedTarget.IsValid()) {
        const auto *Target = FindLivingNpc(DesignatedTarget, World);
        if (!Target || (TargetFactionId.IsValid() && Target->GetFaction() != TargetFactionId)) return false;
    }

    const double Now = UMythicClockSubsystem::Now(*World);
    PruneGrants(PlayerId, Now);
    FPlayerGrants *Active = Grants.Find(PlayerId);
    FMissionExemption *Entry = Active ? Active->Missions.FindByPredicate([&](const FMissionExemption &Existing) {
        return Existing.Faction == IssuerFaction && Existing.Quest.Get() == Quest
            && Existing.Action == Action && Existing.TargetFaction == TargetFactionId && Existing.DesignatedTargetId == DesignatedTarget;
    }) : nullptr;
    if (!Entry) {
        Entry = &Grants.FindOrAdd(PlayerId).Missions.AddDefaulted_GetRef();
        Entry->Id = ++LastGrantId;
        Entry->Quest = Quest;
        Entry->Faction = IssuerFaction;
        Entry->Action = Action;
        Entry->TargetFaction = TargetFactionId;
        Entry->DesignatedTargetId = DesignatedTarget;
    }
    Entry->ExpiresAt = Now + DurationSeconds;
    return true;
}

int32 UMythicFactionLawSubsystem::RevokeMissionExemptions(const FMythicEntityId &Issuer, AMythicPlayerState *Player,
                                                        const UMythicQuestDefinition *Quest) {
    const UWorld *World = GetWorld();
    const auto *Authority = FindLivingNpc(Issuer, World);
    const FMythicEntityId PlayerId = FindRegisteredPlayer(Player, World);
    if (!Authority || !Authority->GetFaction().IsValid() || !PlayerId.IsValid() || !IsValid(Quest)) {
        return 0;
    }
    FPlayerGrants *Active = Grants.Find(PlayerId);
    if (!Active) {
        return 0;
    }
    const int32 Removed = Active->Missions.RemoveAll([&](const FMissionExemption &Entry) {
        return Entry.Faction == Authority->GetFaction() && Entry.Quest.Get() == Quest;
    });
    if (Active->IsEmpty()) {
        Grants.Remove(PlayerId);
    }
    return Removed;
}

TOptional<double> UMythicFactionLawSubsystem::IssueQuestAuthorization(
    const FMythicEntityId &Issuer, AMythicPlayerState *Player, const UMythicQuestDefinition &Quest) {
    const UWorld *World = GetWorld();
    const UMythicFactionDatabase *Factions = FindLawFactionDatabase(World);
    const auto *Authority = FindLivingNpc(Issuer, World);
    const FMythicEntityId PlayerId = FindRegisteredPlayer(Player, World);
    const FMythicQuestFactionAuthorization &Scope = Quest.FactionAuthorization;
    const bool bService = Scope.ServiceKind == EMythicFactionServiceKind::Enlisted
        || Scope.ServiceKind == EMythicFactionServiceKind::Attached;
    if (!Factions || !Authority || !PlayerId.IsValid()
        || !UMythicCognitiveBrainSubsystem::CanConverse(Player, Issuer)
        || !Scope.IsConfigured() || !FMath::IsFinite(Scope.DurationSeconds) || Scope.DurationSeconds <= 0.0f
        || (!bService && Scope.MissionActions.IsEmpty()) || (bService && !HasMilitaryRole(Authority->GetRoleTag()))) {
        return {};
    }

    const FMythicFactionId IssuerFaction = Authority->GetFaction();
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
    PruneGrants(PlayerId, Now);
    const FPlayerGrants *Existing = Grants.Find(PlayerId);
    if (bService && Existing && Existing->Order) {
        return {};
    }

    FPlayerGrants &Active = Grants.FindOrAdd(PlayerId);
    const double ExpiresAt = Now + Scope.DurationSeconds;
    if (bService) {
        FServiceOrder &Order = Active.Order.Emplace();
        Order.Id = ++LastGrantId;
        Order.Faction = IssuerFaction;
        Order.OpposingFaction = TargetFaction;
        Order.IssuerId = Issuer;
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
    const FMythicEntityId PlayerId = FindRegisteredPlayer(Player, GetWorld());
    if (FPlayerGrants *Active = Grants.Find(PlayerId)) {
        if (Active->Order && Active->Order->SourceQuest.Get() == &Quest) {
            Active->Order.Reset();
        }
        Active->Missions.RemoveAll([&](const FMissionExemption &Entry) { return Entry.Quest.Get() == &Quest; });
        if (Active->IsEmpty()) {
            Grants.Remove(PlayerId);
        }
    }
}

TOptional<double> UMythicFactionLawSubsystem::GetQuestAuthorizationDeadline(
    const AMythicPlayerState *Player, const UMythicQuestDefinition &Quest) const {
    const UWorld *World = GetWorld();
    const FMythicEntityId PlayerId = FindRegisteredPlayer(Player, World);
    const FPlayerGrants *Active = Grants.Find(PlayerId);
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
    const AMythicPlayerState *Player, const FMythicFactionLawContext &Context) const {
    FScope Scope;
    const FPlayerGrants *Active = Player ? Grants.Find(Player->GetPersistentEntityId()) : nullptr;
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

FMythicFactionId UMythicFactionLawSubsystem::FindService(const FMythicEntityId &Player) const {
    const FPlayerGrants *Active = Grants.Find(Player);
    const auto *Order = Active ? Active->Order.GetPtrOrNull() : nullptr;
    return Order && Order->ExpiresAt > UMythicClockSubsystem::Now(*GetWorld()) ? Order->Faction : FMythicFactionId();
}

FMythicFactionLawDecision UMythicFactionLawSubsystem::Evaluate(const FMythicFactionLawContext &Context) const {
    const UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return {};
    }

    const UMythicFactionDatabase *Factions = FindLawFactionDatabase(World);
    const UMythicPlayerRegistrySubsystem *Registry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    const AMythicPlayerState *Player = Registry ? Registry->GetPlayerStateForEntity(Context.Culprit) : nullptr;
    const FScope Scope = ResolveScope(Player, Context);
    FGameplayTagContainer Facts;
    CollectActorFacts(*World, Player, Facts);
    const auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    return EvaluateRules(Context, UMythicRelationsAndLawSettings::Get().FactionLawRules, Factions, Scope.Order, Facts, Scope.Missions,
        Living ? Living->GetReputation() : nullptr);
}

FMythicFactionLawDecision UMythicFactionLawSubsystem::EvaluateRules(const FMythicFactionLawContext &Context,
    TConstArrayView<FMythicFactionLawRule> Rules, const UMythicFactionDatabase *Factions, const FServiceOrder *Order,
    const FGameplayTagContainer &ActorFacts, TConstArrayView<FScopedMissionFact> Missions, const UMythicReputation *Reputation) {
    FMythicFactionLawDecision Decision;
    Decision.ActionTag = Context.ActionTag;
    Decision.SubjectEntityId = Context.SubjectEntityId;
    Decision.Cell = Context.Cell;
    Decision.Territory.Faction = Context.TerritorialFaction;
    FGameplayTagContainer SharedFacts = ActorFacts;
    SharedFacts.AppendTags(Context.ActionFacts);
    Decision.Territory.Facts = SharedFacts;
    if (Context.TerritorialFaction.IsValid()) {
        JudgeByDefault(Context, Factions, Reputation, Decision.Territory);
    }
    if (Context.TargetFaction.IsValid() && Context.TargetFaction != Context.TerritorialFaction) {
        Decision.Victim.Faction = Context.TargetFaction;
        Decision.Victim.Facts = SharedFacts;
        JudgeByDefault(Context, Factions, Reputation, Decision.Victim);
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

    const auto *Usual = UMythicRelationsAndLawSettings::Get().FindCrimeFor(Context.ActionTag);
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
        ApplyFactionRules(Rules, *Factions, Context, Decision, Authority, Usual ? Usual->Crime : FGameplayTag(), FactionMissions, FactionMissionIds, Ruling);
    };
    if (Decision.Territory.Faction.IsValid()) {
        ApplyRules(EMythicFactionLawAuthority::Territory, Decision.Territory);
    }
    if (Decision.Victim.Faction.IsValid()) {
        ApplyRules(EMythicFactionLawAuthority::Victim, Decision.Victim);
    }
    if (Decision.Command.Faction.IsValid()) {
        ApplyRules(EMythicFactionLawAuthority::Command, Decision.Command);
    }
    return Decision;
}
