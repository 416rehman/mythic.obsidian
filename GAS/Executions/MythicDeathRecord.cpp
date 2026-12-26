#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Mass/MythicMassSignals.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "MassCommonFragments.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

#include "Mythic.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicTags_GAS.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "GAS/Effects/MythicEnemyScaling.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Engine/World.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Player/MythicPlayerController.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDirectorSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Party/PartySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicFactionStandingComponent.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Death/MythicCemeteryRules.h"
#include "World/Death/MythicCorpseIdentity.h"
#include "World/Death/MythicCorpses.h"
#include "World/Death/MythicGraves.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/Acquaintance/MythicAvengerSubsystem.h"
#include "World/LivingWorld/Chronicle/MythicDossierComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Settlements/MythicTownLife.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Crime/MythicFactionLawSubsystem.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "Itemization/MythicTags_Inventory.h"
#include "AI/MythicTags_AI.h"
#include "Knowledge/MythicCodexTypes.h"
#include "Knowledge/MythicCodexComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTagComponent.h"
#include "World/LivingWorld/Pressure/MythicRegionalPressureSubsystem.h"
#include "World/LivingWorld/EmergentQuests/MythicApexHuntRules.h"
#include "World/LivingWorld/Threats/MythicPublicThreatSubsystem.h"

namespace {
FMythicFactionId ResolveViolenceJurisdiction(const UMythicLivingWorldSubsystem *LivingWorld, const FVector &Location,
                                            FMythicFactionId VictimFaction) {
    if (const UMythicTerritoryGrid *Grid = LivingWorld ? LivingWorld->GetTerritoryGrid() : nullptr) {
        const FMythicFactionId Territory = Grid->GetDominantFaction(Grid->WorldToCell(Location));
        if (Territory.IsValid()) {
            return Territory;
        }
    }
    return VictimFaction;
}

void EvaluateViolenceLaw(const UWorld *World, const UMythicLivingWorldSubsystem *LivingWorld, const FVector &Location,
                         FGameplayTag VictimRole, FMythicActionEvent &Action) {
    const UMythicFactionLawSubsystem *Law = World ? World->GetSubsystem<UMythicFactionLawSubsystem>() : nullptr;
    if (!Law || Action.PerpPlayerKey.IsEmpty()) {
        return;
    }

    FMythicFactionLawContext Context;
    Context.ActionTag = Action.ActionTag;
    Context.SubjectEntityId = Action.SubjectEntityId;
    Context.TerritorialFaction = Action.CrimeJurisdictionOverride;
    Context.TargetFaction = Action.VictimFactionOverride;
    Context.TargetRole = VictimRole;
    Context.DefaultCrimeKind = Action.CrimeKind;
    Context.PerpPlayerKey = Action.PerpPlayerKey;
    if (Action.ViolenceDisposition == EMythicViolenceDisposition::DefenseOfOthers) {
        Context.ActionFacts.AddTag(TAG_LAW_TARGET_PUBLIC_THREAT);
    }
    const UMythicTerritoryGrid *Grid = LivingWorld ? LivingWorld->GetTerritoryGrid() : nullptr;
    Context.Cell = Grid ? Grid->WorldToCell(Location) : FMythicCellCoord(0, 0);
    Action.OverrideCell = Context.Cell;
    Action.FactionLawDecision = Law->Evaluate(Context);
    Action.bFactionLawEvaluated = true;
}

}

bool FMythicDeathRecord::Publish(UMythicLivingWorldSubsystem &Living, const FMythicWitnessClaim *Claim) {
    check(IsInGameThread());
    if (!Living.IsSystemActive() || !VictimId.IsValid()) return false;
    const bool bPlayer = VictimId.GetDomain() == EMythicEntityDomain::PlayerCharacter;
    auto *Registry = bPlayer ? nullptr : Living.GetPersistentNPCRegistry();
    const auto *Identity = Registry ? Registry->FindIdentityRecord(VictimId) : nullptr;
    if (!bPlayer && (!Identity || Identity->IsPermaDead())) return false;

    FMythicWorldEvent Event;
    Event.Cell = Cell;
    Event.PrimaryFaction = VictimFaction;
    const auto Cause = FindCause();
    Event.EventTag = bPlayer ? TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL.GetTag()
        : Cause.MatchesTag(TAG_LIVINGWORLD_CAUSE_NATURAL) ? TAG_WORLD_EVENT_DEATH_NATURAL.GetTag() : TAG_WORLD_EVENT_DEATH_PERMANENT.GetTag();
    Event.MoralVector = MoralVector;
    Event.VictimEntityId = VictimId;
    if (Identity) Event.VictimNameSeed = Identity->NameSeed;
    Event.PerpEntityId = KillerId;
    Event.IncidentId = IncidentId;
    Event.CategoryFlags = EMythicEventCategory::Death;
    const FMythicDeathImpact Impact{VictimRole, bAffectsFaction, Registry && Registry->FindResident(VictimId)};
    if (!Living.SubmitWorldEvent(Event, nullptr, bPlayer ? nullptr : &Impact, Claim)) return false;
    WorldTime = Event.WorldTime;
    if (bPlayer) return true;
    if (!Registry->RegisterDeath(VictimId, VictimFaction, VictimRole, Cell, WorldTime, Cause, bUnseen)) return false;
    Living.GetMinds()->Mourn(VictimId, FMythicBelief::About(Event, 1.f), WorldTime);
    Living.GetTownLife()->NoteDeath(VictimId, Cause, WorldTime);
    return true;
}

FGameplayTag FMythicDeathRecord::FindCause() const {
    const auto Causes = KillContext.CauseTags.Filter(FGameplayTagContainer(TAG_LIVINGWORLD_CAUSE));
    return Causes.IsEmpty() ? FGameplayTag() : Causes.First();
}

void FMythicDeathRecord::PlaceOnGround(UWorld &World, UMythicLivingWorldSubsystem &Living) {
    FVector Place = Living.GetTerritoryGrid()->CellToWorld(Cell);
    // The grid knows no heights. The town does, also where its houses are not loaded.
    if (const auto *Town = Living.GetSettlementActorSafe(Living.GetSettlementRegistry()->SettlementAt(Cell))) Place.Z = Town->GetActorLocation().Z;
    FMythicPlacementParams Search;
    Search.CellCenterXY = Place;
    Search.bRequireReachability = false;
    Search.bRequireConcealment = false;
    Search.bRespectSpawnProtection = false;
    Search.bFindOutdoorGround = true;
    if (!MythicPlacement::FindValidSpawn(&World, Search, Pose)) Pose.SetLocation(Place);
}

bool FMythicDeathRecord::Befall(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, FGameplayTag Cause,
    const FMythicCellCoord &Elsewhere) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicDeathRecord_Befall);
    auto &World = *Living.GetWorld();
    const auto &Registry = *Living.GetPersistentNPCRegistry();
    const auto *Record = Registry.FindIdentityRecord(Id);
    if (!Record || Record->IsPermaDead()) return false;
    const auto *Resident = Registry.FindResident(Id);
    FMythicDeathRecord Death(Id, Resident ? Resident->Faction : Record->Origin.Faction,
        Resident ? Resident->RoleTag : Record->Origin.Role, Resident ? Resident->LastCell : Elsewhere);
    Death.IncidentId = FGuid::NewGuid();
    Death.KillContext.CauseTags.AddTag(Cause);
    Death.bUnseen = true;

    const auto *Census = World.GetSubsystem<UMythicPopulationCensusSubsystem>();
    const auto &Manager = World.GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
    if (const auto Body = Census ? Census->FindBody(Id) : FMassEntityHandle(); Manager.IsEntityActive(Body)) {
        const FMassEntityView View(Manager, Body);
        Death.Entity = Body;
        Death.Cell = View.GetFragmentData<FMythicIdentityFragment>().Cell;
        const auto *Transform = View.GetFragmentDataPtr<FMythicNpcAgentFragment>() ? View.GetFragmentDataPtr<FTransformFragment>() : nullptr;
        if (Transform) {
            Death.Pose = Transform->GetTransform();
            Death.bUnseen = false;
        }
    }
    if (Death.bUnseen) Death.PlaceOnGround(World, Living);
    if (!Death.Publish(Living)) return false;

    FMythicCorpseIdentity Identity;
    Identity.DeathIncidentId = Death.IncidentId;
    Identity.SourceEntityId = Id;
    Identity.SourceNameHash = MythicCurrency::EntityKeyHash(Id);
    Identity.RoleTag = Death.VictimRole;
    Identity.KillContext = Death.KillContext;
    Identity.SourceKind = Living.GetRoleCatalog().Kind;
    {
        const UMythicFactionDatabase::FReadScope Factions(*Living.GetFactionDatabase());
        if (const auto *Data = Factions.Find(Death.VictimFaction)) Identity.Faction = Data->FactionTag;
    }
    if (auto *Threats = World.GetSubsystem<UMythicPublicThreatSubsystem>()) Threats->ClearPublicThreat(Id);
    const FMythicLethalBodyImpact Collapse;
    Death.LeaveRemains(World, Living, Identity, Death.bUnseen ? nullptr : &Collapse);
    Death.NotifyMemory(&World, Identity, nullptr, nullptr, nullptr);
    return true;
}

void FMythicDeathRecord::LeaveRemains(UWorld &World, UMythicLivingWorldSubsystem &Living, const FMythicCorpseIdentity &Identity,
    const FMythicLethalBodyImpact *Impact) const {
    if (Entity.IsSet()) MythicMass::MarkDead(World, Entity, VictimId);
    if (auto *Party = World.GetSubsystem<UMythicPartySubsystem>()) Party->RemoveCompanionFromAnyParty(VictimId);
    Living.SettleNpcPossessions(VictimId, IncidentId, Pose.GetLocation());
    if (Impact) Living.GetCorpses()->Lay(Identity, Entity, Pose, Velocity, *Impact);
}

void FMythicDeathRecord::FindVictim(UMythicLifeComponent &Life, AActor &Owner, const UMythicLivingWorldSubsystem *Living) {
    VictimId = Life.GetEntityId();
    Entity = Life.GetMassEntity();
    VictimFaction = MythicCurrency::ResolveActorFaction(&Owner, Living ? Living->GetFactionDatabase() : nullptr);
    if (const auto *Grid = Living ? Living->GetTerritoryGrid() : nullptr) Cell = Grid->WorldToCell(Pose.GetLocation());
    if (Entity.IsSet()) {
        auto *Mass = Owner.GetWorld()->GetSubsystem<UMassEntitySubsystem>();
        if (Mass && Mass->GetEntityManager().IsEntityValid(Entity)) {
            const FMassEntityView View(Mass->GetEntityManager(), Entity);
            bAffectsFaction = !View.HasTag<FMythicDebugNpcTag>();
            if (const auto *Id = View.GetFragmentDataPtr<FMythicIdentityFragment>()) {
                VictimId = Id->GetEntityId();
                if (Id->GetFaction().IsValid()) VictimFaction = Id->GetFaction();
                if (Id->GetRoleTag().IsValid()) VictimRole = Id->GetRoleTag();
            }
        }
    }
    if (!VictimId.IsValid()) VictimId = MythicCombat::FIncidents::Identify(Owner);
}

void FMythicDeathRecord::CollectCredit(UWorld &World, AController *Controller, float Range) {
    auto *Player = Cast<AMythicPlayerController>(Controller);
    if (!Player) return;
    // Publishing a death can remove the victim from combat and party lookups.
    const auto Credit = [&](AMythicPlayerController *Recipient) {
        const auto Source = UMythicCombatRelationshipLibrary::ResolveEntityId(Recipient);
        Credited.Add(FCredit{Recipient, UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(&World, Source, VictimId)});
    };
    Credit(Player);
    const auto *State = World.GetGameState();
    if (Range <= 0.f || !State) return;
    const float RangeSq = FMath::Square(Range);
    for (const APlayerState *Member : State->PlayerArray) {
        if (!Member || !Member->GetPawn()) continue;
        auto *Other = Cast<AMythicPlayerController>(Member->GetOwningController());
        if (!Other || Other == Player) continue;
        const float Distance = static_cast<float>(FVector::DistSquared(Member->GetPawn()->GetActorLocation(), Pose.GetLocation()));
        if (UMythicLifeComponent::IsEligibleForSharedKillCredit(false, Distance, RangeSq)) Credit(Other);
    }
}

struct FMythicDeathRecord::FVictim {
    UMythicLifeComponent *Life;
    AActor *Owner;
    const FMythicMassDeath *Mass;
    const FGameplayTagContainer &Tags;
    const FLootTableOverride &Loot;
    FMythicEntityId Source;
    float Experience;
    float CreditRange;
    int32 Level;
};

void FMythicDeathRecord::AwardCredit(UWorld &World, const FVictim &Victim, FGameplayTag Tier, int32 Rank, bool bLoot) const {
    if (Credited.IsEmpty()) return;
    if (Victim.Experience > 0.f) {
        for (const auto &Recipient : Credited) {
            if (auto *Player = Recipient.Player.Get()) {
                if (auto *Proficiency = const_cast<UProficiencyComponent *>(Player->GetProficiencyComponent())) {
                    Proficiency->GrantCombatXP(Victim.Experience);
                }
            }
        }
    }
    if (!bLoot || Victim.Loot.LootTables.IsEmpty()) return;

    // Until the world tier is ready, the victim's own combat level still floors the drop.
    const auto *State = World.GetGameState<AMythicGameState>();
    const float Base = State ? State->GetWorldTierRates().ItemLevel : 1.f;
    const int32 DropLevel = FMath::Max(FMythicEnemyScaling::ComputeDropItemLevel(Base, Tier), Victim.Level);
    for (const auto &Recipient : Credited) {
        auto *Player = Recipient.Player.Get();
        if (!Player) continue;
        auto *Reward = NewObject<ULootReward>(Player);
        Reward->OverridenLootSource = Victim.Loot;
        if (Victim.CreditRange > 0.f) Reward->OverridenLootSource.IsPrivate = true;
        FLootRewardContext Context;
        Context.PlayerController = Player;
        Context.PutInInventory = nullptr;
        Context.Credit = FMythicLootCreditContext::FromEnemyDeath(VictimId, Victim.Owner, Pose.GetLocation(),
            Player, Rank, Recipient.bHostile);
        Context.SpawnLocation = Pose.GetLocation();
        Context.EnemyTierInt = Rank;
        Context.ItemLevel = DropLevel;
        Reward->Give(Context);
    }
}

void FMythicDeathRecord::NotifyMemory(UWorld *World, const FMythicCorpseIdentity &Identity,
    AMythicPlayerState *KillerPS, AController *Controller, AActor *Killer) const {
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto *Registry = Living ? Living->GetPersistentNPCRegistry() : nullptr;
    const auto *Resident = Registry ? Registry->FindResident(VictimId) : nullptr;
    const FString Name = Resident ? Resident->Name : FString();
    const float Significance = static_cast<float>(Identity.SourceTier);
    auto *KillerPC = Cast<AMythicPlayerController>(Controller);
    const FMythicEntityId ResolvedKillerId = KillerId.IsValid() ? KillerId
        : (KillerPS ? KillerPS->GetPersistentEntityId()
                    : (Killer ? MythicCurrency::ResolveEntityId(Killer) : FMythicEntityId()));
    const uint32 KillerNameHash = MythicCurrency::EntityKeyHash(ResolvedKillerId);

    if (Living && (Living->GetMinds()->IsDear(VictimId, WorldTime)
        || FMythicCemeteryRules::IsNotableDeath(VictimRole, Significance, GetDefault<UMythicWorldSimulationSettings>()->Cemetery))) {
        UMythicGraves::FRecord Grave;
        Grave.Name = Name;
        Grave.Role = VictimRole;
        Grave.Faction = Identity.Faction;
        Grave.DiedAt = WorldTime;
        const auto *Body = Living->GetCorpses()->Find(VictimId);
        Grave.Place = Body ? Body->GetLocation() : Pose.GetLocation();
        Living->GetGraves()->Bury(VictimId, MoveTemp(Grave), Resident ? Resident->HomeCell : Cell);
    }

    if (KillerPS) {
        if (UMythicAcquaintanceComponent *Acquaintance = KillerPS->GetAcquaintanceComponent()) {
                Acquaintance->ServerRecordInteraction(Identity.SourceEntityId, Identity.Faction, EMythicNpcInteraction::Killed);
        }
    }

    if (const AGameStateBase *GameState = World->GetGameState()) {
        for (APlayerState *PS : GameState->PlayerArray) {
            AMythicPlayerState *MythicPS = Cast<AMythicPlayerState>(PS);
            if (!MythicPS) {
                continue;
            }
            if (UMythicDossierComponent *DossierComp = MythicPS->GetDossierComponent()) {
                const bool bIsKiller = (MythicPS == KillerPS);
                DossierComp->ServerRecordNpcDeath(Identity.SourceEntityId, KillerNameHash, FText::FromString(Name),
                                                   Identity.Faction, VictimRole, bIsKiller);
            }
        }
    }

    if (KillerPC) {
        if (UMythicAvengerSubsystem *Avengers = World->GetSubsystem<UMythicAvengerSubsystem>()) {
            Avengers->NotifyNpcKilledByPlayer(IncidentId, Identity.SourceNameHash, FText::FromString(Name), VictimRole,
                                              Significance, VictimFaction, KillerPC);
        }
    }
}

FGameplayTagContainer FMythicDeathRecord::CauseTags(FGameplayTag Origin, FGameplayTag Status, FGameplayTag State,
        bool bCritical, const FGameplayTagContainer &Facets, const FGameplayTagContainer &HitTags) {
    // Only the status that dealt the final damage can change the harvest. Other rolls were possible later effects.
    FGameplayTagContainer Tags;
    if (Status.IsValid()) {
        Tags.AddTag(Status);
        if (State.IsValid()) Tags.AddTag(State);
    } else {
        if (Origin.IsValid()) Tags.AddTag(Origin);
        if (bCritical) Tags.AddTag(GAS_HIT_CRITICAL);
        Tags.AppendTags(Facets);
        Tags.AppendTags(HitTags);
    }
    return Tags;
}

void FMythicDeathRecord::Resolve(UMythicLifeComponent &Life, AActor *Killer) {
    FMythicDeathRecord Death;
    auto *Owner = Life.GetOwner();
    auto *World = Owner->GetWorld();
    Death.Pose = Owner->GetActorTransform();
    Death.Origin = Life.LethalOrigin;
    Death.Status = Life.LethalStatus;
    Death.KillContext.CauseTags = MoveTemp(Life.LethalCauseTags);
    Death.KillContext.bCriticalKill = Life.bLethalCritical;
    Death.KillContext.OverkillFraction = Life.LethalOverkillFraction;
    Death.KillContext.HitsTaken = Life.GetStrikeCount();
    Death.FindVictim(Life, *Owner, World->GetSubsystem<UMythicLivingWorldSubsystem>());
    const FGameplayTagContainer Tags = UMythicTagComponent::Read(Life.AbilitySystemComponent);
    Death.Settle(World, {&Life, Owner, nullptr, Tags, Life.LootDrop, Life.LethalSource,
        Life.XPReward, Life.SharedKillCreditRange, 1}, Killer);
}

bool FMythicDeathRecord::ResolveMass(UWorld &World, const FMythicMassDeath &Death, AActor *Killer) {
    auto *Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || World.GetNetMode() == NM_Client || !Mass->GetEntityManager().IsEntityActive(Death.Subject.Entity)) return false;
    const FMassEntityView View(Mass->GetEntityManager(), Death.Subject.Entity);
    const auto *Identity = View.GetFragmentDataPtr<FMythicIdentityFragment>();
    if (!Identity || Identity->GetEntityId() != Death.Subject.Id || Identity->GetKindTag() != Death.Kind.Profile.KindTag
        || View.HasTag<FMythicDeadTag>()) return false;
    Entity = Death.Subject.Entity;
    VictimId = Death.Subject.Id;
    VictimFaction = Death.Subject.Faction;
    VictimRole = Death.Subject.Role;
    bAffectsFaction = !View.HasTag<FMythicDebugNpcTag>();
    Cell = Identity->Cell;
    if (const auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>()) {
        if (const auto *Grid = Living->GetTerritoryGrid()) Cell = Grid->WorldToCell(Death.Subject.Location);
    }
    return Settle(&World, {nullptr, nullptr, &Death, Death.Tags, Death.Kind.Body.Loot, Death.Source,
        Death.Experience, Death.Kind.Body.CreditRange, Death.Level}, Killer);
}

bool FMythicDeathRecord::Settle(UWorld *World, const FVictim &Victim, AActor *Killer) {
    auto *Owner = Victim.Owner;
    const bool bVictimIsPlayer = Owner && UMythicCombatRelationshipLibrary::IsPlayerPawn(Owner);
    auto *LivingWorld = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    WorldTime = UMythicClockSubsystem::Now(*World);
    Velocity = FMythicLifeRules::ResolveEntityVelocity(World, Entity, Owner);
    const bool bNonPlayerEntity = !bVictimIsPlayer && VictimId.IsValid() && VictimId.GetDomain() == EMythicEntityDomain::LivingWorld;

    const auto &SourceId = Victim.Source;
    if (Killer && SourceId.IsValid() && MythicCombat::FIncidents::Identify(*Killer) != SourceId) Killer = nullptr;
    APawn *KillerPawn = nullptr;
    AController *KillerController = nullptr;
    APlayerState *KillerBasePS = nullptr;
    UMythicGameplayEffectContextLibrary::ResolveInstigator(Killer, KillerPawn, KillerController, KillerBasePS);
    auto *KillerPS = Cast<AMythicPlayerState>(KillerBasePS);
    const bool bKilledByOther = SourceId.IsValid() ? SourceId != VictimId
        : UMythicLifeComponent::IsKillCreditedToOther(Owner, Killer, KillerPawn);
    AActor *Source = KillerPawn ? static_cast<AActor *>(KillerPawn) : Killer;
    auto *Actions = World->GetSubsystem<UMythicActionEventSubsystem>();
    MythicCombat::FIncidentOutcome Outcome;
    if (Actions) {
        auto &Incidents = Actions->GetCombatIncidents();
        Outcome = Victim.Mass ? Incidents.CloseDeath(SourceId, Victim.Mass->Subject) : Incidents.CloseDeath(Source, *Owner, SourceId);
    }
    IncidentId = Outcome.IncidentId.IsValid() ? Outcome.IncidentId : FGuid::NewGuid();
    if (bKilledByOther) KillerId = Outcome.KillerId.IsValid() ? Outcome.KillerId : SourceId;
    if (bKilledByOther && !bVictimIsPlayer) CollectCredit(*World, KillerController, Victim.CreditRange);

    const auto &Tags = Victim.Tags;
    const bool bHunted = Tags.HasTag(TAG_NPC_HUNTABLE);
    const bool bOutlaw = MythicCombat::IsOutlawTarget(VictimFaction, VictimRole, LivingWorld);
    const FString KillerKey = KillerPS ? KillerPS->GetCanonicalPlayerKey() : FString();
    auto ViolenceDisposition = Outcome.Disposition;
    auto *Threats = World->GetSubsystem<UMythicPublicThreatSubsystem>();
    if (bKilledByOther && !KillerKey.IsEmpty()) {
        if (ViolenceDisposition == EMythicViolenceDisposition::None || ViolenceDisposition == EMythicViolenceDisposition::Unattributed) {
            ViolenceDisposition = MythicCombat::ClassifyNpcViolence(!bNonPlayerEntity || bHunted || bOutlaw, Outcome.bNpcInitiated);
        }
        if (Threats && Victim.Mass && KillerPawn) {
            const bool bStartedFight = !Outcome.bNpcInitiated && !Outcome.bPublicThreatPrecededAttack;
            Threats->ResolveKilledThreat(VictimId, Pose.GetLocation(), *KillerPawn, KillerKey, bStartedFight);
        }
    }
    if (Threats && Victim.Mass) Threats->ClearPublicThreat(VictimId);

    FMythicActionEvent KillAction;
    KillAction.Perpetrator = Source;
    KillAction.Victim = Owner;
    KillAction.VictimFactionOverride = VictimFaction;
    KillAction.CrimeJurisdictionOverride = Outcome.Jurisdiction;
    KillAction.IncidentId = IncidentId;
    KillAction.Claim = Outcome.Claim;
    KillAction.SubjectEntityId = VictimId;
    KillAction.OverrideCell = Cell;
    const EMythicViolenceDisposition DefaultDisposition = ViolenceDisposition == EMythicViolenceDisposition::DefenseOfOthers
        ? MythicCombat::ClassifyNpcViolence(bHunted || bOutlaw, Outcome.bNpcInitiated) : ViolenceDisposition;
    KillAction.CrimeKind = DefaultDisposition == EMythicViolenceDisposition::Unlawful ? EMythicCrimeKind::Murder : EMythicCrimeKind::None;
    KillAction.ViolenceDisposition = ViolenceDisposition;
    KillAction.PerpPlayerKey = KillerKey;
    KillAction.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL;
    KillAction.CategoryFlags = EMythicEventCategory::Combat | EMythicEventCategory::Death;
    KillAction.ActionCategory = UMythicCombatSettings::ResolveActionCategory(Origin, Status, KillContext.CauseTags);
    if (bKilledByOther && bNonPlayerEntity) {
        if (!Outcome.Jurisdiction.IsValid()) {
            KillAction.CrimeJurisdictionOverride = ResolveViolenceJurisdiction(LivingWorld, Pose.GetLocation(), VictimFaction);
        }
        EvaluateViolenceLaw(World, LivingWorld, Pose.GetLocation(), VictimRole, KillAction);
    }
    const bool bTerritorialCrime = MythicCombat::IsTerritorialViolenceCrime(KillAction);
    if (bTerritorialCrime || KillAction.FactionLawDecision.Command.Verdict == EMythicFactionLawVerdict::Crime) {
        KillAction.MoralVector = FMythicMoralSignature::MakeKillActionMoralVector();
        if (LivingWorld && !KillAction.Claim.IsBound()) {
            if (auto *Record = LivingWorld->GetCausalFabric()) KillAction.Claim = Record->OpenWitnessClaim();
        }
    }

    static const FGameplayTag TierParent = AI_TIER_NORMAL.GetTag().RequestDirectParent();
    FGameplayTag EnemyTierTag;
    FMythicCorpseIdentity CorpseIdentity;
    const FMythicEntityId ResolvedVictimId = VictimId.IsValid() ? VictimId : MythicCurrency::ResolveEntityId(Owner);
    CorpseIdentity.DeathIncidentId = IncidentId;
    CorpseIdentity.SourceEntityId = ResolvedVictimId;
    CorpseIdentity.SourceNameHash = MythicCurrency::EntityKeyHash(ResolvedVictimId);
    CorpseIdentity.RoleTag = VictimRole;
    CorpseIdentity.KillContext = KillContext;
    for (const FGameplayTag &Tag : Tags) {
        if (Tag.MatchesTag(TierParent) && GetAITierInt(Tag) > CorpseIdentity.SourceTier) {
            CorpseIdentity.SourceTier = GetAITierInt(Tag);
            EnemyTierTag = Tag;
        }
        if (!CorpseIdentity.SourceKind.IsValid() && Tag != TAG_NPC_KIND && Tag.MatchesTag(TAG_NPC_KIND)) {
            CorpseIdentity.SourceKind = Tag;
        }
    }

    CorpseIdentity.Faction = MythicCurrency::ResolveActorFactionTag(Owner, LivingWorld ? LivingWorld->GetFactionDatabase() : nullptr);

    if (Victim.Mass && LivingWorld && VictimFaction.IsValid()) {
        if (const auto *Db = LivingWorld->GetFactionDatabase()) {
            const UMythicFactionDatabase::FReadScope Factions(*Db);
            if (const auto *Data = Factions.Find(VictimFaction)) CorpseIdentity.Faction = Data->FactionTag;
        }
    }
    if (Victim.Life) Victim.Life->CommitDeathState(Owner);
    if (bVictimIsPlayer) {
        if (auto* Decision = World->GetSubsystem<UMythicCognitiveBrainSubsystem>()) Decision->ClosePlayerEngagements(ResolvedVictimId);
    }
    MoralVector = KillAction.MoralVector;
    const bool bRecorded = (bNonPlayerEntity || bVictimIsPlayer) && LivingWorld && Publish(*LivingWorld, &KillAction.Claim);
    if (Victim.Mass && !bRecorded) return false;
    if (Victim.Mass) {
        LeaveRemains(*World, *LivingWorld, CorpseIdentity, &Victim.Mass->Impact);
    } else if (bNonPlayerEntity) {
        if (bRecorded && Entity.IsSet()) MythicMass::MarkDead(*World, Entity, VictimId);
        if (auto *Party = World->GetSubsystem<UMythicPartySubsystem>()) Party->RemoveCompanionFromAnyParty(VictimId);
    }
    if (bNonPlayerEntity) NotifyMemory(World, CorpseIdentity, KillerPS, KillerController, bKilledByOther ? Killer : nullptr);
    AwardCredit(*World, Victim, EnemyTierTag, CorpseIdentity.SourceTier, !bNonPlayerEntity || bHunted || bOutlaw);

    const auto &TerritorialRuling = KillAction.FactionLawDecision.Territory;
    const bool bLawfulPublicDefense = ViolenceDisposition == EMythicViolenceDisposition::DefenseOfOthers
        && TerritorialRuling.bMatchedAuthoredRule && TerritorialRuling.Verdict == EMythicFactionLawVerdict::Allow;
    if (bKilledByOther && !bTerritorialCrime && !bLawfulPublicDefense
        && VictimFaction.IsValid() && KillerPS) {
        if (UMythicFactionStandingComponent *Standing = KillerPS->GetFactionStanding()) {
            Standing->ServerApplyKillStanding(VictimFaction);
        }
    }


    if (bKilledByOther && !bVictimIsPlayer && KillerPS) {
        const auto BestiaryKey = FMythicBestiaryRules::MakeBestiaryKeyFromOwnedTags(Tags);
        if (auto *Codex = KillerPS->GetCodexComponent(); Codex && BestiaryKey.IsValid()) {
            Codex->ServerRegisterBestiaryKill(BestiaryKey);
        }
        if (auto *Pressure = World->GetSubsystem<UMythicRegionalPressureSubsystem>(); bHunted && Pressure) {
            const FVector KillLoc = Pose.GetLocation();
            Pressure->NotifyHuntingKillNear(KillLoc);
            const auto &Hunts = UMythicDirectorSettings::Get().ApexHunts;
            const auto *HuntTarget = Hunts.Targets.FindByPredicate(
                [&Tags](const auto &Row) { return Tags.HasTagExact(Row.Kind); });
            Pressure->AddPressure(KillLoc, FMythicApexHuntRules::PressureChannel(HuntTarget), Hunts.HuntPressurePerKill);
        }
    }

    if (bKilledByOther && Actions) {
        KillAction.PerpFactionOverride = Source
            ? MythicCurrency::ResolveActorFaction(Source, LivingWorld ? LivingWorld->GetFactionDatabase() : nullptr)
            : MythicCurrency::ResolveNpcFaction(*World, KillerId);
        // An NPC has no player key or pawn, so without this nobody could tell who the killer was.
        KillAction.PerpetratorId = KillerId;
        if (bRecorded) Actions->ObserveViolence(KillAction);
        else Actions->SubmitAction(KillAction);
        if (!KillerKey.IsEmpty()) {
            if (auto *Party = World->GetSubsystem<UMythicPartySubsystem>()) {
                Party->OnPlayerAction(KillerKey, KillAction.ActionTag, KillAction.MoralVector);
            }
        }
    }

    if (auto *Life = Victim.Life) {
        auto *ASC = Life->AbilitySystemComponent.Get();
        Life->OnDeathResolved.Broadcast(*this);
        Life->BP_OnDeath();
        Life->OnDeathNative.Broadcast(Owner);
        Life->OnDeath.Broadcast(Owner);
        Life->FinishDeath(Owner, Killer, ASC);
    }
    return bRecorded;
}
