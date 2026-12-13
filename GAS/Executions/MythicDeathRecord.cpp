#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Mass/MythicMassSignals.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/Creatures/MythicCreatureAIController.h"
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
#include "Settings/MythicDeveloperSettings.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Party/PartySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Player/MythicFactionStandingComponent.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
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
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Engine/GameInstance.h"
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

bool FMythicDeathRecord::Publish(UMythicLivingWorldSubsystem &Living) {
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
    if (!Living.SubmitWorldEvent(Event, nullptr, bPlayer ? nullptr : &Impact)) return false;
    WorldTime = Event.WorldTime;
    return bPlayer || Registry->RegisterDeath(VictimId, VictimFaction, VictimRole, Cell, WorldTime);
}

void FMythicDeathRecord::FindVictim(AActor &Owner, AMythicNPCCharacter *Npc, const UMythicLivingWorldSubsystem *Living) {
    const auto *Brain = Owner.FindComponentByClass<UMythicCognitiveBrainComponent>();
    if (Brain) {
        Entity = Brain->GetSourceEntity();
        VictimFaction = Brain->GetFaction();
        VictimRole = Brain->GetRole();
        Cell = Brain->GetHomeCell();
    }
    if (const auto *Animal = Cast<AMythicCreatureCharacter>(Npc)) Entity = Animal->GetCreatureMassHandle();
    if (const auto *Grid = Living ? Living->GetTerritoryGrid() : nullptr) Cell = Grid->WorldToCell(Pose.GetLocation());
    if (Entity.IsSet()) {
        auto *Mass = Owner.GetWorld()->GetSubsystem<UMassEntitySubsystem>();
        if (Mass && Mass->GetEntityManager().IsEntityValid(Entity)) {
            const FMassEntityView View(Mass->GetEntityManager(), Entity);
            bAffectsFaction = !View.HasTag<FMythicDebugPedTag>();
            if (const auto *Id = View.GetFragmentDataPtr<FMythicIdentityFragment>()) {
                VictimId = Id->EntityId;
                if (Id->Faction.IsValid()) VictimFaction = Id->Faction;
                if (Id->RoleTag.IsValid()) VictimRole = Id->RoleTag;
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
    const int32 Level = Npc ? Npc->GetNPCDataRef().CombatLevel : 1;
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
    if (!Brain) return;
    UWorld *World = Owner->GetWorld();
    FMythicCemeteryDeathRecord Record;
    Record.SourceNameHash = Identity.SourceNameHash;
    Record.DisplayName = Brain->GetDisplayName();
    Record.RoleTag = VictimRole;
    Record.HomeCell = Brain->GetHomeCell();
    Record.DeathLocation = Pose.GetLocation();
    Record.DeathTime = WorldTime;
    Record.Faction = Identity.Faction;
    Record.SourceTier = Identity.SourceTier;
    Record.Significance = static_cast<float>(Identity.SourceTier);
    auto *KillerPC = Cast<AMythicPlayerController>(Controller);
    uint32 KillerNameHash = 0;
    if (KillerPS) {
        KillerNameHash = GetTypeHash(KillerPS->GetCanonicalPlayerKey());
    }
    else if (Killer && Killer != Owner) {
        KillerNameHash = GetTypeHash(Killer->GetFName());
    }
    Record.KillerNameHash = KillerNameHash;

    if (UMythicCemeterySubsystem *Cemetery = World->GetSubsystem<UMythicCemeterySubsystem>()) {
        Cemetery->NotifyDeath(Record);
    }

    if (KillerPS) {
        if (UMythicAcquaintanceComponent *Acquaintance = KillerPS->GetAcquaintanceComponent()) {
            Acquaintance->ServerRecordInteraction(Record.SourceNameHash, Record.Faction, EMythicNpcInteraction::Killed);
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
                DossierComp->ServerRecordNpcDeath(Record.SourceNameHash, KillerNameHash, Record.DisplayName,
                                                  Record.Faction, Record.RoleTag, bIsKiller);
            }
        }
    }

    if (KillerPC) {
        if (UMythicAvengerSubsystem *Avengers = World->GetSubsystem<UMythicAvengerSubsystem>()) {
            Avengers->NotifyNpcKilledByPlayer(Record.SourceNameHash, Record.DisplayName, Record.RoleTag,
                                              Record.Significance, VictimFaction, KillerPC);
        }
    }
}

void FMythicDeathRecord::CaptureCorpse(UMythicLifeComponent &Life, AMythicNPCCharacter &Npc,
    const FMythicCorpseIdentity &Identity, UMythicLivingWorldSubsystem *LivingWorld) {
    bool bHasLiveInventory = false;
    bool bSettledLiveInventory = false;
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const TSubclassOf<AMythicCorpse> SpawnClass = Life.CorpseClass ? Life.CorpseClass : TSubclassOf<AMythicCorpse>(AMythicCorpse::StaticClass());
    auto *Body = Npc.GetWorld()->SpawnActor<AMythicCorpse>(SpawnClass, Pose, Params);
    if (Body) {
        Body->ServerInitializeFromDeath(Identity, Identity.SourceTier, Pose);
        if (!Body->ServerCaptureBody(Npc, Velocity, Life.LethalBodyImpact)) {
            Body->Destroy();
            Body = nullptr;
        } else if (const AMythicCreatureCharacter *Creature = Cast<AMythicCreatureCharacter>(&Npc)) {
            Body->ServerInitializeHarvest(Creature->GetHarvestYields());
        }
        if (Body) {
            const auto Inventories = Npc.GetInventoryView();
            bHasLiveInventory = !Inventories.IsEmpty();
            TArray<UMythicItemInstance *, TInlineAllocator<16>> Possessions;
            for (const UMythicInventoryComponent *Inventory : Inventories) {
                for (const FMythicInventorySlotEntry &Slot : Inventory->GetAllSlots()) {
                    if (Slot.bCanPlayerTake && IsValid(Slot.SlottedItemInstance)) {
                        Possessions.Add(Slot.SlottedItemInstance);
                    }
                }
            }
            bSettledLiveInventory = Possessions.IsEmpty() || Body->GetContainerInventory()->TryInsertItemsIntoEmptyCarriedSlots(Possessions, true);
            if (!bSettledLiveInventory) {
                UE_LOG(Myth, Warning, TEXT("Live possessions could not be moved to the corpse of %s"), *GetNameSafe(&Npc));
            }
        }
    }

    Corpse = Body;
    if (Body) {
        Npc.SetActorHiddenInGame(true);
        if (bHasLiveInventory && bSettledLiveInventory && LivingWorld) {
            if (UMythicPersistentNPCRegistry *Registry = LivingWorld->GetPersistentNPCRegistry()) {
                Registry->MarkResidentPossessionsClaimed(VictimId);
            }
        }
        if (!bHasLiveInventory && LivingWorld && VictimId.IsValid()
            && !LivingWorld->TransferNpcPossessionsToCorpse(VictimId, *Body->GetContainerInventory())) {
            UE_LOG(Myth, Verbose, TEXT("No personal possessions transferred to corpse for %s"), *VictimId.ToDebugString());
        }
        Body->ServerPublishLoot();
    }
    if (LivingWorld && VictimId.IsValid()) {
        if (UMythicPersistentNPCRegistry *Registry = LivingWorld->GetPersistentNPCRegistry()) {
            Registry->DiscardTemporaryNpcInventory(VictimId);
        }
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
    auto *Game = World->GetGameInstance();
    auto *LivingWorld = Game ? Game->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    Pose = Owner->GetActorTransform();
    Velocity = Owner->GetVelocity();
    WorldTime = UMythicClockSubsystem::Now(*World);
    Origin = Life.LethalOrigin;
    Status = Life.LethalStatus;
    HitTags = MoveTemp(Life.LethalHitTags);
    FindVictim(*Owner, VictimNpc, LivingWorld);

    APawn *KillerPawn = nullptr;
    AController *KillerController = nullptr;
    APlayerState *KillerBasePS = nullptr;
    UMythicGameplayEffectContextLibrary::ResolveInstigator(Killer, KillerPawn, KillerController, KillerBasePS);
    auto *KillerPS = Cast<AMythicPlayerState>(KillerBasePS);
    const bool bKilledByOther = UMythicLifeComponent::IsKillCreditedToOther(Owner, Killer, KillerPawn);
    AActor *Source = KillerPawn ? static_cast<AActor *>(KillerPawn) : Killer;
    auto *Actions = World->GetSubsystem<UMythicActionEventSubsystem>();
    const auto Outcome = Actions ? Actions->GetCombatIncidents().CloseDeath(Source, *Owner) : MythicCombat::FIncidentOutcome{};
    IncidentId = Outcome.IncidentId.IsValid() ? Outcome.IncidentId : FGuid::NewGuid();
    if (bKilledByOther) KillerId = Outcome.KillerId;
    if (bKilledByOther && !bVictimIsPlayer) CollectCredit(*World, KillerController, Life.SharedKillCreditRange);

    const bool bCreature = ASC->HasMatchingGameplayTag(AI_KIND_CREATURE);
    const bool bOutlaw = MythicCombat::IsOutlawTarget(VictimFaction, VictimRole, LivingWorld);
    const FString KillerKey = KillerPS ? KillerPS->GetCanonicalPlayerKey() : FString();
    auto ViolenceDisposition = Outcome.Disposition;
    auto *Threats = World->GetSubsystem<UMythicPublicThreatSubsystem>();
    if (bKilledByOther && !KillerKey.IsEmpty()) {
        if (ViolenceDisposition == EMythicViolenceDisposition::None || ViolenceDisposition == EMythicViolenceDisposition::Unattributed) {
            ViolenceDisposition = MythicCombat::ClassifyNpcViolence(!VictimNpc || bCreature || bOutlaw, Outcome.bNpcInitiated);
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
    KillAction.SubjectEntityId = VictimId;
    KillAction.OverrideCell = Cell;
    const EMythicViolenceDisposition DefaultDisposition = ViolenceDisposition == EMythicViolenceDisposition::DefenseOfOthers
        ? MythicCombat::ClassifyNpcViolence(bCreature || bOutlaw, Outcome.bNpcInitiated) : ViolenceDisposition;
    KillAction.CrimeKind = DefaultDisposition == EMythicViolenceDisposition::Unlawful ? EMythicCrimeKind::Murder : EMythicCrimeKind::None;
    KillAction.ViolenceDisposition = ViolenceDisposition;
    KillAction.PerpPlayerKey = KillerKey;
    KillAction.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL;
    KillAction.CategoryFlags = EMythicEventCategory::Combat | EMythicEventCategory::Death;
    if (bKilledByOther && VictimNpc) {
        if (!Outcome.Jurisdiction.IsValid()) {
            KillAction.CrimeJurisdictionOverride = ResolveViolenceJurisdiction(LivingWorld, Pose.GetLocation(), VictimFaction);
        }
        EvaluateViolenceLaw(World, LivingWorld, Pose.GetLocation(), VictimRole, KillAction);
    }
    const bool bTerritorialCrime = MythicCombat::IsTerritorialViolenceCrime(KillAction);
    if (bTerritorialCrime || KillAction.FactionLawDecision.Command.Verdict == EMythicFactionLawVerdict::Crime) {
        KillAction.MoralVector = FMythicMoralSignature::MakeKillActionMoralVector();
    }

    FGameplayTagContainer Tags;
    ASC->GetOwnedGameplayTags(Tags);
    static const FGameplayTag TierParent = AI_TIER_NORMAL.GetTag().RequestDirectParent();
    static const FGameplayTag AffiliationParent = AI_AFFILIATION_HUMAN.GetTag().RequestDirectParent();
    static const FGameplayTag KindParent = AI_KIND_CREATURE.GetTag().RequestDirectParent();
    FGameplayTag EnemyTierTag;
    FMythicCorpseIdentity CorpseIdentity;
    CorpseIdentity.DeathIncidentId = IncidentId;
    CorpseIdentity.SourceEntityId = VictimId;
    CorpseIdentity.SourceNameHash = GetTypeHash(Owner->GetFName());
    CorpseIdentity.RoleTag = VictimRole;
    KillContext.bCriticalKill = Life.bLethalCritical;
    KillContext.bBurnKill = Life.bLethalBurn;
    KillContext.bBleedKill = Life.bLethalBleed;
    KillContext.bPoisonKill = Life.bLethalPoison;
    KillContext.OverkillFraction = Life.LethalOverkillFraction;
    KillContext.HitsTaken = Life.DamageEventsTaken;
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

    Life.CommitDeathState(Owner);
    if (bVictimIsPlayer) UMythicCognitiveBrainSubsystem::ClosePlayerEngagements(*Owner);
    MoralVector = KillAction.MoralVector;
    const bool bRecorded = (VictimNpc || bVictimIsPlayer) && LivingWorld && Publish(*LivingWorld);
    if (bRecorded && VictimNpc && Entity.IsSet()) MythicMass::MarkDead(*World, Entity, VictimId);
    if (LivingWorld && bKilledByOther) {
        auto *Predator = Cast<AMythicCreatureCharacter>(KillerPawn);
        const auto *AI = Predator ? Cast<AMythicCreatureAIController>(Predator->GetController()) : nullptr;
        if (AI && AI->GetBehaviorMode() == EMythicEncounterMode::Hunt && AI->GetBehaviorTarget() == Owner) {
            LivingWorld->RecordCreaturePredation(*Predator);
        }
    }

    if (VictimNpc && !bVictimIsPlayer) CaptureCorpse(Life, *VictimNpc, CorpseIdentity, LivingWorld);
    if (VictimNpc) NotifyMemory(Owner, CorpseIdentity, KillerPS, KillerController, Killer);
    AwardCredit(Life, *Owner, EnemyTierTag, CorpseIdentity.SourceTier, !VictimNpc || bCreature || bOutlaw);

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
            const auto &Hunts = GetDefault<UMythicDeveloperSettings>()->ApexHunts;
            const auto *Species = BestiaryKey.IsValid() ? Hunts.Species.FindByPredicate(
                [BestiaryKey](const auto &Row) { return Row.BestiaryKey == BestiaryKey; }) : nullptr;
            Pressure->AddPressure(KillLoc, FMythicApexHuntRules::PressureChannel(Species), Hunts.HuntPressurePerKill);
        }
    }

    if (bKilledByOther && Actions) {
        if (const auto *Brain = Source ? Source->FindComponentByClass<UMythicCognitiveBrainComponent>() : nullptr) {
            KillAction.PerpFactionOverride = Brain->GetFaction();
        }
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
