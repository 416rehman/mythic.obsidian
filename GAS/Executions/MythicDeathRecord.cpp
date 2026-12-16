#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Mass/MythicMassSignals.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/Creatures/MythicCreatureCharacter.h"

#include "Mythic.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicTags_GAS.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "GAS/Effects/MythicEnemyScaling.h"
#include "GameModes/Attributes/WorldAttributes.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Engine/World.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Player/MythicPlayerController.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDirectorSettings.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Party/PartySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicFactionStandingComponent.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Death/MythicCorpse.h"
#include "World/Death/MythicCemeterySubsystem.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/Acquaintance/MythicAvengerSubsystem.h"
#include "World/LivingWorld/Chronicle/MythicDossierComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Crime/MythicFactionLawSubsystem.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "Itemization/MythicTags_Inventory.h"
#include "AI/MythicTags_AI.h"
#include "Knowledge/MythicCodexTypes.h"
#include "Knowledge/MythicCodexComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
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
    Event.EventTag = bPlayer ? TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL.GetTag() : TAG_WORLD_EVENT_DEATH_PERMANENT.GetTag();
    Event.MoralVector = MoralVector;
    Event.VictimEntityId = VictimId;
    if (Identity) Event.VictimNameSeed = Identity->NameSeed;
    Event.PerpEntityId = KillerId;
    Event.IncidentId = IncidentId;
    Event.CategoryFlags = EMythicEventCategory::Death;
    const FMythicDeathImpact Impact{VictimRole, bAffectsFaction};
    if (!Living.SubmitWorldEvent(Event, nullptr, bPlayer ? nullptr : &Impact, Claim)) return false;
    WorldTime = Event.WorldTime;
    return bPlayer || Registry->RegisterDeath(VictimId, VictimFaction, VictimRole, Cell, WorldTime);
}

void FMythicDeathRecord::FindVictim(UMythicLifeComponent &Life, AActor &Owner, const UMythicLivingWorldSubsystem *Living) {
    VictimId = Life.GetEntityId();
    Entity = Life.GetMassEntity();
    VictimFaction = MythicCurrency::ResolveActorFaction(&Owner, Living ? Living->GetFactionDatabase() : nullptr);
    const auto *Brain = Owner.FindComponentByClass<UMythicCognitiveBrainComponent>();
    if (Brain) {
        if (!Entity.IsSet()) {
            Entity = Brain->GetSourceEntity();
        }
        VictimRole = Brain->GetRole();
        Cell = Brain->GetHomeCell();
    }
    if (const auto *Grid = Living ? Living->GetTerritoryGrid() : nullptr) Cell = Grid->WorldToCell(Pose.GetLocation());
    if (Entity.IsSet()) {
        auto *Mass = Owner.GetWorld()->GetSubsystem<UMassEntitySubsystem>();
        if (Mass && Mass->GetEntityManager().IsEntityValid(Entity)) {
            const FMassEntityView View(Mass->GetEntityManager(), Entity);
            bAffectsFaction = !View.HasTag<FMythicDebugPedTag>();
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
    Credited.Add(Player);
    const auto *State = World.GetGameState();
    if (Range <= 0.f || !State) return;
    const float RangeSq = FMath::Square(Range);
    for (const APlayerState *Member : State->PlayerArray) {
        if (!Member || !Member->GetPawn()) continue;
        auto *Other = Cast<AMythicPlayerController>(Member->GetOwningController());
        if (!Other || Other == Player) continue;
        const float Distance = static_cast<float>(FVector::DistSquared(Member->GetPawn()->GetActorLocation(), Pose.GetLocation()));
        if (UMythicLifeComponent::IsEligibleForSharedKillCredit(false, Distance, RangeSq)) Credited.Add(Other);
    }
}

void FMythicDeathRecord::AwardCredit(UMythicLifeComponent &Life, AActor &Owner, FGameplayTag Tier, int32 Rank, bool bLoot) const {
    if (Credited.IsEmpty()) return;
    if (Life.XPReward > 0.f) {
        for (const auto &Recipient : Credited) {
            if (auto *Player = Recipient.Get()) {
                if (auto *Proficiency = const_cast<UProficiencyComponent *>(Player->GetProficiencyComponent())) {
                    Proficiency->GrantCombatXP(Life.XPReward);
                }
            }
        }
    }
    if (!bLoot || Life.LootDrop.LootTables.IsEmpty()) return;

    // Until the world tier is ready, the victim's own combat level still floors the drop.
    const auto *State = Owner.GetWorld()->GetGameState<AMythicGameState>();
    const auto *Attributes = State ? State->WorldTierAttributes : nullptr;
    const float Base = Attributes ? FMath::Max(1.f, Attributes->GetItemLevelBase()) : 1.f;
    const auto *Npc = Cast<AMythicNPCCharacter>(&Owner);
    const auto *Husk = Cast<AMythicNpcHusk>(&Owner);
    const int32 Level = Husk ? Husk->GetCombatLevel() : Npc ? Npc->GetNPCDataRef().CombatLevel : 1;
    const int32 DropLevel = FMath::Max(FMythicEnemyScaling::ComputeDropItemLevel(Base, Tier), Level);
    for (const auto &Recipient : Credited) {
        auto *Player = Recipient.Get();
        if (!Player) continue;
        auto *Reward = NewObject<ULootReward>(&Life);
        Reward->OverridenLootSource = Life.LootDrop;
        if (Life.SharedKillCreditRange > 0.f) Reward->OverridenLootSource.IsPrivate = true;
        FLootRewardContext Context;
        Context.PlayerController = Player;
        Context.PutInInventory = nullptr;
        Context.Credit = FMythicLootCreditContext::FromEnemyDeath(&Owner, Player, Rank);
        Context.SpawnLocation = Pose.GetLocation();
        Context.EnemyTierInt = Rank;
        Context.ItemLevel = DropLevel;
        Reward->Give(Context);
    }
}

void FMythicDeathRecord::NotifyMemory(AActor *Owner, const FMythicCorpseIdentity &Identity,
    AMythicPlayerState *KillerPS, AController *Controller, AActor *Killer) const {
    const auto *Brain = Owner->FindComponentByClass<UMythicCognitiveBrainComponent>();
    UWorld *World = Owner->GetWorld();
    FMythicCemeteryDeathRecord Record;
    Record.SourceNameHash = Identity.SourceNameHash;
    Record.DisplayName = Brain ? Brain->GetDisplayName() : FText();
    Record.RoleTag = VictimRole;
    Record.HomeCell = Brain ? Brain->GetHomeCell() : Cell;
    Record.DeathLocation = Pose.GetLocation();
    Record.DeathTime = WorldTime;
    Record.Faction = Identity.Faction;
    Record.SourceTier = Identity.SourceTier;
    Record.Significance = static_cast<float>(Identity.SourceTier);
    auto *KillerPC = Cast<AMythicPlayerController>(Controller);
    const FMythicEntityId ResolvedKillerId = KillerId.IsValid() ? KillerId
        : (KillerPS ? KillerPS->GetPersistentEntityId()
                    : (Killer && Killer != Owner ? MythicCurrency::ResolveEntityId(Killer) : FMythicEntityId()));
    const uint32 KillerNameHash = MythicCurrency::EntityKeyHash(ResolvedKillerId);
    Record.KillerNameHash = KillerNameHash;

    if (UMythicCemeterySubsystem *Cemetery = World->GetSubsystem<UMythicCemeterySubsystem>()) {
        Cemetery->NotifyDeath(Record);
    }

    if (KillerPS) {
        if (UMythicAcquaintanceComponent *Acquaintance = KillerPS->GetAcquaintanceComponent()) {
            if (Identity.SourceEntityId.IsValid()) {
                Acquaintance->ServerRecordInteraction(Identity.SourceEntityId, Record.Faction, EMythicNpcInteraction::Killed);
            }
            else {
                Acquaintance->ServerRecordInteraction(Record.SourceNameHash, Record.Faction, EMythicNpcInteraction::Killed);
            }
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
                if (Identity.SourceEntityId.IsValid()) {
                    DossierComp->ServerRecordNpcDeath(Identity.SourceEntityId, KillerNameHash, Record.DisplayName,
                                                      Record.Faction, Record.RoleTag, bIsKiller);
                }
                else {
                    DossierComp->ServerRecordNpcDeath(Record.SourceNameHash, KillerNameHash, Record.DisplayName,
                                                      Record.Faction, Record.RoleTag, bIsKiller);
                }
            }
        }
    }

    if (KillerPC) {
        if (UMythicAvengerSubsystem *Avengers = World->GetSubsystem<UMythicAvengerSubsystem>()) {
            Avengers->NotifyNpcKilledByPlayer(IncidentId, Record.SourceNameHash, Record.DisplayName, Record.RoleTag,
                                              Record.Significance, VictimFaction, KillerPC);
        }
    }
}

void FMythicDeathRecord::CaptureCorpse(UMythicLifeComponent &Life, AActor &Npc,
    const FMythicCorpseIdentity &Identity, UMythicLivingWorldSubsystem *LivingWorld) {
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const TSubclassOf<AMythicCorpse> SpawnClass = Life.CorpseClass ? Life.CorpseClass : TSubclassOf<AMythicCorpse>(AMythicCorpse::StaticClass());
    auto *Body = Npc.GetWorld()->SpawnActor<AMythicCorpse>(SpawnClass, Pose, Params);
    if (Body) {
        Body->ServerInitializeFromDeath(Identity, Identity.SourceTier, Pose);
        if (!Body->ServerCaptureBody(Npc, Velocity, Life.LethalBodyImpact)) {
            Body->Destroy();
            Body = nullptr;
        } else if (const auto *Husk = Cast<AMythicNpcHusk>(&Npc)) {
            if (const auto *Kind = MythicPedFactory::GetKinds().Species.FindRef(Husk->GetKindIndex())) {
                Body->ServerInitializeHarvest(Kind->HarvestYields);
            }
        } else if (const AMythicCreatureCharacter *Creature = Cast<AMythicCreatureCharacter>(&Npc)) {
            Body->ServerInitializeHarvest(Creature->GetHarvestYields());
        }
    }
    if (LivingWorld) {
        auto *Inventory = CastChecked<IInventoryProviderInterface>(&Npc)->GetEquipmentInventory();
        LivingWorld->SettleNpcPossessions(VictimId, IncidentId, Pose.GetLocation(), Inventory, Body);
    }

    Corpse = Body;
    if (Body) {
        Npc.SetActorHiddenInGame(true);
        Body->ServerPublishLoot();
    }
}

void FMythicDeathRecord::Resolve(UMythicLifeComponent &Life, AActor *Killer) {
    FMythicDeathRecord Death;
    Death.Settle(Life, Killer);
}

void FMythicDeathRecord::Settle(UMythicLifeComponent &Life, AActor *Killer) {
    AActor *Owner = Life.GetOwner();
    UWorld *World = Owner->GetWorld();
    auto *ASC = Life.AbilitySystemComponent.Get();
    auto *VictimNpc = Cast<AMythicNPCCharacter>(Owner);
    const bool bVictimIsPlayer = UMythicCombatRelationshipLibrary::IsPlayerPawn(Owner);
    auto *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    Pose = Owner->GetActorTransform();
    WorldTime = UMythicClockSubsystem::Now(*World);
    Origin = Life.LethalOrigin;
    Status = Life.LethalStatus;
    KillContext.CauseTags = MoveTemp(Life.LethalCauseTags);
    FindVictim(Life, *Owner, LivingWorld);
    Velocity = FMythicLifeRules::ResolveEntityVelocity(World, Entity, Owner);
    const bool bNonPlayerEntity = !bVictimIsPlayer
        && (VictimNpc != nullptr || (VictimId.IsValid() && VictimId.GetDomain() == EMythicEntityDomain::LivingWorld));

    const auto &SourceId = Life.LethalSource;
    // A leased host may already belong to someone else.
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
    const auto Outcome = Actions ? Actions->GetCombatIncidents().CloseDeath(Source, *Owner, SourceId) : MythicCombat::FIncidentOutcome{};
    IncidentId = Outcome.IncidentId.IsValid() ? Outcome.IncidentId : FGuid::NewGuid();
    if (bKilledByOther) KillerId = Actions ? Outcome.KillerId : SourceId;
    if (bKilledByOther && !bVictimIsPlayer) CollectCredit(*World, KillerController, Life.SharedKillCreditRange);

    const bool bCreature = ASC->HasMatchingGameplayTag(AI_KIND_CREATURE);
    const bool bOutlaw = MythicCombat::IsOutlawTarget(VictimFaction, VictimRole, LivingWorld);
    const FString KillerKey = KillerPS ? KillerPS->GetCanonicalPlayerKey() : FString();
    auto ViolenceDisposition = Outcome.Disposition;
    auto *Threats = World->GetSubsystem<UMythicPublicThreatSubsystem>();
    if (bKilledByOther && !KillerKey.IsEmpty()) {
        if (ViolenceDisposition == EMythicViolenceDisposition::None || ViolenceDisposition == EMythicViolenceDisposition::Unattributed) {
            ViolenceDisposition = MythicCombat::ClassifyNpcViolence(!bNonPlayerEntity || bCreature || bOutlaw, Outcome.bNpcInitiated);
        }
        if (Threats && VictimNpc && KillerPawn) {
            const bool bStartedFight = !Outcome.bNpcInitiated && !Outcome.bPublicThreatPrecededAttack;
            Threats->ResolveKilledThreat(*VictimNpc, *KillerPawn, KillerKey, bStartedFight);
        }
    }
    if (Threats && VictimNpc) Threats->ClearPublicThreat(VictimNpc);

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
        ? MythicCombat::ClassifyNpcViolence(bCreature || bOutlaw, Outcome.bNpcInitiated) : ViolenceDisposition;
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

    FGameplayTagContainer Tags;
    ASC->GetOwnedGameplayTags(Tags);
    static const FGameplayTag TierParent = AI_TIER_NORMAL.GetTag().RequestDirectParent();
    static const FGameplayTag AffiliationParent = AI_AFFILIATION_HUMAN.GetTag().RequestDirectParent();
    static const FGameplayTag KindParent = AI_KIND_CREATURE.GetTag().RequestDirectParent();
    FGameplayTag EnemyTierTag;
    FMythicCorpseIdentity CorpseIdentity;
    const FMythicEntityId ResolvedVictimId = VictimId.IsValid() ? VictimId : MythicCurrency::ResolveEntityId(Owner);
    CorpseIdentity.DeathIncidentId = IncidentId;
    CorpseIdentity.SourceEntityId = ResolvedVictimId;
    CorpseIdentity.SourceNameHash = MythicCurrency::EntityKeyHash(ResolvedVictimId);
    CorpseIdentity.RoleTag = VictimRole;
    KillContext.bCriticalKill = Life.bLethalCritical;
    KillContext.OverkillFraction = Life.LethalOverkillFraction;
    KillContext.HitsTaken = Life.GetStrikeCount();
    CorpseIdentity.KillContext = KillContext;
    for (const FGameplayTag &Tag : Tags) {
        if (Tag.MatchesTag(TierParent) && GetAITierInt(Tag) > CorpseIdentity.SourceTier) {
            CorpseIdentity.SourceTier = GetAITierInt(Tag);
            EnemyTierTag = Tag;
        }
        if (!CorpseIdentity.Faction.IsValid() && Tag.MatchesTag(AffiliationParent)) {
            CorpseIdentity.Faction = Tag;
        }
        if (!CorpseIdentity.SourceKind.IsValid() && Tag.MatchesTag(KindParent)) {
            CorpseIdentity.SourceKind = Tag;
        }
    }

    if (!CorpseIdentity.Faction.IsValid()) {
        CorpseIdentity.Faction = MythicCurrency::ResolveActorFactionTag(Owner, LivingWorld ? LivingWorld->GetFactionDatabase() : nullptr);
    }

    Life.CommitDeathState(Owner);
    if (bVictimIsPlayer) UMythicCognitiveBrainSubsystem::ClosePlayerEngagements(*Owner);
    MoralVector = KillAction.MoralVector;
    const bool bRecorded = (bNonPlayerEntity || bVictimIsPlayer) && LivingWorld && Publish(*LivingWorld, &KillAction.Claim);
    if (bRecorded && bNonPlayerEntity && Entity.IsSet()) MythicMass::MarkDead(*World, Entity, VictimId);
    if (bRecorded && bKilledByOther) {
        auto* Predator = Cast<AMythicNpcHusk>(Source);
        const auto* Prey = Cast<AMythicNpcHusk>(Owner);
        if (Predator && Prey) LivingWorld->RecordPredation(*Predator, KillerId, Prey->GetKind());
    }

    if (!bVictimIsPlayer && (VictimNpc || Owner->IsA<AMythicNpcHusk>())) {
        CaptureCorpse(Life, *Owner, CorpseIdentity, bRecorded ? LivingWorld : nullptr);
    }
    if (VictimNpc || bNonPlayerEntity) NotifyMemory(Owner, CorpseIdentity, KillerPS, KillerController, Killer);
    AwardCredit(Life, *Owner, EnemyTierTag, CorpseIdentity.SourceTier, !bNonPlayerEntity || bCreature || bOutlaw);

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
        if (auto *Pressure = World->GetSubsystem<UMythicRegionalPressureSubsystem>(); bCreature && Pressure) {
            const FVector KillLoc = Pose.GetLocation();
            Pressure->NotifyHuntingKillNear(KillLoc);
            const auto &Hunts = UMythicDirectorSettings::Get().ApexHunts;
            const auto *Species = BestiaryKey.IsValid() ? Hunts.Species.FindByPredicate(
                [BestiaryKey](const auto &Row) { return Row.BestiaryKey == BestiaryKey; }) : nullptr;
            Pressure->AddPressure(KillLoc, FMythicApexHuntRules::PressureChannel(Species), Hunts.HuntPressurePerKill);
        }
    }

    if (bKilledByOther && Actions) {
        KillAction.PerpFactionOverride = Source
            ? MythicCurrency::ResolveActorFaction(Source, LivingWorld ? LivingWorld->GetFactionDatabase() : nullptr)
            : MythicCurrency::ResolveNpcFaction(*World, KillerId);
        if (bRecorded) Actions->ObserveViolence(KillAction);
        else Actions->SubmitAction(KillAction);
        if (!KillerKey.IsEmpty()) {
            if (auto *Party = World->GetSubsystem<UMythicPartySubsystem>()) {
                Party->OnPlayerAction(KillerKey, KillAction.ActionTag, KillAction.MoralVector);
            }
        }
    }

    Life.OnDeathResolved.Broadcast(*this);
    Life.BP_OnDeath();
    Life.OnDeathNative.Broadcast(Owner);
    Life.OnDeath.Broadcast(Owner);
    Life.FinishDeath(Owner, Killer, ASC);
}
