
#include "AI/Party/PartySubsystem.h"
#include "GAS/MythicCombatComponent.h"
#include "AI/NPCs/MythicRecruitRules.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Player/MythicPlayerState.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Debug/MythicLivingWorldDecisionHistory.h"
#include "Mass/MythicNpcAgent.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "Player/MythicPlayerController.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicTagComponent.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "MassEntitySubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

DEFINE_LOG_CATEGORY(LogMythParty);

namespace {
void SerializePartyEntityId(FArchive &Ar, FMythicEntityId &EntityId) {
    uint8 Domain = static_cast<uint8>(EntityId.GetDomain());
    FGuid Guid = EntityId.GetAuthorityGuid();
    Ar << Domain;
    Ar << Guid.A;
    Ar << Guid.B;
    Ar << Guid.C;
    Ar << Guid.D;
    if (Ar.IsLoading()) {
        EntityId = FMythicEntityId::FromAuthorityGuid(
            static_cast<EMythicEntityDomain>(Domain), Guid);
    }
}
}


void UMythicPartySubsystem::PostInitialize() {
    Super::PostInitialize();
    LivingWorld = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();

    const auto &PartyConfig = UMythicRelationsAndLawSettings::Get().CompanionParty;
    LoyaltyDepartureThreshold = PartyConfig.LoyaltyDepartureThreshold;
    BetrayalThreshold = PartyConfig.BetrayalPressureThreshold;
    RestLoyaltyRecovery = PartyConfig.CompanionRestLoyaltyRecovery;
    RestBetrayalDecay = PartyConfig.CompanionRestBetrayalDecay;
    BetrayalTriggerDelta = PartyConfig.CompanionBetrayalTriggerDelta;
    BetrayalPressureMultiplier = PartyConfig.CompanionBetrayalPressureMultiplier;
    const auto *Knowledge = GetDefault<UMythicKnowledgeSettings>();
    BeliefPropagationDecay = Knowledge->BeliefPropagationDecay;
    MaxBeliefPropagationHops = Knowledge->MaxBeliefPropagationHops;
}

void UMythicPartySubsystem::OnWorldBeginPlay(UWorld &InWorld) {
    Super::OnWorldBeginPlay(InWorld);
    if (!LivingWorld || !InWorld.GetAuthGameMode()) return;

    if (UMythicClockSubsystem *Clock = InWorld.GetSubsystem<UMythicClockSubsystem>()) {
        BoundClock = Clock;
        Clock->OnDayPhaseChanged.AddUObject(this, &ThisClass::OnDaytimeChanged);
    }
}

void UMythicPartySubsystem::Deinitialize() {
    if (UMythicClockSubsystem *Clock = BoundClock.Get()) {
        Clock->OnDayPhaseChanged.RemoveAll(this);
    }
    BoundClock.Reset();
    ResetParties();
    Super::Deinitialize();
}

void UMythicPartySubsystem::OnDaytimeChanged(EDayTime PrevDayTime, EDayTime NewDayTime) {
    const bool bEnteringNight = (NewDayTime == EDayTime::Night && PrevDayTime != EDayTime::Night);
    const bool bLeavingNight = (PrevDayTime == EDayTime::Night && NewDayTime != EDayTime::Night);
    if (!bEnteringNight && !bLeavingNight) {
        return;
    }
    for (const TPair<FString, TArray<FMythicPartyMember>> &Pair : PlayerParties) {
        if (bEnteringNight) {
            EnterRestPhase(Pair.Key);
        }
        else {
            ExitRestPhase(Pair.Key);
        }
    }
}


bool UMythicPartySubsystem::AnyPartyContainsEntityIdentity(
    const TMap<FString, TArray<FMythicPartyMember>> &AllParties,
    const FMythicEntityId &EntityId) {
    if (!EntityId.IsValid()) {
        return false;
    }
    for (const TPair<FString, TArray<FMythicPartyMember>> &Pair : AllParties) {
        for (const FMythicPartyMember &Member : Pair.Value) {
            if (Member.PersistedEntityId == EntityId) {
                return true;
            }
        }
    }
    return false;
}

EMythicPartyOffer UMythicPartySubsystem::GetOffer(const AMythicPlayerState &Leader, const FMythicEntityId &Id) const {
    const auto *World = GetWorld();
    if (!LivingWorld || Leader.GetWorld() != World || !Leader.HasAuthority()) return EMythicPartyOffer::None;
    const auto Key = Leader.GetCanonicalPlayerKey();
    if (Key.IsEmpty() || !Leader.GetPawn() || Leader.GetPawn() != GetLeaderPawn(Key)) return EMythicPartyOffer::None;
    if (const auto *OwnerKey = FindLeaderKey(Id)) return *OwnerKey == Key ? EMythicPartyOffer::Dismiss : EMythicPartyOffer::None;

    const auto Row = MythicCurrency::ResolveNpc(*World, Id);
    if (!LivingWorld->CanRespond(Row, Id, UMythicClockSubsystem::Now(*World))) return EMythicPartyOffer::None;
    const auto *Agent = Row.GetFragmentDataPtr<FMythicNpcAgentFragment>();
    const auto &Identity = Row.GetFragmentData<FMythicIdentityFragment>();
    const auto *Post = LivingWorld->GetRoleCatalog().FindAssignment(Identity.GetAssignment());
    if (!Agent || !Agent->CanPauseForTalk() || Agent->Speed <= 0.f || !Identity.GetRoleTag().IsValid()
        || (Post && (!Post->bCanJoinParty || Post->bPracticeTarget))) return EMythicPartyOffer::None;
    const auto *Reputation = Leader.GetFactionStanding();
    const auto Faction = Identity.GetFaction();
    if (!Reputation || !Faction.IsValid()) return EMythicPartyOffer::None;
    if (!FMythicRecruitRules::MeetsStandingGate(Reputation->GetStanding(Faction),
                                               UMythicRelationsAndLawSettings::Get().RecruitStandingThreshold)) {
        return EMythicPartyOffer::Standing;
    }
    if (Post && !Post->TagsRequiredToRecruit.IsEmpty()) {
        const auto &Owned = UMythicTagComponent::Read(Leader.GetCombatComponent());
        if (!FMythicRecruitRules::MeetsTagGate(Owned, Post->TagsRequiredToRecruit)) return EMythicPartyOffer::NeedsTags;
    }
    return EMythicPartyOffer::Invite;
}

bool UMythicPartySubsystem::AnswerOffer(const AMythicPlayerState &Leader, const FMythicEntityId &Id, EMythicPartyOffer Expected) {
    if (GetOffer(Leader, Id) != Expected) return false;
    if (Expected == EMythicPartyOffer::Dismiss) return RemoveCompanion(Leader.GetCanonicalPlayerKey(), Id);
    return Expected == EMythicPartyOffer::Invite && AddCompanion(Leader.GetCanonicalPlayerKey(), Id);
}

bool UMythicPartySubsystem::AddCompanion(const FString &PlayerKey, const FMythicEntityId &Id) {
    if (!LivingWorld || PlayerKey.IsEmpty() || CompanionByEntityId.Contains(Id)) return false;
    const auto Row = MythicCurrency::ResolveNpc(*GetWorld(), Id);
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    if (!LivingWorld->CanRespond(Row, Id, Now)) return false;
    const auto &Identity = Row.GetFragmentData<FMythicIdentityFragment>();
    const auto *Pose = Row.GetFragmentDataPtr<FTransformFragment>();
    if (!Pose || !Identity.GetRoleTag().IsValid()) return false;

    auto &Party = PlayerParties.FindOrAdd(PlayerKey);
    auto &Member = Party.AddDefaulted_GetRef();
    Member.SourceEntity = Row.GetEntity();
    Member.JoinTime = Now;
    Member.PersistedEntityId = Id;
    Member.OriginalFaction = Identity.GetFaction();
    Member.PersistedTrueFaction = Identity.GetTrueFaction();
    Member.PersistedRoleTag = Identity.GetRoleTag();
    Member.Position = Pose->GetTransform().GetLocation();
    const auto *Schedule = Row.GetFragmentDataPtr<FMythicScheduleFragment>();
    Member.PersistedSpawnCell = Schedule ? Schedule->HomeCell : Identity.Cell;
    Member.CachedDisplayName = FText::FromString(FMythicNPCGenerator::ResolveName(
        LivingWorld->GetPersistentNPCRegistry(), Id, Identity.GetNameSeed(), Identity.GetFaction()));
    LivingWorld->GetPersistentNPCRegistry()->TakeMemory(Id, Member.Memory);
    CompanionByEntityId.Add(Id, PlayerParties.FindId(PlayerKey));
    CompanionEntities.Add(Member.SourceEntity);
    ++BindingRevision;
    return true;
}

bool UMythicPartySubsystem::RemoveCompanion(const FString &PlayerKey, const FMythicEntityId &Id) {
    auto *Party = PlayerParties.Find(PlayerKey);
    if (!Party) return false;
    const int32 Index = Party->IndexOfByPredicate([&](const auto &Member) { return Member.PersistedEntityId == Id; });
    if (Index == INDEX_NONE) return false;
    RemoveMemberAt(*Party, Index);
    return true;
}

bool UMythicPartySubsystem::RemoveCompanionFromAnyParty(const FMythicEntityId &Id) {
    const auto *Leader = FindLeaderKey(Id);
    return Leader && RemoveCompanion(*Leader, Id);
}

void UMythicPartySubsystem::ResetParties(int32 ExpectedParties) {
    CompanionByEntityId.Reset();
    CompanionEntities.Reset();
    PlayerParties.Empty(ExpectedParties);
    ++BindingRevision;
}

void UMythicPartySubsystem::RebuildCompanionIndices() {
    CompanionEntities.Reset();
    CompanionByEntityId.Reset();
    for (auto It = PlayerParties.CreateConstIterator(); It; ++It) {
        for (const auto &Existing : It.Value()) {
            if (Existing.SourceEntity.IsSet()) CompanionEntities.Add(Existing.SourceEntity);
            if (Existing.PersistedEntityId.IsValid()) {
                CompanionByEntityId.Add(Existing.PersistedEntityId, It.GetId());
            }
        }
    }
    ++BindingRevision;
}

const FString *UMythicPartySubsystem::FindLeaderKey(const FMythicEntityId &CompanionEntityId) const {
    if (!CompanionEntityId.IsValid()) {
        return nullptr;
    }
    const FSetElementId *PartyId = CompanionByEntityId.Find(CompanionEntityId);
    return PartyId && PlayerParties.IsValidId(*PartyId)
        ? &PlayerParties.Get(*PartyId).Key : nullptr;
}

FMythicNpcMemory *UMythicPartySubsystem::FindMemory(const FMythicEntityId &Id) {
    const auto *PartyId = CompanionByEntityId.Find(Id);
    if (!PartyId || !PlayerParties.IsValidId(*PartyId)) return nullptr;
    auto &Members = PlayerParties.Get(*PartyId).Value;
    auto *Member = Members.FindByPredicate([&](const auto &Entry) { return Entry.PersistedEntityId == Id; });
    return Member ? &Member->Memory : nullptr;
}

TConstArrayView<FMythicPartyMember> UMythicPartySubsystem::PartyView(const FString &PlayerKey) const {
    const auto* Members = PlayerParties.Find(PlayerKey);
    return Members ? MakeArrayView(*Members) : TConstArrayView<FMythicPartyMember>();
}

APawn *UMythicPartySubsystem::GetLeaderPawn(const FString &PlayerKey) const {
    const UWorld *World = GetWorld();
    const UMythicPlayerRegistrySubsystem *Registry = World ? World->GetSubsystem<UMythicPlayerRegistrySubsystem>() : nullptr;
    return Registry ? Registry->GetPawnForKey(PlayerKey) : nullptr;
}

bool UMythicPartySubsystem::IsCompanionEntity(FMassEntityHandle Entity) const {
    return Entity.IsValid() && CompanionEntities.Contains(Entity);
}

void UMythicPartySubsystem::NotifyCompanionLost(const FString &PlayerKey, const FMythicPartyMember &Member, bool bBetrayed) {
    APawn *Leader = GetLeaderPawn(PlayerKey);
    if (!Leader) {
        return;
    }
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(Leader->GetController());
    if (!PC) {
        return;
    }
    const auto &Loc = Member.Position;
    if (bBetrayed) {
        PC->ClientNotifyCompanionBetrayed(Member.CachedDisplayName, Loc);
    }
    else {
        PC->ClientNotifyCompanionDeparted(Member.CachedDisplayName, Loc);
    }
}

void UMythicPartySubsystem::RemoveMemberAt(TArray<FMythicPartyMember> &Party, int32 Index) {
    if (!Party.IsValidIndex(Index)) {
        return;
    }
    auto &Member = Party[Index];
    CompanionEntities.Remove(Member.SourceEntity);
    if (Member.PersistedEntityId.IsValid()) {
        CompanionByEntityId.Remove(Member.PersistedEntityId);
        auto *People = LivingWorld ? LivingWorld->GetPersistentNPCRegistry() : nullptr;
        const auto *Record = People ? People->FindIdentityRecord(Member.PersistedEntityId) : nullptr;
        if (Record && !Record->IsPermaDead() && (Member.Memory.RecordEpoch || !Member.Memory.Beliefs.IsEmpty())) {
            People->EditMemory(Member.PersistedEntityId) = MoveTemp(Member.Memory);
        }
    }
    if (auto *Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>()) {
        auto Row = FMassEntityView::TryMakeView(Mass->GetMutableEntityManager(), Member.SourceEntity);
        if (Row.IsSet() && Row.GetFragmentData<FMythicIdentityFragment>().GetEntityId() == Member.PersistedEntityId) {
            if (auto *Agent = Row.GetFragmentDataPtr<FMythicNpcAgentFragment>()) {
                Agent->bInParty = Agent->bTravel = false;
                if (!Agent->bEngaged && !Agent->bEscaping) Agent->bReplan = true;
            }
        }
    }
    Party.RemoveAtSwap(Index);
    ++BindingRevision;
}


void UMythicPartySubsystem::OnPlayerAction(
    const FString &PlayerKey,
    const FGameplayTag &EventTag,
    const FMythicMoralAction &MoralAction) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicParty_OnPlayerAction);

    TArray<FMythicPartyMember> *Party = PlayerParties.Find(PlayerKey);
    if (!Party || Party->Num() == 0) {
        return;
    }

    FMythicEntityId Commenter;
    float CommenterImpact = CompanionCommentaryLoyaltyDelta;

    for (int32 i = Party->Num() - 1; i >= 0; --i) {
        FMythicPartyMember &Member = (*Party)[i];

        const float LoyaltyDelta = EvaluateLoyaltyImpact(Member, MoralAction);
        Member.LoyaltyScore = FMath::Clamp(Member.LoyaltyScore + LoyaltyDelta, 0.0f, 1.0f);

        Member.BetrayalPressure += ComputeBetrayalPressureGain(LoyaltyDelta, BetrayalTriggerDelta, BetrayalPressureMultiplier);

        const float AbsImpact = FMath::Abs(LoyaltyDelta);
        if (AbsImpact > CommenterImpact && Member.LoyaltyScore > LoyaltyDepartureThreshold && Member.BetrayalPressure < BetrayalThreshold) {
            CommenterImpact = AbsImpact;
            Commenter = Member.PersistedEntityId;
        }

        CheckCompanionThresholds(PlayerKey, i);
    }

    if (!Commenter.IsValid()) return;
    const auto *Leader = GetLeaderPawn(PlayerKey);
    auto *PC = Leader ? Cast<AMythicPlayerController>(Leader->GetController()) : nullptr;
    const auto *Speaker = Party->FindByPredicate([&](const auto &M) { return M.PersistedEntityId == Commenter; });
    if (PC && Speaker) UMythicCognitiveBrainSubsystem::ShareReaction(*PC, *Speaker, CommenterImpact);
}

void UMythicPartySubsystem::EnterRestPhase(const FString &PlayerKey) {
    TArray<FMythicPartyMember> *Party = PlayerParties.Find(PlayerKey);
    if (!Party) {
        return;
    }

    for (FMythicPartyMember &Member : *Party) {
        Member.bInRestPhase = true;
    }

    PropagateBeliefs(PlayerKey);

    for (FMythicPartyMember &Member : *Party) {
        Member.LoyaltyScore = ComputeRestedLoyalty(Member.LoyaltyScore, RestLoyaltyRecovery);
        Member.BetrayalPressure = ComputeDecayedBetrayal(Member.BetrayalPressure, RestBetrayalDecay);
    }

    UE_LOG(LogMythParty, Verbose,
           TEXT("Player %s party entered rest. %d members, beliefs propagated."),
           *PlayerKey, Party->Num());
}

void UMythicPartySubsystem::ExitRestPhase(const FString &PlayerKey) {
    TArray<FMythicPartyMember> *Party = PlayerParties.Find(PlayerKey);
    if (!Party) {
        return;
    }

    for (FMythicPartyMember &Member : *Party) {
        Member.bInRestPhase = false;
    }
}


void UMythicPartySubsystem::PropagateBeliefs(const FString &PlayerKey) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicParty_PropagateBeliefs);

    TArray<FMythicPartyMember> *Party = PlayerParties.Find(PlayerKey);
    if (!Party || Party->Num() < 2) {
        return;
    }

    // Take one copy of each rumor so a single rest cannot advance it by several hops.
    TArray<FMythicBelief> News;
    for (const auto &Source : *Party) {
        for (const auto &Belief : Source.Memory.Beliefs) {
            if (ShouldShareBelief(Belief, MaxBeliefPropagationHops)) UMythicCognitiveBrainSubsystem::Remember(News, Belief);
        }
    }
    for (auto &Belief : News) {
        Belief.Confidence *= 1.f - BeliefPropagationDecay;
        ++Belief.PropagationHops;
        for (auto &Target : *Party) UMythicCognitiveBrainSubsystem::Remember(Target.Memory.Beliefs, Belief);
    }
}

bool UMythicPartySubsystem::ShouldShareBelief(const FMythicBelief &Belief, int32 MaxHops) {
    constexpr float MinConfidenceToShare = 0.3f;
    if (Belief.Confidence < MinConfidenceToShare) {
        return false;
    }

    if (Belief.PropagationHops >= MaxHops) {
        return false;
    }

    return true;
}

void UMythicPartySubsystem::SerializeBelief(FArchive &Ar, FMythicBelief &Belief) {
    Ar << Belief.EventTag;
    Ar << Belief.Confidence;
    Ar << Belief.FormationTime;
    Ar << Belief.Cell.X;
    Ar << Belief.Cell.Y;
    Ar << Belief.InvolvedFaction.Index;
    Ar << Belief.LastDecayTime;
    Ar << Belief.PropagationHops;
    Ar << Belief.SourceEventId;
}

float UMythicPartySubsystem::EvaluateLoyaltyImpact(
    const FMythicPartyMember &Member,
    const FMythicMoralAction &MoralAction) const {
    const auto *Database = LivingWorld ? LivingWorld->GetFactionDatabase() : nullptr;
    FMythicFactionData CompanionFactionData;
    if (!Database || !Database->GetFaction(Member.OriginalFaction, CompanionFactionData)) return 0.f;
    const auto *Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass) return 0.f;
    const auto Row = FMassEntityView::TryMakeView(Mass->GetEntityManager(), Member.SourceEntity);
    if (!Row.IsSet() || Row.GetFragmentData<FMythicIdentityFragment>().GetEntityId() != Member.PersistedEntityId) return 0.f;
    const auto *Personality = Row.GetFragmentDataPtr<FMythicPersonalityFragment>();
    FMythicPersonalityFragment Generated;
    if (!Personality) {
        Generated = FMythicNPCGenerator::GeneratePersonality(Row.GetFragmentData<FMythicIdentityFragment>().GetNameSeed(),
            CompanionFactionData.Ideology, LivingWorld->GetRoleCatalog().Find(Member.PersistedRoleTag));
        Personality = &Generated;
    }

    const EMythicMoralSeverity Severity = FMythicMoralSignature::EvaluateActionSeverity(
        MoralAction, CompanionFactionData.Ideology,
        CompanionFactionData.DisapproveThreshold,
        CompanionFactionData.CondemnThreshold,
        CompanionFactionData.HostileThreshold);

    const float TendWeight = Personality->VentWeights[static_cast<int32>(EMythicVentChannel::Tend)];
    const float MercyVal = MoralAction.AxisValues[static_cast<int32>(EMythicMoralAxis::Mercy)];
    return ComputeLoyaltyDelta(Severity, MercyVal, TendWeight);
}

float UMythicPartySubsystem::ComputeLoyaltyDelta(EMythicMoralSeverity Severity, float MercyAxisValue, float TendWeight) {
    switch (Severity) {
    case EMythicMoralSeverity::Hostile:
        return -0.10f;
    case EMythicMoralSeverity::Condemn:
        return -0.06f;
    case EMythicMoralSeverity::Disapprove:
        return -0.02f;
    case EMythicMoralSeverity::Ignore:
    default:
        if (MercyAxisValue > 0.0f) {
            return 0.03f * (0.5f + TendWeight);
        }
        return 0.01f;
    }
}

float UMythicPartySubsystem::ComputeRestedLoyalty(float CurrentLoyalty, float Recovery) {
    return FMath::Min(CurrentLoyalty + Recovery, 1.0f);
}

float UMythicPartySubsystem::ComputeDecayedBetrayal(float CurrentPressure, float Decay) {
    return FMath::Max(0.0f, CurrentPressure - Decay);
}

float UMythicPartySubsystem::ComputeBetrayalPressureGain(float LoyaltyDelta, float TriggerDelta, float Multiplier) {
    if (LoyaltyDelta < TriggerDelta) {
        return FMath::Abs(LoyaltyDelta) * Multiplier;
    }
    return 0.0f;
}

float UMythicPartySubsystem::ComputeForcedComplianceGain(float LoyaltyDelta, float TriggerDelta, float BaseMultiplier, float ForcedComplianceScale) {
    return ComputeBetrayalPressureGain(LoyaltyDelta, TriggerDelta, BaseMultiplier * ForcedComplianceScale);
}

void UMythicPartySubsystem::UpdateRoutes(FMassEntityManager &Manager) {
    if (CompanionEntities.IsEmpty()) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicParty_UpdateRoutes);
    for (auto &[Key, Members] : PlayerParties) {
        if (Members.IsEmpty()) continue;
        const auto *Leader = GetLeaderPawn(Key);
        const float Clearance = Leader ? Leader->GetSimpleCollisionRadius() : 0.f;
        const auto Center = Leader ? Leader->GetActorLocation() : FVector::ZeroVector;
        for (auto &Member : Members) {
            auto Row = FMassEntityView::TryMakeView(Manager, Member.SourceEntity);
            if (!Row.IsSet() || Row.GetFragmentData<FMythicIdentityFragment>().GetEntityId() != Member.PersistedEntityId) continue;
            auto *Agent = Row.GetFragmentDataPtr<FMythicNpcAgentFragment>();
            if (!Agent) continue;
            Member.Position = Row.GetFragmentData<FTransformFragment>().GetTransform().GetLocation();
            const float Radius = Row.GetFragmentData<FMythicCombatCapsuleFragment>().Radius;
            FVector Goal = Member.RallyPoint;
            if (Member.bFollowing) {
                const auto Away = Member.Position - Center;
                const float StandOff = Clearance + Radius;
                Goal = Leader && Away.SizeSquared2D() > FMath::Square(StandOff)
                    ? Center + Away.GetSafeNormal2D() * StandOff : Member.Position;
            }
            const bool bMove = FVector::DistSquaredXY(Member.Position, Goal) > FMath::Square(Radius);
            const bool bChanged = !Agent->bInParty || Agent->bTravel != bMove;
            Agent->bInParty = true;
            if (Agent->bErrand) continue;
            Agent->bTravel = bMove;
            if (bChanged) {
                Agent->Destination = Goal;
                if (!Agent->bEngaged && !Agent->bEscaping) Agent->bReplan = true;
            } else if (bMove && FVector::DistSquaredXY(Agent->Destination, Goal) > FMath::Square(Radius)) {
                Agent->Destination = Goal;
                if (!Agent->bEngaged && !Agent->bEscaping) Agent->bRefresh = true;
            }
        }
    }
}

int32 UMythicPartySubsystem::IssueOrders(const FString &PlayerKey, EMythicCompanionOrder Order, const FVector &Location,
    FMythicEntityId Target) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicParty_IssueOrders);
    const int32 Count = PartyView(PlayerKey).Num();
    if (!Count) return 0;
    if (Order == EMythicCompanionOrder::AttackTarget) {
        const auto LeaderId = MythicCurrency::ResolveEntityId(GetLeaderPawn(PlayerKey));
        if (!Target.IsValid() || FindLeaderKey(Target)
            || !UMythicCombatRelationshipLibrary::CanHarm(GetWorld(), LeaderId, Target)
            || !UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(GetWorld(), LeaderId, Target)) return 0;
    }
    // A departing member swaps places with the last member.
    int32 Accepted = 0;
    for (int32 i = Count - 1; i >= 0; --i) {
        if (IssueCompanionOrder(PlayerKey, i, Order, Location, Target)) ++Accepted;
    }
    return Accepted;
}

bool UMythicPartySubsystem::IssueCompanionOrder(const FString &PlayerKey, int32 MemberIndex, EMythicCompanionOrder Order,
    const FVector &Location, const FMythicEntityId &Target) {
    auto *Party = PlayerParties.Find(PlayerKey);
    const auto *Grid = LivingWorld ? LivingWorld->GetTerritoryGrid() : nullptr;
    const auto *Leader = GetLeaderPawn(PlayerKey);
    if (!Party || !Party->IsValidIndex(MemberIndex) || !Grid || !Leader) return false;
    auto &Member = (*Party)[MemberIndex];
    const auto Companion = Member.PersistedEntityId;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    auto Row = MythicCurrency::ResolveNpc(*GetWorld(), Companion);
    if (!LivingWorld->CanRespond(Row, Companion, Now) || Row.GetEntity() != Member.SourceEntity) return false;
    auto *Fight = Row.GetFragmentDataPtr<FMythicNpcFightFragment>();
    if (!Fight) return false;
    FGameplayTag OrderTag = TAG_LIVINGWORLD_ACTION_SOCIAL_RALLY;
    FVector Point;
    float OrderLoyaltyDelta = 0.f;
    switch (Order) {
    case EMythicCompanionOrder::AttackTarget: {
        const auto Enemy = MythicCurrency::ResolveNpc(*GetWorld(), Target);
        const auto *Pose = Enemy.IsSet() ? Enemy.GetFragmentDataPtr<FTransformFragment>() : nullptr;
        if (!Pose || Fight->Reach <= 0.f) return false;
        if (Member.OriginalFaction.IsValid()
            && Enemy.GetFragmentData<FMythicIdentityFragment>().GetFaction() == Member.OriginalFaction) return false;
        Point = Pose->GetTransform().GetLocation();
        OrderTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
        OrderLoyaltyDelta = EvaluateLoyaltyImpact(Member, FMythicMoralSignature::MakeKillActionMoralVector());
        Fight->Order(Target, Now);
        break;
    }
    case EMythicCompanionOrder::Follow:
        Point = Leader->GetActorLocation();
        break;
    case EMythicCompanionOrder::Hold:
        Point = Row.GetFragmentData<FTransformFragment>().GetTransform().GetLocation();
        break;
    case EMythicCompanionOrder::MoveTo:
        if (Location.ContainsNaN()) return false;
        Point = Location;
        break;
    default:
        return false;
    }
    if (Order != EMythicCompanionOrder::AttackTarget) {
        if (Fight->bOrdered) {
            Fight->Focus = {};
            Fight->bOrdered = false;
            Fight->RememberUntil = 0.;
        }
        Member.bFollowing = Order == EMythicCompanionOrder::Follow;
        Member.RallyPoint = Point;
    }
    const auto OrderCell = Grid->WorldToCell(Point);
    const bool bConflict = Order == EMythicCompanionOrder::AttackTarget && OrderLoyaltyDelta < BetrayalTriggerDelta;
    if (bConflict) {
        Member.LoyaltyScore = FMath::Clamp(Member.LoyaltyScore + OrderLoyaltyDelta, 0.0f, 1.0f);
        Member.BetrayalPressure += ComputeForcedComplianceGain(
            OrderLoyaltyDelta, BetrayalTriggerDelta, BetrayalPressureMultiplier, ForcedComplianceScale);

        FMythicWorldEvent Event;
        Event.EventTag = TAG_WORLD_ACTION_BETRAYAL;
        Event.PrimaryFaction = Member.OriginalFaction;
        Event.Significance = 0.6f;
        Event.CategoryFlags = EMythicEventCategory::Social;
        LivingWorld->SubmitWorldEvent(Event);
    }

    FMythicBelief OrderBelief;
    OrderBelief.EventTag = OrderTag;
    OrderBelief.Cell = OrderCell;
    OrderBelief.InvolvedFaction = Member.OriginalFaction;
    OrderBelief.Confidence = 1.0f;
    OrderBelief.FormationTime = Now;
    UMythicCognitiveBrainSubsystem::Remember(Member.Memory.Beliefs, OrderBelief);
    if (bConflict) {
        CheckCompanionThresholds(PlayerKey, MemberIndex);
    }
    return true;
}

void UMythicPartySubsystem::CheckCompanionThresholds(const FString &PlayerKey, int32 MemberIndex) {
    TArray<FMythicPartyMember> *Party = PlayerParties.Find(PlayerKey);
    if (!Party || !Party->IsValidIndex(MemberIndex)) {
        return;
    }

    const FMythicPartyMember &Member = (*Party)[MemberIndex];

    if (Member.BetrayalPressure >= BetrayalThreshold) {
        HandleCompanionBetrayal(PlayerKey, MemberIndex);
        return;
    }

    if (Member.LoyaltyScore <= LoyaltyDepartureThreshold) {
        HandleCompanionDeparture(PlayerKey, MemberIndex);
    }
}

void UMythicPartySubsystem::HandleCompanionDeparture(const FString &PlayerKey, int32 MemberIndex) {
    TArray<FMythicPartyMember> *Party = PlayerParties.Find(PlayerKey);
    if (!Party || !Party->IsValidIndex(MemberIndex)) {
        return;
    }

    const FMythicPartyMember &Member = (*Party)[MemberIndex];

    UE_LOG(LogMythParty, Log,
           TEXT("Companion departing Player %s party (Loyalty=%.2f below threshold %.2f)"),
           *PlayerKey, Member.LoyaltyScore, LoyaltyDepartureThreshold);

    if (LivingWorld) {
        FMythicWorldEvent Event;
        Event.PrimaryFaction = Member.OriginalFaction;
        Event.Significance = 0.4f;
        Event.CategoryFlags = EMythicEventCategory::Social;
        LivingWorld->SubmitWorldEvent(Event);
    }

    NotifyCompanionLost(PlayerKey, Member, false);
    RemoveMemberAt(*Party, MemberIndex);
}

void UMythicPartySubsystem::HandleCompanionBetrayal(const FString &PlayerKey, int32 MemberIndex) {
    TArray<FMythicPartyMember> *Party = PlayerParties.Find(PlayerKey);
    if (!Party || !Party->IsValidIndex(MemberIndex)) {
        return;
    }

    FMythicPartyMember &Member = (*Party)[MemberIndex];

    UE_LOG(LogMythParty, Warning,
           TEXT("Companion BETRAYAL! Player %s (Pressure=%.2f exceeded threshold %.2f)"),
           *PlayerKey, Member.BetrayalPressure, BetrayalThreshold);

    if (LivingWorld) {
        FMythicWorldEvent Event;
        Event.EventTag = TAG_WORLD_ACTION_BETRAYAL;
        Event.PrimaryFaction = Member.OriginalFaction;
        Event.PerpEntityId = Member.PersistedEntityId;
        if (const auto *Grid = LivingWorld->GetTerritoryGrid()) Event.Cell = Grid->WorldToCell(Member.Position);
        Event.Significance = 0.9f;
        Event.CategoryFlags = EMythicEventCategory::Social | EMythicEventCategory::Combat;
        LivingWorld->SubmitWorldEvent(Event);
    }

    NotifyCompanionLost(PlayerKey, Member, true);
    RemoveMemberAt(*Party, MemberIndex);
}

void UMythicPartySubsystem::Serialize(FArchive &Ar) {
    FCheckpoint Pending;
    SerializeCheckpoint(Ar, Pending, LivingWorld ? LivingWorld->GetPersistentNPCRegistry() : nullptr);
    if (Ar.IsLoading() && !Ar.IsError() && !InstallCheckpoint(MoveTemp(Pending))) Ar.SetError();
}

void UMythicPartySubsystem::SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending, const UMythicPersistentNPCRegistry *IdentityRegistry) {
    int32 Version = SaveVersion;
    Ar << Version;
    if (Ar.IsLoading() && Version != SaveVersion) {
        Ar.SetError();
        return;
    }

    const bool bLoad = Ar.IsLoading();
    auto SerializeCount = [&](int32 Count) {
        Ar << Count;
        if (bLoad && (Count < 0 || Count > Ar.TotalSize() - Ar.Tell())) Ar.SetError();
        return Count;
    };
    TSet<FMythicEntityId> RestoredEntityIds;
    auto SerializeMembers = [&](TArray<FMythicPartyMember> &Party) {
        const int32 MemberCount = SerializeCount(Party.Num());
        for (int32 m = 0; m < MemberCount && !Ar.IsError(); ++m) {
            auto &Member = bLoad ? Party.AddDefaulted_GetRef() : Party[m];
            Ar << Member.OriginalFaction.Index << Member.LoyaltyScore << Member.BetrayalPressure;
            Ar << Member.JoinTime << Member.bInRestPhase << Member.CachedDisplayName;
            SerializePartyEntityId(Ar, Member.PersistedEntityId);
            Ar << Member.PersistedTrueFaction.Index << Member.PersistedSpawnCell.X << Member.PersistedSpawnCell.Y;
            Ar << Member.PersistedRoleTag << Member.Position << Member.RallyPoint << Member.bFollowing;
            if (bLoad) {
                const auto &Id = Member.PersistedEntityId;
                if (Ar.IsError() || !FMath::IsFinite(Member.LoyaltyScore)
                    || !FMath::IsFinite(Member.BetrayalPressure) || !FMath::IsFinite(Member.JoinTime)
                    || Member.Position.ContainsNaN() || Member.RallyPoint.ContainsNaN()
                    || !Member.PersistedRoleTag.IsValid() || !IdentityRegistry || !IdentityRegistry->ContainsEntityIdentity(Id)
                    || IdentityRegistry->IsPermaDead(Id) || RestoredEntityIds.Contains(Id)) {
                    Ar.SetError();
                    return;
                }
                RestoredEntityIds.Add(Id);
            }

            auto &Beliefs = Member.Memory.Beliefs;
            const int32 BeliefCount = SerializeCount(Beliefs.Num());
            for (int32 b = 0; b < BeliefCount && !Ar.IsError(); ++b) {
                SerializeBelief(Ar, bLoad ? Beliefs.AddDefaulted_GetRef() : Beliefs[b]);
            }
        }
    };

    const int32 PartyCount = SerializeCount(PlayerParties.Num());
    if (bLoad) {
        for (int32 p = 0; p < PartyCount && !Ar.IsError(); ++p) {
            FString PlayerKey;
            Ar << PlayerKey;
            if (Ar.IsError() || PlayerKey.IsEmpty() || Pending.Contains(PlayerKey)) {
                Ar.SetError();
                return;
            }
            SerializeMembers(Pending.Add(PlayerKey));
        }
    } else {
        for (auto &Pair : PlayerParties) {
            Ar << Pair.Key;
            SerializeMembers(Pair.Value);
        }
    }
}

bool UMythicPartySubsystem::InstallCheckpoint(FCheckpoint &&Pending) {
    ResetParties();
    PlayerParties = MoveTemp(Pending);
    if (!RestoreMembers()) return false;
    RebuildCompanionIndices();
    return true;
}

bool UMythicPartySubsystem::RestoreMembers() {
    if (PlayerParties.IsEmpty()) return true;
    auto *Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    const auto *Registry = LivingWorld ? LivingWorld->GetPersistentNPCRegistry() : nullptr;
    const auto *Grid = LivingWorld ? LivingWorld->GetTerritoryGrid() : nullptr;
    if (!Mass || !Registry || !Grid) return false;

    TArray<FMythicNpcSpawn> Rows;
    TArray<FMythicPartyMember *> Slots;
    for (auto &[Key, Members] : PlayerParties) {
        for (auto &Member : Members) {
            const auto *Record = Registry->FindIdentityRecord(Member.PersistedEntityId);
            if (!Record || Record->IsPermaDead()) return false;
            auto &Spawn = Rows.AddDefaulted_GetRef();
            Spawn.Identity = MythicNpcSpawner::ProjectNpc(*Record, Grid->WorldToCell(Member.Position),
                LivingWorld->GetRoleCatalog().Kind, Member.PersistedRoleTag, Member.OriginalFaction, Member.PersistedTrueFaction);
            Spawn.Identity.bHasSpawnOverride = true;
            Spawn.Identity.SpawnOverridePos = Member.Position;
            Spawn.Schedule.HomeCell = Spawn.Schedule.WorkCell = Member.PersistedSpawnCell;
            Spawn.Schedule.Phase = EMythicSchedulePhase::Idle;
            Slots.Add(&Member);
        }
    }
    const auto Entities = MythicNpcSpawner::CreateNpcs(Mass->GetMutableEntityManager(), Rows);
    if (Entities.Num() != Slots.Num()) return false;
    for (int32 i = 0; i < Slots.Num(); ++i) Slots[i]->SourceEntity = Entities[i];
    return true;
}