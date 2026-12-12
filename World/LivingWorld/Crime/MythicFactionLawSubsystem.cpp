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
#include "NativeGameplayTags.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicDeveloperSettings.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

namespace {
constexpr int32 MaxActiveServiceOrders = 256;
constexpr int32 MaxMissionExemptions = 256;

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Law_ActorRole, "Law.Actor.Role");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Law_Night, "Law.Fact.Time.Night");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Law_TargetMember, "Law.Fact.Target.Member");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Law_TargetOutsider, "Law.Fact.Target.Outsider");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Law_ServiceEnlisted, "Law.Fact.Service.Enlisted");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Law_ServiceAttached, "Law.Fact.Service.Attached");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Law_ServiceTargetInScope, "Law.Fact.Service.TargetInScope");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Law_ServiceTargetOutsideScope, "Law.Fact.Service.TargetOutsideScope");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Law_ServiceCombatant, "Law.Fact.Service.Combatant");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Law_ServiceDesignatedTarget, "Law.Fact.Service.DesignatedTarget");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Law_MissionAuthorized, "Law.Fact.MissionAuthorized");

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

FGameplayTagContainer CollectActorFacts(const UWorld &World, const AMythicPlayerState *Player) {
    FGameplayTagContainer Facts;
    const UGameInstance *GameInstance = World.GetGameInstance();
    if (const auto *Environment = GameInstance ? GameInstance->GetSubsystem<UMythicEnvironmentSubsystem>() : nullptr) {
        const FGameplayTag Time = Environment->GetDayTimeTag();
        if (Time.IsValid()) {
            Facts.AddTag(Time);
        }
        if (Time == Environment_Time_Night) {
            Facts.AddTag(TAG_Law_Night);
        }
    }
    if (!Player) {
        return Facts;
    }
    if (const UMythicNarrativeStateComponent *Narrative = Player->GetNarrativeState()) {
        const FGameplayTag Story = FGameplayTag::RequestGameplayTag(FName(TEXT("Story")), false);
        for (const FGameplayTag &Tag : Narrative->GetOwnedTags()) {
            if (Tag.MatchesTag(Story)) {
                Facts.AddTag(Tag);
            }
        }
    }
    if (const UAbilitySystemComponent *Abilities = Player->GetAbilitySystemComponent()) {
        FGameplayTagContainer Owned;
        Abilities->GetOwnedGameplayTags(Owned);
        for (const FGameplayTag &Tag : Owned) {
            if (Tag.MatchesTag(TAG_Law_ActorRole)) {
                Facts.AddTag(Tag);
            }
        }
    }
    return Facts;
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
                       TConstArrayView<FString> MissionIds,
                       FMythicFactionLawRuling &Ruling) {
    FMythicFactionData JusticeFaction;
    if (!Factions.GetFaction(Ruling.Faction, JusticeFaction) || !JusticeFaction.FactionTag.IsValid()) {
        return;
    }

    FMythicFactionData TargetFaction;
    const bool bTargetFactionKnown = Factions.GetFaction(Context.TargetFaction, TargetFaction);
    if (bTargetFactionKnown) {
        Ruling.Facts.AddTag(Context.TargetFaction == Ruling.Faction ? TAG_Law_TargetMember : TAG_Law_TargetOutsider);
    }
    if (!Missions.IsEmpty()) {
        Ruling.Facts.AddTag(TAG_Law_MissionAuthorized);
    }
    const EMythicFactionLawRelation Relation = bTargetFactionKnown
        ? ResolveLawRelation(Factions.GetRelationship(Ruling.Faction, Context.TargetFaction)) : EMythicFactionLawRelation::Any;
    for (const FMythicFactionLawRule &Rule : Rules) {
        const bool bRequiresMission = !Rule.RequiredMission.IsNull() || !Rule.RequiredMissionId.IsEmpty();
        if (Rule.Authority != Authority || Rule.JusticeFaction != JusticeFaction.FactionTag || !Rule.Action.IsValid()
            || Rule.Action != Context.ActionTag || (Rule.TargetFaction.IsValid() && Rule.TargetFaction != TargetFaction.FactionTag)
            || (Rule.TargetRole.IsValid() && Rule.TargetRole != Context.TargetRole)
            || (Rule.Relation != EMythicFactionLawRelation::Any && Rule.Relation != Relation)
            || (Rule.ServiceCombatant == EMythicFactionLawServiceCombatant::Required && !Decision.bAuthorizedServiceCombatant)
            || (Rule.ServiceCombatant == EMythicFactionLawServiceCombatant::Excluded && Decision.bAuthorizedServiceCombatant)
            || (Rule.bRequiresDesignatedTarget && !Decision.bAuthorizedDesignatedTarget)
            || (!Rule.RequiredMission.IsNull() && !Missions.Contains(Rule.RequiredMission.ToSoftObjectPath()))
            || (!Rule.RequiredMissionId.IsEmpty() && !MissionIds.Contains(Rule.RequiredMissionId))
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
    for (auto It = ServiceOrders.CreateIterator(); It; ++It) {
        if (It.Value().ExpiresAt <= Now) {
            It.RemoveCurrent();
        }
    }

    const FServiceOrder *Existing = ServiceOrders.Find(PlayerKey);
    if (Existing ? Existing->Faction != IssuerFaction : ServiceOrders.Num() >= MaxActiveServiceOrders) {
        return false;
    }

    FServiceOrder &Order = ServiceOrders.FindOrAdd(PlayerKey);
    Order.Faction = IssuerFaction;
    Order.OpposingFaction = OpponentId;
    Order.IssuerId = Issuer->GetNPCDataRef().EntityId;
    Order.DesignatedTargetId = DesignatedId;
    Order.Kind = ServiceKind;
    Order.ExpiresAt = Now + DurationSeconds;
    Order.TargetRole = FGameplayTag();
    Order.SourceQuest.Reset();
    return true;
}

bool UMythicFactionLawSubsystem::RevokePlayerServiceOrder(AMythicNPCCharacter *Issuer, AMythicPlayerState *Player) {
    const UWorld *World = GetWorld();
    const UMythicCognitiveBrainComponent *IssuerBrain = FindLivingNpcBrain(Issuer, World);
    const FString PlayerKey = FindRegisteredPlayerKey(Player, World);
    const FServiceOrder *Order = ServiceOrders.Find(PlayerKey);
    return IssuerBrain && HasMilitaryRole(IssuerBrain->GetRole()) && Order && Order->Faction == IssuerBrain->GetFaction()
        && ServiceOrders.Remove(PlayerKey) > 0;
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
    MissionExemptions.RemoveAll([Now](const FMissionExemption &Entry) { return Entry.ExpiresAt <= Now || !Entry.Quest.IsValid(); });
    FMissionExemption *Entry = MissionExemptions.FindByPredicate([&](const FMissionExemption &Existing) {
        return Existing.Faction == IssuerFaction && Existing.PlayerKey == PlayerKey && Existing.Quest.Get() == Quest
            && Existing.Action == Action && Existing.TargetFaction == TargetFactionId && Existing.DesignatedTargetId == DesignatedId;
    });
    if (!Entry) {
        if (MissionExemptions.Num() >= MaxMissionExemptions) {
            return false;
        }
        Entry = &MissionExemptions.AddDefaulted_GetRef();
        Entry->PlayerKey = PlayerKey;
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
    return MissionExemptions.RemoveAll([&](const FMissionExemption &Entry) {
        return Entry.Faction == IssuerBrain->GetFaction() && Entry.PlayerKey == PlayerKey && Entry.Quest.Get() == Quest;
    });
}

bool UMythicFactionLawSubsystem::IssueQuestAuthorization(AMythicNPCCharacter *Issuer, AMythicPlayerState *Player,
                                                         const UMythicQuestDefinition &Quest) {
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
        return false;
    }

    const FMythicFactionId IssuerFaction = IssuerBrain->GetFaction();
    FMythicFactionData IssuerData;
    if (!Factions->GetFaction(IssuerFaction, IssuerData) || !IssuerData.bAlive || IssuerData.FactionTag != Scope.IssuerFaction) {
        return false;
    }
    FMythicFactionData TargetData;
    FMythicFactionId TargetFaction;
    if ((Scope.TargetFaction.IsValid() && (!Factions->FindFactionByTag(Scope.TargetFaction, TargetData, &TargetFaction) || !TargetData.bAlive))
        || (bService && (!TargetFaction.IsValid() || TargetFaction == IssuerFaction))) {
        return false;
    }
    for (const FGameplayTag &Action : Scope.MissionActions) {
        if (!TargetFaction.IsValid() && IsViolentAction(Action)) {
            return false;
        }
    }

    const double Now = UMythicClockSubsystem::Now(*World);
    for (auto It = ServiceOrders.CreateIterator(); It; ++It) {
        if (It.Value().ExpiresAt <= Now || It.Value().SourceQuest.IsStale()) {
            It.RemoveCurrent();
        }
    }
    MissionExemptions.RemoveAll([Now](const FMissionExemption &Entry) { return Entry.ExpiresAt <= Now || !Entry.Quest.IsValid(); });
    if ((bService && (ServiceOrders.Contains(PlayerKey) || ServiceOrders.Num() >= MaxActiveServiceOrders))
        || Scope.MissionActions.Num() > MaxMissionExemptions - MissionExemptions.Num()) {
        return false;
    }

    const double ExpiresAt = Now + Scope.DurationSeconds;
    if (bService) {
        FServiceOrder &Order = ServiceOrders.Add(PlayerKey);
        Order.Faction = IssuerFaction;
        Order.OpposingFaction = TargetFaction;
        Order.IssuerId = Issuer->GetNPCDataRef().EntityId;
        Order.Kind = Scope.ServiceKind;
        Order.ExpiresAt = ExpiresAt;
        Order.TargetRole = Scope.TargetRole;
        Order.SourceQuest = &Quest;
    }
    for (const FGameplayTag &Action : Scope.MissionActions) {
        FMissionExemption &Grant = MissionExemptions.AddDefaulted_GetRef();
        Grant.PlayerKey = PlayerKey;
        Grant.Quest = &Quest;
        Grant.Faction = IssuerFaction;
        Grant.Action = Action;
        Grant.TargetFaction = TargetFaction;
        Grant.TargetRole = Scope.TargetRole;
        Grant.ExpiresAt = ExpiresAt;
    }
    UE_LOG(Myth, Log, TEXT("FactionLaw: issued quest authorization '%s' from %s against %s role %s for %.0f seconds"),
        *Quest.NarrativeId, *Scope.IssuerFaction.ToString(), *Scope.TargetFaction.ToString(), *Scope.TargetRole.ToString(), Scope.DurationSeconds);
    return true;
}

void UMythicFactionLawSubsystem::EndQuestAuthorization(AMythicPlayerState *Player, const UMythicQuestDefinition &Quest) {
    const FString PlayerKey = FindRegisteredPlayerKey(Player, GetWorld());
    if (PlayerKey.IsEmpty()) {
        return;
    }
    if (const FServiceOrder *Order = ServiceOrders.Find(PlayerKey); Order && Order->SourceQuest.Get() == &Quest) {
        ServiceOrders.Remove(PlayerKey);
    }
    MissionExemptions.RemoveAll([&](const FMissionExemption &Entry) {
        return Entry.PlayerKey == PlayerKey && Entry.Quest.Get() == &Quest;
    });
}

bool UMythicFactionLawSubsystem::HasQuestAuthorization(const AMythicPlayerState *Player,
                                                       const UMythicQuestDefinition &Quest) const {
    const UWorld *World = GetWorld();
    const FString PlayerKey = FindRegisteredPlayerKey(Player, World);
    if (PlayerKey.IsEmpty() || !HasActiveQuest(*Player, &Quest)) {
        return false;
    }
    const double Now = UMythicClockSubsystem::Now(*World);
    if (Quest.FactionAuthorization.ServiceKind != EMythicFactionServiceKind::None) {
        const FServiceOrder *Order = ServiceOrders.Find(PlayerKey);
        return Order && Order->SourceQuest.Get() == &Quest && Order->ExpiresAt > Now;
    }
    return MissionExemptions.ContainsByPredicate([&](const FMissionExemption &Entry) {
        return Entry.PlayerKey == PlayerKey && Entry.Quest.Get() == &Quest && Entry.ExpiresAt > Now;
    });
}

FMythicFactionLawDecision UMythicFactionLawSubsystem::Evaluate(const FMythicFactionLawContext &Context) const {
    const UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return {};
    }

    const UMythicFactionDatabase *Factions = FindLawFactionDatabase(World);
    const UMythicPlayerRegistrySubsystem *Registry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    const AMythicPlayerState *Player = Registry ? Registry->GetPlayerStateForKey(Context.PerpPlayerKey) : nullptr;
    const double Now = UMythicClockSubsystem::Now(*World);
    const FServiceOrder *Order = Player ? ServiceOrders.Find(Context.PerpPlayerKey) : nullptr;
    if (Order && (Order->ExpiresAt <= Now || (Order->SourceQuest.IsStale()
        || (Order->SourceQuest.IsValid() && !HasActiveQuest(*Player, Order->SourceQuest.Get()))))) {
        Order = nullptr;
    }

    TArray<FScopedMissionFact, TInlineAllocator<4>> Missions;
    if (Player) {
        for (const FMissionExemption &Entry : MissionExemptions) {
            const UMythicQuestDefinition *Quest = Entry.Quest.Get();
            if (Entry.ExpiresAt > Now && Entry.PlayerKey == Context.PerpPlayerKey && Entry.Action == Context.ActionTag
                && (!Entry.TargetFaction.IsValid() || Entry.TargetFaction == Context.TargetFaction)
                && (!Entry.TargetRole.IsValid() || Entry.TargetRole == Context.TargetRole)
                && (!Entry.DesignatedTargetId.IsValid() || Entry.DesignatedTargetId == Context.SubjectEntityId)
                && HasActiveQuest(*Player, Quest)) {
                Missions.Add({Entry.Faction, FSoftObjectPath(Quest), Quest->NarrativeId});
            }
        }
    }
    return EvaluateRules(Context, GetDefault<UMythicDeveloperSettings>()->FactionLawRules, Factions, Order,
                         CollectActorFacts(*World, Player), Missions);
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

    FMythicFactionData CommandFaction;
    if (Order && Factions->GetFaction(Order->Faction, CommandFaction) && CommandFaction.bAlive) {
        Decision.Command.Faction = Order->Faction;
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
    } else {
        for (const FScopedMissionFact &Mission : Missions) {
            if (Mission.Faction == Decision.Territory.Faction || Mission.Faction == Decision.Command.Faction
                || !Factions->GetFaction(Mission.Faction, CommandFaction) || !CommandFaction.bAlive) {
                continue;
            }
            if (Decision.Command.Faction.IsValid()) {
                Decision.Command.Faction = FMythicFactionId();
                break;
            }
            Decision.Command.Faction = Mission.Faction;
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
        TArray<FString, TInlineAllocator<4>> FactionMissionIds;
        for (const FScopedMissionFact &Mission : Missions) {
            if (Mission.Faction == Ruling.Faction) {
                FactionMissions.AddUnique(Mission.Quest);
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
