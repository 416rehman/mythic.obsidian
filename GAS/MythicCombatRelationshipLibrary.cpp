#include "GAS/MythicCombatRelationshipLibrary.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "AIController.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Party/PartySubsystem.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameModes/MythicTags_Session.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/AttributeSets/Shared/MythicLifeState.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GameplayEffect.h"
#include "GAS/Mounts/MythicMount.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/Harvesting/MythicHarvestClaimMembershipSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

namespace {
/**
 * The PlayerState whose ability system an actor carries. APawn::UnPossessed clears the pawn's PlayerState (mounting
 * unpossesses the rider's character while it stays the ASC avatar), so this is the owner the instigator walk misses.
 */
const AMythicPlayerState *ResolveAbilitySystemOwnerState(const AActor *Actor) {
    const UAbilitySystemComponent *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Actor);
    return ASC ? Cast<AMythicPlayerState>(ASC->GetOwnerActor()) : nullptr;
}

const AMythicPlayerState *ResolvePlayer(const AActor *Actor) {
    if (const auto *Player = Cast<AMythicPlayerState>(Actor)) {
        return Player;
    }
    APawn *Pawn = nullptr;
    AController *Controller = nullptr;
    APlayerState *PlayerState = nullptr;
    UMythicGameplayEffectContextLibrary::ResolveInstigator(const_cast<AActor *>(Actor), Pawn, Controller, PlayerState);
    const auto *Player = Cast<AMythicPlayerState>(PlayerState);
    return Player ? Player : ResolveAbilitySystemOwnerState(Actor);
}

const AMythicPlayerState *ResolvePlayerForEntity(const UWorld *World, const FMythicEntityId &EntityId) {
    if (!World || !EntityId.IsValid()) {
        return nullptr;
    }
    const auto *Players = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    return Players ? Players->GetPlayerStateForEntity(EntityId) : nullptr;
}

const AActor *ResolveActorForEntity(const UWorld *World, const FMythicEntityId &EntityId) {
    if (!World || !EntityId.IsValid()) {
        return nullptr;
    }
    if (const auto *Players = World->GetSubsystem<UMythicPlayerRegistrySubsystem>()) {
        if (const APawn *Pawn = Players->GetPawnForEntity(EntityId)) {
            return Pawn;
        }
    }
    if (const auto *Events = World->GetSubsystem<UMythicActionEventSubsystem>()) {
        if (const auto *Entry = Events->GetCombatLifeStates().FindEntry(EntityId); Entry && Entry->BoundActor.IsValid()) {
            return Entry->BoundActor.Get();
        }
    }
    if (const auto *Presentation = World->GetSubsystem<UMythicEntityPresentationRegistry>()) {
        FMythicEntityPresentationInstance Instance;
        if (Presentation->FindAuthorityInstance(EntityId, Instance)) {
            if (const auto *Comp = Presentation->ResolvePresentationComponent(Instance)) {
                return Comp->GetOwner();
            }
        }
    }
    return nullptr;
}

bool ResolveFactionForEntity(const UWorld &World, const FMythicEntityId &EntityId, FMythicFactionId &OutFaction) {
    OutFaction = {};
    if (!EntityId.IsValid()) {
        return false;
    }
    FMassEntityHandle MassEntity;
    if (const auto *Events = World.GetSubsystem<UMythicActionEventSubsystem>()) {
        if (const auto *Entry = Events->GetCombatLifeStates().FindEntry(EntityId)) {
            MassEntity = FMythicLifeRules::ResolveMassEntity(&World, Entry->BoundActor.Get(), Entry->MassEntity);
        }
    }
    if (!MassEntity.IsSet()) {
        if (const AActor *Actor = ResolveActorForEntity(&World, EntityId)) {
            MassEntity = FMythicLifeRules::ResolveMassEntity(&World, Actor);
        }
    }
    if (MassEntity.IsSet()) {
        if (const auto *Mass = World.GetSubsystem<UMassEntitySubsystem>()) {
            const FMassEntityManager &Manager = Mass->GetEntityManager();
            if (Manager.IsEntityValid(MassEntity)) {
                if (const auto *Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(MassEntity)) {
                    OutFaction = Identity->Faction;
                    return OutFaction.IsValid();
                }
            }
        }
    }
    if (const auto *LivingWorld = World.GetSubsystem<UMythicLivingWorldSubsystem>()) {
        if (const auto *Registry = LivingWorld->GetPersistentNPCRegistry()) {
            if (const FMythicResidentRecord *Resident = Registry->FindResident(EntityId)) {
                OutFaction = Resident->Faction;
                return OutFaction.IsValid();
            }
        }
    }
    return false;
}

ETeamAttitude::Type ResolveMassTeamAttitude(const UWorld &World, const FMythicEntityId &ObserverId, const FMythicEntityId &OtherId) {
    const auto *LivingWorld = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto *FactionDB = LivingWorld ? LivingWorld->GetFactionDatabase() : nullptr;
    if (!FactionDB) {
        return ETeamAttitude::Neutral;
    }
    const auto *StandingDefaults = GetDefault<UMythicFactionStandingComponent>();
    if (!StandingDefaults) {
        return ETeamAttitude::Neutral;
    }
    const float DefaultHostile = StandingDefaults->GetHostileThreshold();
    const float DefaultFriendly = StandingDefaults->GetFriendlyThreshold();

    const AMythicPlayerState *ObserverPS = ResolvePlayerForEntity(&World, ObserverId);
    const AMythicPlayerState *OtherPS = ResolvePlayerForEntity(&World, OtherId);
    const bool bObserverPlayer = ObserverPS != nullptr || UMythicCombatRelationshipLibrary::IsPlayerEntity(&World, ObserverId);
    const bool bOtherPlayer = OtherPS != nullptr || UMythicCombatRelationshipLibrary::IsPlayerEntity(&World, OtherId);
    if (bObserverPlayer != bOtherPlayer) {
        const AMythicPlayerState *PlayerPS = bObserverPlayer ? ObserverPS : OtherPS;
        const FMythicEntityId &NpcId = bObserverPlayer ? OtherId : ObserverId;
        FMythicFactionId NpcFaction;
        if (!ResolveFactionForEntity(World, NpcId, NpcFaction)) {
            return ETeamAttitude::Neutral;
        }
        FMythicFactionData FactionData;
        if (FactionDB->GetFaction(NpcFaction, FactionData) && !FactionData.bCanNegotiate) {
            return ETeamAttitude::Hostile;
        }
        if (const auto *Standing = PlayerPS ? PlayerPS->GetFactionStanding() : nullptr) {
            const float Value = Standing->GetStanding(NpcFaction);
            return UMythicFactionDatabase::BandStanding(Value, Standing->GetHostileThreshold(), Standing->GetFriendlyThreshold());
        }
        return ETeamAttitude::Neutral;
    }

    FMythicFactionId SourceFaction, TargetFaction;
    if (!ResolveFactionForEntity(World, ObserverId, SourceFaction) || !ResolveFactionForEntity(World, OtherId, TargetFaction)) {
        return ETeamAttitude::Neutral;
    }
    if (SourceFaction == TargetFaction) {
        return ETeamAttitude::Friendly;
    }
    const float Stance = FactionDB->GetRelationStandingBaseline(FactionDB->GetRelationship(SourceFaction, TargetFaction));
    return UMythicFactionDatabase::BandStanding(Stance, DefaultHostile, DefaultFriendly);
}

const FString *BorrowOwnerKey(const UWorld *World, const FMythicEntityId &EntityId, const AMythicPlayerState *Player, FString &Session) {
    if (Player) {
        const auto &Id = Player->GetPersistentCharacterId();
        if (!Id.IsEmpty()) {
            return &Id;
        }
        Session = Player->GetCanonicalPlayerKey();
        return &Session;
    }
    if (EntityId.IsValid() && World) {
        const auto *Parties = World->GetSubsystem<UMythicPartySubsystem>();
        return Parties ? Parties->FindLeaderKey(EntityId) : nullptr;
    }
    return nullptr;
}

const FString *BorrowOwnerKey(const AActor *Actor, const AMythicPlayerState *Player, FString &Session) {
    if (Player) {
        const auto &Id = Player->GetPersistentCharacterId();
        if (!Id.IsEmpty()) {
            return &Id;
        }
        Session = Player->GetCanonicalPlayerKey();
        return &Session;
    }
    if (const auto *Mount = Cast<AMythicMount>(Actor)) {
        return &Mount->OwnerPlayerKey;
    }
    if (Actor) {
        return BorrowOwnerKey(Actor->GetWorld(), MythicCurrency::ResolveEntityId(Actor), nullptr, Session);
    }
    return nullptr;
}

EMythicCombatRelation ResolveOwnersFromKeys(const UWorld *World, const FString *SourceKey, const FString *TargetKey,
                                            bool bSourcePlayer, bool bTargetPlayer) {
    if (!SourceKey || SourceKey->IsEmpty() || !TargetKey || TargetKey->IsEmpty()) {
        return EMythicCombatRelation::NPC;
    }
    bool bSameParty = false;
    if (*SourceKey != *TargetKey) {
        const auto *Membership = World ? World->GetSubsystem<UMythicHarvestClaimMembershipSubsystem>() : nullptr;
        FGuid SourceParty, TargetParty;
        bSameParty = Membership && Membership->TryResolveParty(*SourceKey, SourceParty)
            && Membership->TryResolveParty(*TargetKey, TargetParty) && SourceParty == TargetParty;
    }
    return FMythicCombatRelationshipRules::RelationFromKeys(false, *SourceKey, *TargetKey,
        bSourcePlayer, bTargetPlayer, bSameParty);
}

template <typename TargetOwner>
EMythicCombatRelation ResolveOwners(const AActor *Source, const AActor *Target,
                                    const AMythicPlayerState *SourcePlayer, TargetOwner &&GetTargetPlayer) {
    FString SourceSession, TargetSession;
    const auto *SourceKey = BorrowOwnerKey(Source, SourcePlayer, SourceSession);
    if (!SourceKey || SourceKey->IsEmpty()) {
        return EMythicCombatRelation::NPC;
    }
    const auto *TargetKey = BorrowOwnerKey(Target, GetTargetPlayer(), TargetSession);
    if (!TargetKey || TargetKey->IsEmpty()) {
        return EMythicCombatRelation::NPC;
    }
    return ResolveOwnersFromKeys(Source ? Source->GetWorld() : nullptr, SourceKey, TargetKey,
        UMythicCombatRelationshipLibrary::IsPlayerPawn(Source), UMythicCombatRelationshipLibrary::IsPlayerPawn(Target));
}

bool AllowsLiveHarm(const UWorld *World, EMythicCombatRelation Relation) {
    if (Relation == EMythicCombatRelation::Self || Relation == EMythicCombatRelation::NPC) {
        return true;
    }
    return FMythicCombatRelationshipRules::IsHarmAllowed(
        Relation,
        AMythicGameState::ResolveSessionRuleBool(World, SESSION_RULE_FRIENDLYFIRE),
        AMythicGameState::ResolveSessionRuleBool(World, SESSION_RULE_PVP));
}

bool AllowsLiveHarm(const AActor *Source, EMythicCombatRelation Relation) {
    return AllowsLiveHarm(Source ? Source->GetWorld() : nullptr, Relation);
}
}

FMythicEntityId UMythicCombatRelationshipLibrary::ResolveEntityId(const AActor *Actor) {
    return MythicCurrency::ResolveEntityId(Actor);
}

FString UMythicCombatRelationshipLibrary::ResolveOwnerKey(const AActor *Actor) {
    FString Session;
    const FString *Key = Actor ? BorrowOwnerKey(Actor, ResolvePlayer(Actor), Session) : nullptr;
    return Key ? *Key : FString();
}

FString UMythicCombatRelationshipLibrary::ResolveOwnerKey(const UWorld *World, const FMythicEntityId &EntityId) {
    FString Session;
    const FString *Key = (World && EntityId.IsValid())
        ? BorrowOwnerKey(World, EntityId, ResolvePlayerForEntity(World, EntityId), Session) : nullptr;
    return Key ? *Key : FString();
}

bool UMythicCombatRelationshipLibrary::IsPlayerPawn(const AActor *Actor) {
    if (!Actor) {
        return false;
    }
    if (Actor->IsA<APlayerState>()) {
        return true;
    }
    const APawn *Pawn = Cast<APawn>(Actor);
    if (!Pawn || Pawn->IsA<AMythicMount>()) {
        return false;
    }
    return Pawn->GetPlayerState() != nullptr || ResolveAbilitySystemOwnerState(Pawn) != nullptr;
}

bool UMythicCombatRelationshipLibrary::IsPlayerEntity(const UWorld *World, const FMythicEntityId &EntityId) {
    if (!World || !EntityId.IsValid()) {
        return false;
    }
    if (EntityId.GetDomain() == EMythicEntityDomain::PlayerCharacter) {
        return true;
    }
    const auto *Players = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    return Players && Players->GetPlayerStateForEntity(EntityId) != nullptr;
}

EMythicCombatRelation UMythicCombatRelationshipLibrary::Resolve(const AActor *Source, const AActor *Target) {
    if (!Source || !Target) {
        return EMythicCombatRelation::NPC;
    }
    if (Source == Target) {
        return EMythicCombatRelation::Self;
    }
    return ResolveOwners(Source, Target, ResolvePlayer(Source), [Target] { return ResolvePlayer(Target); });
}

EMythicCombatRelation UMythicCombatRelationshipLibrary::Resolve(const UWorld *World, const FMythicEntityId &SourceEntityId,
                                                                const FMythicEntityId &TargetEntityId) {
    if (!World || !SourceEntityId.IsValid() || !TargetEntityId.IsValid()) {
        return EMythicCombatRelation::NPC;
    }
    if (SourceEntityId == TargetEntityId) {
        return EMythicCombatRelation::Self;
    }
    FString SourceSession, TargetSession;
    const FString *SourceKey = BorrowOwnerKey(World, SourceEntityId, ResolvePlayerForEntity(World, SourceEntityId), SourceSession);
    const FString *TargetKey = BorrowOwnerKey(World, TargetEntityId, ResolvePlayerForEntity(World, TargetEntityId), TargetSession);
    return ResolveOwnersFromKeys(World, SourceKey, TargetKey, IsPlayerEntity(World, SourceEntityId), IsPlayerEntity(World, TargetEntityId));
}

bool UMythicCombatRelationshipLibrary::CanHarm(const AActor *Source, const AActor *Target) {
    return AllowsLiveHarm(Source, Resolve(Source, Target));
}

bool UMythicCombatRelationshipLibrary::CanHarm(const UWorld *World, const FMythicEntityId &SourceEntityId,
                                               const FMythicEntityId &TargetEntityId) {
    return AllowsLiveHarm(World, Resolve(World, SourceEntityId, TargetEntityId));
}

FMythicHarmScope::FMythicHarmScope(const UMythicGameplayAbility &Ability, const AActor *Source)
    : Attacker(Source), World(IsValid(Source) && Source->GetNetMode() != NM_Client ? Source->GetWorld() : nullptr),
      Roster(World ? World->GetSubsystem<UMythicHarvestClaimMembershipSubsystem>() : nullptr),
      Companions(World ? World->GetSubsystem<UMythicPartySubsystem>() : nullptr),
      Sequence(++Ability.HarmSequence), Binding(Ability.ActiveHarmScope, this) {
    check(IsInGameThread());
}

FMythicHarmScope *FMythicHarmScope::Find(const UMythicGameplayAbility &Ability) {
    return Ability.ActiveHarmScope;
}

void FMythicHarmScope::Bind(const UMythicGameplayAbility &Ability, const FGameplayEffectContextHandle &Handle) {
    if (auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle)) {
        const auto *Scope = Find(Ability);
        Context->HarmSequence = Scope && Handle.GetAbilityInstance_NotReplicated() == &Ability ? Scope->Sequence : 0;
    }
}

bool FMythicHarmScope::Admit(const UMythicGameplayAbility &Ability, const AActor *Source, const AActor *Target) {
    auto *Scope = Find(Ability);
    return Scope ? Scope->Check(Source, Target) : UMythicCombatRelationshipLibrary::CanHarm(Source, Target);
}

bool FMythicHarmScope::Admit(const UMythicGameplayAbility &Ability, const UWorld *World,
                             const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId) {
    auto *Scope = Find(Ability);
    return Scope ? Scope->Check(World, SourceEntityId, TargetEntityId)
        : UMythicCombatRelationshipLibrary::CanHarm(World, SourceEntityId, TargetEntityId);
}

bool FMythicHarmScope::Allows(const FGameplayEffectSpec &Spec, const AActor *Source, const AActor *Target) {
    // A disconnected player cannot turn a PvP effect into world damage against health or a shield.
    if (!Source) {
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
        if (Context && Context->StatusSource.GetDomain() == EMythicEntityDomain::PlayerCharacter
            && UMythicCombatRelationshipLibrary::IsPlayerPawn(Target)) return false;
    }
    if (!Spec.Def || Spec.Def->DurationPolicy != EGameplayEffectDurationType::Instant || Spec.GetPeriod() > 0.f) {
        return UMythicCombatRelationshipLibrary::CanHarm(Source, Target);
    }
    return Allows(Spec.GetContext(), Source, Target);
}

bool FMythicHarmScope::Allows(const FGameplayEffectSpec &Spec, const UWorld *World,
                              const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId) {
    if (!SourceEntityId.IsValid()) {
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
        if (Context && Context->StatusSource.GetDomain() == EMythicEntityDomain::PlayerCharacter
            && UMythicCombatRelationshipLibrary::IsPlayerEntity(World, TargetEntityId)) return false;
    }
    if (!Spec.Def || Spec.Def->DurationPolicy != EGameplayEffectDurationType::Instant || Spec.GetPeriod() > 0.f) {
        return UMythicCombatRelationshipLibrary::CanHarm(World, SourceEntityId, TargetEntityId);
    }
    return Allows(Spec.GetContext(), World, SourceEntityId, TargetEntityId);
}

FMythicHarmScope *FMythicHarmScope::Find(const FGameplayEffectContextHandle &Handle) {
    const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (Context && Context->HarmSequence) {
        const auto *Ability = Cast<UMythicGameplayAbility>(Handle.GetAbilityInstance_NotReplicated());
        auto *Scope = Ability ? Find(*Ability) : nullptr;
        if (Scope && Scope->Sequence == Context->HarmSequence) {
            return Scope;
        }
    }
    return nullptr;
}

bool FMythicHarmScope::Allows(const FGameplayEffectContextHandle &Handle, const AActor *Source, const AActor *Target) {
    auto *Scope = Find(Handle);
    return Scope ? Scope->Check(Source, Target) : UMythicCombatRelationshipLibrary::CanHarm(Source, Target);
}

bool FMythicHarmScope::Allows(const FGameplayEffectContextHandle &Handle, const UWorld *World,
                              const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId) {
    auto *Scope = Find(Handle);
    return Scope ? Scope->Check(World, SourceEntityId, TargetEntityId)
        : UMythicCombatRelationshipLibrary::CanHarm(World, SourceEntityId, TargetEntityId);
}

MythicCombat::FHitRollKey FMythicHarmScope::ClaimHit(const FGameplayEffectContextHandle &Handle, AActor *Source, AActor *Target) {
    auto *Scope = Find(Handle);
    if (!Scope) {
        return MythicCombat::ReserveHit(Source, Target);
    }
    // GAS expands actor arrays inside one target-data entry. Only the first occurrence owns the swing's reservation.
    MythicCombat::FHitRollKey Key;
    if (Target && Scope->PendingTarget == Target) {
        Scope->PendingTarget.Reset();
        Key = FMythicGameplayEffectContext::ExtractEffectContext(Handle)->SourceRolls;
    }
    if (!Key.IsValid()) {
        Key = MythicCombat::ReserveHit(Source, Target);
    }
    if (auto *Verdict = Scope->Verdicts.Find(Target)) {
        Verdict->LastHit = Key;
    }
    return Key;
}

MythicCombat::FHitRollKey FMythicHarmScope::StatusHit(const UMythicGameplayAbility &Ability, AActor *Source, AActor *Target) {
    if (const auto *Scope = Find(Ability)) {
        if (const auto *Verdict = Scope->Verdicts.Find(Target); Verdict && Verdict->LastHit.IsValid()) {
            return Verdict->LastHit;
        }
    }
    return MythicCombat::ReserveHit(Source, Target);
}

bool FMythicHarmScope::FParticipant::Read(const AActor *Actor) {
    if (!IsValid(Actor) || !Actor->HasAuthority() || !Actor->IsA<APawn>() || Actor->IsA<AMythicMount>()) {
        return false;
    }
    Player = ResolvePlayer(Actor);
    if (Player) {
        Identity = Player->GetPersistentEntityId();
        KeyRevision = Player->GetCharacterKeyRevision();
        SessionId = Player->GetPlayerId();
        bPlayerPawn = UMythicCombatRelationshipLibrary::IsPlayerPawn(Actor);
        return true;
    }
    Identity = MythicCurrency::ResolveEntityId(Actor);
    return Identity.IsValid();
}

bool FMythicHarmScope::FParticipant::Read(const UWorld *QueryWorld, const FMythicEntityId &InIdentity) {
    if (!QueryWorld || !InIdentity.IsValid()) {
        return false;
    }
    Player = ResolvePlayerForEntity(QueryWorld, InIdentity);
    if (Player) {
        Identity = Player->GetPersistentEntityId();
        KeyRevision = Player->GetCharacterKeyRevision();
        SessionId = Player->GetPlayerId();
        const auto *Players = QueryWorld->GetSubsystem<UMythicPlayerRegistrySubsystem>();
        bPlayerPawn = Players && Players->GetPawnForEntity(InIdentity) != nullptr;
        return true;
    }
    Identity = InIdentity;
    return true;
}

bool FMythicHarmScope::FParticipant::operator==(const FParticipant &Other) const {
    return Player == Other.Player && Identity == Other.Identity && KeyRevision == Other.KeyRevision
        && SessionId == Other.SessionId && bPlayerPawn == Other.bPlayerPawn;
}

bool FMythicHarmScope::Check(const AActor *Source, const AActor *Target) {
    // Pre-hit abilities can change possession, party or the person represented by a pooled body.
    FParticipant CurrentSource, CurrentTarget;
    if (!World || !CurrentSource.Read(Attacker) || !CurrentTarget.Read(Target)
        || (Source != Attacker && (!CurrentSource.bPlayerPawn || Source != CurrentSource.Player))
        || Attacker == Target || Attacker->GetWorld() != World || Target->GetWorld() != World) {
        return UMythicCombatRelationshipLibrary::CanHarm(Source, Target);
    }
    const uint64 CurrentRoster = Roster ? Roster->GetLatestRosterRevision() : 0;
    const uint64 CurrentBindings = Companions ? Companions->GetBindingRevision() : 0;
    if (!(CurrentSource == Instigator) || RosterRevision != CurrentRoster || BindingRevision != CurrentBindings) {
        Instigator = CurrentSource;
        RosterRevision = CurrentRoster;
        BindingRevision = CurrentBindings;
        Verdicts.Reset();
        EntityVerdicts.Reset();
        PendingTarget.Reset();
    }
    if (const auto *Existing = Verdicts.Find(Target); Existing && Existing->Target == CurrentTarget) {
#if WITH_DEV_AUTOMATION_TESTS
        ++ReuseCount;
#endif
        return AllowsLiveHarm(Source, Existing->Relation);
    }
    const auto Relation = ResolveOwners(Attacker, Target, Instigator.Player, [&] { return CurrentTarget.Player; });
    if (PendingTarget == Target) {
        PendingTarget.Reset();
    }
    Verdicts.Add(Target, FVerdict{CurrentTarget, Relation, {}});
#if WITH_DEV_AUTOMATION_TESTS
    ++ResolutionCount;
#endif
    return AllowsLiveHarm(Source, Relation);
}

bool FMythicHarmScope::Check(const UWorld *QueryWorld, const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId) {
    FParticipant CurrentSource, CurrentTarget;
    const FMythicEntityId AttackerId = MythicCurrency::ResolveEntityId(Attacker);
    if (!World || !QueryWorld || QueryWorld != World || !CurrentSource.Read(World, AttackerId) || !CurrentTarget.Read(World, TargetEntityId)
        || (SourceEntityId.IsValid() && SourceEntityId != AttackerId && SourceEntityId != CurrentSource.Identity)
        || AttackerId == TargetEntityId) {
        return UMythicCombatRelationshipLibrary::CanHarm(QueryWorld, SourceEntityId, TargetEntityId);
    }
    const uint64 CurrentRoster = Roster ? Roster->GetLatestRosterRevision() : 0;
    const uint64 CurrentBindings = Companions ? Companions->GetBindingRevision() : 0;
    if (!(CurrentSource == Instigator) || RosterRevision != CurrentRoster || BindingRevision != CurrentBindings) {
        Instigator = CurrentSource;
        RosterRevision = CurrentRoster;
        BindingRevision = CurrentBindings;
        Verdicts.Reset();
        EntityVerdicts.Reset();
        PendingTarget.Reset();
    }
    if (const auto *Existing = EntityVerdicts.Find(TargetEntityId); Existing && Existing->Target == CurrentTarget) {
#if WITH_DEV_AUTOMATION_TESTS
        ++ReuseCount;
#endif
        return AllowsLiveHarm(World, Existing->Relation);
    }
    const auto Relation = UMythicCombatRelationshipLibrary::Resolve(World, CurrentSource.Identity, CurrentTarget.Identity);
    EntityVerdicts.Add(TargetEntityId, FVerdict{CurrentTarget, Relation, {}});
#if WITH_DEV_AUTOMATION_TESTS
    ++ResolutionCount;
#endif
    return AllowsLiveHarm(World, Relation);
}

bool UMythicCombatRelationshipLibrary::IsHostileTarget(const AActor *Source, const AActor *Target) {
    const EMythicCombatRelation Relation = Resolve(Source, Target);
    if (Relation != EMythicCombatRelation::OtherPlayer) {
        return false;
    }
    const UWorld *World = Source ? Source->GetWorld() : nullptr;
    return FMythicCombatRelationshipRules::IsTargetHostile(
        Relation, AMythicGameState::ResolveSessionRuleBool(World, SESSION_RULE_PVP));
}

bool UMythicCombatRelationshipLibrary::IsHostileTarget(const UWorld *World, const FMythicEntityId &SourceEntityId,
                                                       const FMythicEntityId &TargetEntityId) {
    const EMythicCombatRelation Relation = Resolve(World, SourceEntityId, TargetEntityId);
    if (Relation != EMythicCombatRelation::OtherPlayer) {
        return false;
    }
    return FMythicCombatRelationshipRules::IsTargetHostile(
        Relation, AMythicGameState::ResolveSessionRuleBool(World, SESSION_RULE_PVP));
}

bool UMythicCombatRelationshipLibrary::IsAbilityPartyMember(const AActor *Source, const AActor *Target) {
    if (Source == Target) {
        return true;
    }
    const auto FindPlayer = [](const AActor *Actor) -> const AMythicPlayerState * {
        if (const auto *Player = Cast<AMythicPlayerState>(Actor)) {
            return Player;
        }
        const APawn *Pawn = Cast<APawn>(Actor);
        return Pawn ? Pawn->GetPlayerState<AMythicPlayerState>() : nullptr;
    };
    const AMythicPlayerState *Owner = FindPlayer(Source);
    const UWorld *World = Source ? Source->GetWorld() : nullptr;
    if (!Owner || !World) {
        return false;
    }
    FString SourceSession;
    const FString &Key = *BorrowOwnerKey(Source, Owner, SourceSession);
    if (const AMythicPlayerState *Other = FindPlayer(Target)) {
        const auto *Membership = World->GetSubsystem<UMythicHarvestClaimMembershipSubsystem>();
        FGuid SourceParty, TargetParty;
        FString TargetSession;
        return Membership && Membership->TryResolveParty(Key, SourceParty)
            && Membership->TryResolveParty(*BorrowOwnerKey(Target, Other, TargetSession), TargetParty) && SourceParty == TargetParty;
    }
    if (const auto *Parties = World->GetSubsystem<UMythicPartySubsystem>()) {
        const auto *Leader = Parties->FindLeaderKey(MythicCurrency::ResolveEntityId(Target));
        return Leader && *Leader == Key;
    }
    return false;
}

bool UMythicCombatRelationshipLibrary::IsAbilityPartyMember(const UWorld *World, const FMythicEntityId &SourceEntityId,
                                                            const FMythicEntityId &TargetEntityId) {
    if (!World || !SourceEntityId.IsValid() || !TargetEntityId.IsValid()) {
        return false;
    }
    if (SourceEntityId == TargetEntityId) {
        return true;
    }
    const AMythicPlayerState *Owner = ResolvePlayerForEntity(World, SourceEntityId);
    if (!Owner) {
        return false;
    }
    FString SourceSession;
    const FString *KeyPtr = BorrowOwnerKey(World, SourceEntityId, Owner, SourceSession);
    if (!KeyPtr || KeyPtr->IsEmpty()) {
        return false;
    }
    const FString &Key = *KeyPtr;
    if (const AMythicPlayerState *Other = ResolvePlayerForEntity(World, TargetEntityId)) {
        const auto *Membership = World->GetSubsystem<UMythicHarvestClaimMembershipSubsystem>();
        FGuid SourceParty, TargetParty;
        FString TargetSession;
        const FString *TargetKey = BorrowOwnerKey(World, TargetEntityId, Other, TargetSession);
        return Membership && TargetKey && Membership->TryResolveParty(Key, SourceParty)
            && Membership->TryResolveParty(*TargetKey, TargetParty) && SourceParty == TargetParty;
    }
    if (const auto *Parties = World->GetSubsystem<UMythicPartySubsystem>()) {
        const auto *Leader = Parties->FindLeaderKey(TargetEntityId);
        return Leader && *Leader == Key;
    }
    return false;
}

bool UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(const AActor *Source, const AActor *Target) {
    if (!Source || !Target || IsAbilityPartyMember(Source, Target)) {
        return false;
    }
    const EMythicCombatRelation Relation = Resolve(Source, Target);
    if (Relation != EMythicCombatRelation::NPC) {
        return FMythicCombatRelationshipRules::IsTargetHostile(Relation,
            AMythicGameState::ResolveSessionRuleBool(Source->GetWorld(), SESSION_RULE_PVP));
    }
    const auto *TargetPawn = Cast<APawn>(Target);
    if (const auto *AI = TargetPawn ? Cast<AAIController>(TargetPawn->GetController()) : nullptr) {
        return AI->GetTeamAttitudeTowards(*Source) == ETeamAttitude::Hostile;
    }
    const auto *SourcePawn = Cast<APawn>(Source);
    if (const auto *AI = SourcePawn ? Cast<AAIController>(SourcePawn->GetController()) : nullptr) {
        return AI->GetTeamAttitudeTowards(*Target) == ETeamAttitude::Hostile;
    }
    const UWorld *World = Source->GetWorld();
    const FMythicEntityId SourceId = ResolveEntityId(Source);
    const FMythicEntityId TargetId = ResolveEntityId(Target);
    return World && SourceId.IsValid() && TargetId.IsValid()
        && ResolveMassTeamAttitude(*World, SourceId, TargetId) == ETeamAttitude::Hostile;
}

bool UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(const UWorld *World, const FMythicEntityId &SourceEntityId,
                                                                  const FMythicEntityId &TargetEntityId) {
    if (!World || !SourceEntityId.IsValid() || !TargetEntityId.IsValid()
        || IsAbilityPartyMember(World, SourceEntityId, TargetEntityId)) {
        return false;
    }
    const EMythicCombatRelation Relation = Resolve(World, SourceEntityId, TargetEntityId);
    if (Relation != EMythicCombatRelation::NPC) {
        return FMythicCombatRelationshipRules::IsTargetHostile(Relation,
            AMythicGameState::ResolveSessionRuleBool(World, SESSION_RULE_PVP));
    }
    const AActor *SourceActor = ResolveActorForEntity(World, SourceEntityId);
    const AActor *TargetActor = ResolveActorForEntity(World, TargetEntityId);
    if (SourceActor && TargetActor) {
        if (const auto *TargetPawn = Cast<APawn>(TargetActor)) {
            if (const auto *AI = Cast<AAIController>(TargetPawn->GetController())) {
                return AI->GetTeamAttitudeTowards(*SourceActor) == ETeamAttitude::Hostile;
            }
        }
        if (const auto *SourcePawn = Cast<APawn>(SourceActor)) {
            if (const auto *AI = Cast<AAIController>(SourcePawn->GetController())) {
                return AI->GetTeamAttitudeTowards(*TargetActor) == ETeamAttitude::Hostile;
            }
        }
    }
    return ResolveMassTeamAttitude(*World, SourceEntityId, TargetEntityId) == ETeamAttitude::Hostile;
}

void UMythicCombatRelationshipLibrary::RemoveRefusedTargets(TArray<FHitResult> &Hits, const AActor *Source) {
    Hits.RemoveAll([Source](const FHitResult &Hit) { return !CanHarm(Source, Hit.GetActor()); });
}

void UMythicCombatRelationshipLibrary::RemoveRefusedTargets(TArray<AActor *> &Targets, const AActor *Source) {
    Targets.RemoveAll([Source](const AActor *Target) { return !CanHarm(Source, Target); });
}
