
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/NPCDefinition.h"
#include "Mass/MythicNpcAgent.h"
#include "MassCommonFragments.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "Settings/MythicClockSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "MassMovementFragments.h"
#include "MassEntitySubsystem.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "GAS/Progression/MythicRenownComponent.h"
#include "World/LivingWorld/Vendetta/MythicVendettaSubsystem.h"
#include "World/LivingWorld/Encounters/MythicReputationEncounterMath.h"
#include "Settings/MythicDirectorSettings.h"
#include "World/Trading/MythicTradeLedgerSubsystem.h"
#include "World/GameDirector/MythicPacingDirectorSubsystem.h"
#include "Replication/MythicMassViewers.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "TimerManager.h"

DEFINE_LOG_CATEGORY(LogMythEncounter);

namespace {
FMythicEntityId PursuedPlayer(const APawn* Pawn) {
    const auto* Identity = IsValid(Pawn) ? Pawn->FindComponentByClass<UMythicEntityPresentationComponent>() : nullptr;
    return Identity ? Identity->GetAuthorityEntityId() : FMythicEntityId{};
}
}

void UMythicEncounterDirector::OnWorldBeginPlay(UWorld &InWorld) {
    Super::OnWorldBeginPlay(InWorld);
    if (InWorld.GetNetMode() == NM_Client || !InWorld.GetAuthGameMode()) {
        return;
    }

    if (UMythicLivingWorldSubsystem *LW = InWorld.GetSubsystem<UMythicLivingWorldSubsystem>()) {
        LivingWorld = LW;
        CausalFabric = LW->GetCausalFabric();
        FactionDB = LW->GetFactionDatabase();
        TerritoryGrid = LW->GetTerritoryGrid();
    }

    if (!CausalFabric || !FactionDB || !TerritoryGrid) {
        UE_LOG(LogMythEncounter, Warning,
               TEXT("EncounterDirector: Could not cache living world references. Director disabled."));
        return;
    }

    const auto &DirectorSettings = UMythicDirectorSettings::Get();
    MaxActiveEncounters = DirectorSettings.MaxActiveEncounters;
    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    EvaluationInterval = static_cast<float>(ClockSettings ? ClockSettings->CadenceInterval(ClockSettings->EncounterEvaluationCadenceId) : 0.0);

    if (ClockSettings) {
        EvaluationCadenceHandle = UMythicClockSubsystem::RegisterWorldCadence(
            &InWorld, ClockSettings->EncounterEvaluationCadenceId, TOptional<uint32>{},
            FSimpleDelegate::CreateUObject(this, &UMythicEncounterDirector::EvaluationTick));
    }

    ActiveEncounters.Reserve(MaxActiveEncounters);

    ClearObjective = DirectorSettings.EncounterClearObjective.LoadSynchronous();
    UE_LOG(LogMythEncounter, Log,
           TEXT("EncounterDirector initialized: EvalInterval=%.1fs, MaxActive=%d, Templates=%d"),
           EvaluationInterval, MaxActiveEncounters, LivingWorld->GetRoleCatalog().Encounters.Num());
}

void UMythicEncounterDirector::Deinitialize() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), EvaluationCadenceHandle);

    ActiveEncounters.Empty();
    ClearObjective = nullptr;
    TemplateCooldowns.Empty();

    Super::Deinitialize();
}


bool UMythicEncounterDirector::HasEncounterInCell(const FMythicCellCoord &Cell) const {
    for (const FMythicActiveEncounter &E : ActiveEncounters) {
        if (!E.Dispatch.IsValid() && E.Cell == Cell && E.State == EMythicEncounterState::Active) {
            return true;
        }
    }
    return false;
}

bool UMythicEncounterDirector::ForceCompleteEncounter(uint32 EncounterId) {
    for (int32 i = 0; i < ActiveEncounters.Num(); ++i) {
        if (ActiveEncounters[i].EncounterId == EncounterId) {
            FinishEncounter(i, false);
            return true;
        }
    }
    return false;
}

void UMythicEncounterDirector::ResetForLivingWorldRestore() {
    check(IsInGameThread());
    ActiveEncounters.Reset();
    TemplateCooldowns.Reset();
    NextEncounterId = 1;
}

void UMythicEncounterDirector::EvaluationTick() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicEncounterDirector_Eval);

    if (!CausalFabric || !FactionDB || !TerritoryGrid) {
        return;
    }

    const double WorldTime = UMythicClockSubsystem::Now(*GetWorld());

    UpdateActiveEncounters();

    MaybeOfferClearObjectives();

    if (ActiveEncounters.Num() >= MaxActiveEncounters) {
        return;
    }

    for (const auto& Template : LivingWorld->GetRoleCatalog().Encounters) {
        if (ActiveEncounters.Num() >= MaxActiveEncounters) {
            break;
        }

        if (IsOnCooldown(Template.EncounterTag, WorldTime, Template.CooldownSeconds)) {
            continue;
        }

        if (CountActiveInstances(Template.EncounterTag) >= Template.MaxConcurrentInstances) {
            continue;
        }

        FMythicCellCoord SpawnCell;
        FMythicFactionId SpawnFaction;
        float SpawnProbability = Template.BaseProbability;
        if (!EvaluateTemplate(Template, SpawnCell, SpawnFaction, SpawnProbability)) {
            continue;
        }

        if (HasEncounterInCell(SpawnCell)) {
            continue;
        }

        const uint32 Draw = HashCombine(GetTypeHash(SpawnCell), HashCombine(GetTypeHash(WorldTime), GetTypeHash(Template.DrawOrder)));
        if (!MythicCombat::RollSucceeds(SpawnProbability, FRandomStream(Draw).GetFraction())) {
            continue;
        }

        if (SpawnEncounter(Template, SpawnCell, SpawnFaction)) {
            TemplateCooldowns.FindOrAdd(Template.EncounterTag) = WorldTime;
        }
    }
}

bool UMythicEncounterDirector::EvaluateTemplate(
    const FMythicEncounterTemplate &Template,
    FMythicCellCoord &OutCell,
    FMythicFactionId &OutFaction,
    float &OutSpawnProbability) const {
    OutSpawnProbability = Template.BaseProbability;
    if (!Template.RequiredWorldState.IsEmpty()) {
        FGameplayTagContainer WorldState;
        if (const UWorld *World = GetWorld()) {
            if (const UMythicEnvironmentSubsystem *Env = UWorld::GetSubsystem<UMythicEnvironmentSubsystem>(World)) {
                Env->AppendWorldTags(WorldState);
            }
        }
        if (!Template.RequiredWorldState.Matches(WorldState)) {
            return false;
        }
    }

    struct FCandidateFaction {
        FMythicFactionId Id;
        float Military;
        int32 Population;
    };
    TArray<FCandidateFaction> Candidates;
    FactionDB->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &Data) {
        Candidates.Add({Id, Data.MilitaryStrength, Data.Population});
    });

    const bool bRelationGated =
        static_cast<uint8>(Template.MinFactionRelation) > static_cast<uint8>(EMythicFactionRelation::Neutral);

    TArray<FMythicFactionId> QualifyingFactions;
    for (const FCandidateFaction &C : Candidates) {
        if (C.Military < Template.MinMilitaryStrength) {
            continue;
        }
        if (C.Population < Template.MinPopulation) {
            continue;
        }
        if (bRelationGated) {
            bool bHasQualifyingRelation = false;
            for (const FCandidateFaction &Other : Candidates) {
                if (Other.Id == C.Id) {
                    continue;
                }
                if (static_cast<uint8>(FactionDB->GetRelationship(C.Id, Other.Id)) >= static_cast<uint8>(Template.MinFactionRelation)) {
                    bHasQualifyingRelation = true;
                    break;
                }
            }
            if (!bHasQualifyingRelation) {
                continue;
            }
        }

        TArray<FMythicCellCoord> Probe;
        TerritoryGrid->GetFactionCells(C.Id, 1, Probe);
        if (Probe.Num() > 0) {
            QualifyingFactions.Add(C.Id);
        }
    }

    if (QualifyingFactions.Num() == 0) {
        return false;
    }

    const FMythicFactionId ChosenFaction = QualifyingFactions[FMath::RandRange(0, QualifyingFactions.Num() - 1)];
    TArray<FMythicCellCoord> ChosenCells;
    TerritoryGrid->GetFactionCells(ChosenFaction, 32, ChosenCells);
    if (ChosenCells.Num() == 0) {
        return false;
    }
    OutCell = ChosenCells[FMath::RandRange(0, ChosenCells.Num() - 1)];
    OutFaction = ChosenFaction;

    if (Template.RequiredReputationBand.IsValid()) {
        if (UMythicDirectorSettings::Get().bReputationEncountersEnabled) {
            const FMythicPartyReputation PartyRep = ComputePartyReputation(OutCell);
            const float Scaled = FMythicReputationEncounterMath::ScaleWeight(
                Template.BaseProbability, Template.RequiredReputationBand, PartyRep, Template.ReputationWeightScale);
            if (Scaled <= 0.0f) {
                return false;
            }
            OutSpawnProbability = FMath::Clamp(Scaled, 0.0f, 1.0f);
        }
    }

    if (Template.bCargoHeatAmbush && TerritoryGrid) {
        if (const UWorld *World = GetWorld()) {
            if (const UMythicTradeLedgerSubsystem *Ledger = World->GetSubsystem<UMythicTradeLedgerSubsystem>()) {
                const float Heat = Ledger->GetMaxCargoHeatAt(TerritoryGrid->CellToWorld(OutCell));
                if (Heat > 0.0f) {
                    OutSpawnProbability = FMath::Clamp(OutSpawnProbability * (1.0f + Heat), 0.0f, 1.0f);
                }
            }
        }
    }

    if (const UWorld *World = GetWorld()) {
        if (const UMythicPacingDirectorSubsystem *Pacing = World->GetSubsystem<UMythicPacingDirectorSubsystem>()) {
            const float Intensity = Pacing->GetSpawnIntensityMultiplier();
            if (Intensity > 0.0f && !FMath::IsNearlyEqual(Intensity, 1.0f)) {
                OutSpawnProbability = FMath::Clamp(OutSpawnProbability * Intensity, 0.0f, 1.0f);
            }
        }
    }
    return true;
}

FMythicPartyReputation UMythicEncounterDirector::ComputePartyReputation(const FMythicCellCoord &Cell) const {
    (void)Cell;

    FMythicPartyReputation Rep;
    const UWorld *World = GetWorld();
    if (!World) {
        return Rep;
    }

    const UMythicVendettaSubsystem *Vendetta = World->GetSubsystem<UMythicVendettaSubsystem>();

    int32 TierSum = 0;
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It) {
        const AMythicPlayerController *PC = Cast<AMythicPlayerController>(It->Get());
        if (!PC || !PC->HasAuthority()) {
            continue;
        }
        const AMythicPlayerState *PS = PC->GetPlayerState<AMythicPlayerState>();
        if (!PS) {
            continue;
        }
        const UMythicRenownComponent *Renown = PS->GetRenownComponent();
        if (!Renown) {
            continue;
        }
        const int32 TierIndex = static_cast<int32>(Renown->GetGlobalTier());

        Rep.MaxTier = FMath::Max(Rep.MaxTier, TierIndex);
        TierSum += TierIndex;
        ++Rep.NumPlayers;

        if (Vendetta) {
            Rep.VendettaHeat = FMath::Max(Rep.VendettaHeat, Vendetta->GetMaxThreatForPlayer(PS->GetCanonicalPlayerKey()));
        }
    }

    if (Rep.NumPlayers > 0) {
        Rep.AvgTier = static_cast<float>(TierSum) / static_cast<float>(Rep.NumPlayers);
    }
    return Rep;
}

bool UMythicEncounterDirector::SpawnEncounter(
    const FMythicEncounterTemplate &Template,
    const FMythicCellCoord &Cell,
    FMythicFactionId Faction) {
    if (!LivingWorld || !LivingWorld->IsSystemActive() || !FactionDB || !TerritoryGrid) return false;
    auto* Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || Mass->GetMutableEntityManager().IsProcessing()) return false;

    const bool bWildlife = Template.Source == EMythicEncounterSource::Ecology;
    const FMythicCreatureSpeciesRow *Species = nullptr;
    if (bWildlife) {
        const EMythicBiome Biome = TerritoryGrid->GetBiomeAtCell(Cell);
        for (const FMythicCreatureSpeciesRow *Row : LivingWorld->FindWildCreatureSpecies(Biome)) {
            if (LivingWorld->FindKind(Row->SpeciesTag)
                && (!Species || Row->SpawnWeight > Species->SpawnWeight)) {
                Species = Row;
            }
        }
        if (!Species) {
            return false;
        }
    }

    FMythicActiveEncounter NewEncounter;
    NewEncounter.TemplateTag = Template.EncounterTag;
    NewEncounter.State = EMythicEncounterState::Active;
    NewEncounter.Cell = Cell;
    NewEncounter.OriginFaction = Faction;
    NewEncounter.ActivationTime = UMythicClockSubsystem::Now(*GetWorld());
    NewEncounter.MaxDurationSeconds = Template.MaxDurationSeconds;

    const EMythicDangerTier CellDanger =
        TerritoryGrid ? TerritoryGrid->GetCellDangerTier(Cell) : EMythicDangerTier::Safe;
    NewEncounter.EntityCount = MythicEncounters::DangerScaledEntityCount(Template.EntityCount, CellDanger);

    if (Template.RequiredReputationBand.IsValid()) {
        if (UMythicDirectorSettings::Get().bReputationEncountersEnabled) {
            const FMythicPartyReputation PartyRep = ComputePartyReputation(Cell);
            NewEncounter.EntityCount = FMythicReputationEncounterMath::ScalePackSize(
                NewEncounter.EntityCount, Template.RequiredReputationBand, PartyRep, Template.ReputationWeightScale,
20);
        }
    }

    FMythicPedSpawnRequest Request;
    Request.Cell = Cell;
    Request.Role = Template.Role;
    auto& Manager = Mass->GetMutableEntityManager();
    if (Species) {
        Request.Purpose = EMythicPedPurpose::Encounter;
        Request.Species = Species->SpeciesTag;
        TArray<FMythicCreaturePedData> Peds;
        Peds.Reserve(NewEncounter.EntityCount);
        for (int32 Index = 0; Index < NewEncounter.EntityCount; ++Index) {
            FMythicCreaturePedData Ped;
            if (MythicPedFactory::PrepareSpawn(*LivingWorld, Request, Ped)) Peds.Add(MoveTemp(Ped));
        }
        NewEncounter.SpawnedEntities = MythicPedFactory::CreateCreatureEntities(Manager, Peds, EMythicPedProjection::Encounter);
    } else {
        // The encounter location belongs to the target territory. The ambush originates with the authored enemy host.
        if (Template.Source == EMythicEncounterSource::Ambush) {
            Request.Purpose = EMythicPedPurpose::Ambush;
        } else {
            Request.Purpose = EMythicPedPurpose::Encounter;
            const UMythicFactionDatabase::FReadScope Published(*FactionDB);
            const auto* Source = Published.Find(Faction);
            if (!Source) return false;
            Request.Faction = Source->FactionTag;
        }
        MythicPedFactory::FRoleBatch Draw;
        if (!MythicPedFactory::Resolve(*LivingWorld, Request, Draw)) return false;
        NewEncounter.OriginFaction = Draw.Faction;
        TArray<FMythicHumanoidPedData> Peds;
        Peds.Reserve(NewEncounter.EntityCount);
        for (int32 Index = 0; Index < NewEncounter.EntityCount; ++Index) {
            FMythicHumanoidPedData Ped;
            if (MythicPedFactory::PrepareSpawn(*LivingWorld, Request, Draw, Ped)) Peds.Add(MoveTemp(Ped));
        }
        NewEncounter.SpawnedEntities = MythicPedFactory::CreateHumanoidEntities(Manager, Peds, EMythicPedProjection::Encounter);
    }

    if (NewEncounter.SpawnedEntities.IsEmpty()) return false;
    NewEncounter.EncounterId = NextEncounterId++;
    NewEncounter.EntityCount = NewEncounter.SpawnedEntities.Num();

    ActiveEncounters.Add(MoveTemp(NewEncounter));
    FMythicWorldEvent Event;
    Event.EventTag = Template.EncounterTag;
    Event.Cell = Cell;
    Event.PrimaryFaction = ActiveEncounters.Last().OriginFaction;
    Event.CategoryFlags = EMythicEventCategory::Encounter;
    LivingWorld->SubmitWorldEvent(Event);

    UE_LOG(LogMythEncounter, Log,
           TEXT("Encounter %d activated: %s at (%d,%d) (Faction %d, %d entities)"),
           ActiveEncounters.Last().EncounterId,
           *Template.EncounterTag.ToString(),
           Cell.X, Cell.Y,
           ActiveEncounters.Last().OriginFaction.Index,
           ActiveEncounters.Last().EntityCount);
    return true;
}

int32 UMythicEncounterDirector::CountPursuers(FGameplayTag Type, const APawn* Target) const {
    const auto Player = PursuedPlayer(Target);
    const auto* Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || !Type.IsValid() || (Target && !Player.IsValid())) return 0;
    const auto& Manager = Mass->GetEntityManager();
    int32 Count = 0;
    for (const auto& Encounter : ActiveEncounters) {
        if (Encounter.Dispatch != Type || Encounter.State != EMythicEncounterState::Active || (Target && Encounter.Target != Player)) continue;
        for (const auto Entity : Encounter.SpawnedEntities) {
            if (Manager.IsEntityActive(Entity) && !Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) ++Count;
        }
    }
    return Count;
}

FMythicEncounterResult UMythicEncounterDirector::RequestEncounter(const FMythicEncounterRequest& Request) {
    UWorld* World = GetWorld();
    if (!World || World->bIsTearingDown || World->IsNetMode(NM_Client) || !LivingWorld || !LivingWorld->IsSystemActive()
        || !TerritoryGrid || ActiveEncounters.Num() >= MaxActiveEncounters || !Request.Type.IsValid()
        || Request.Count <= 0 || Request.Count > MythicPedFactory::MaxPedsPerRequest || Request.Center.ContainsNaN()
        || !(Request.MinDistance >= 0.f && Request.MinDistance <= Request.MaxDistance) || !FMath::IsFinite(Request.MaxDistance)) return {};
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    if (!Views || !Mass || Mass->GetEntityManager().RequiresDeferredCommands()) return {};
    auto& Manager = Mass->GetMutableEntityManager();
    const auto& Policy = UMythicDirectorSettings::Get();
    const auto* Kind = LivingWorld->FindCreatureSpecies(Request.Type);
    const auto* Profile = Kind ? LivingWorld->FindKind(Request.Type) : LivingWorld->GetRoleKind();
    const auto& Roles = LivingWorld->GetRoleCatalog();
    const auto Named = Roles.FindCandidates(Request.Type);
    if (!Profile || (!Kind && Named.IsEmpty()) || (Kind && Kind->Habitat != EMythicCreatureHabitat::Wild)) return {};

    FMythicActiveEncounter Encounter;
    Encounter.Target = PursuedPlayer(Request.Target);
    if (Request.Target && (!Encounter.Target.IsValid() || Request.Target->GetWorld() != World)) return {};
    Encounter.Dispatch = Request.Type;
    Encounter.State = EMythicEncounterState::Active;
    Encounter.Cell = TerritoryGrid->WorldToCell(Request.Center);
    Encounter.ActivationTime = UMythicClockSubsystem::Now(*World);
    Encounter.MaxDurationSeconds = Kind ? Policy.ApexHunts.OfferLifetimeSeconds : Policy.DispatchLifetime;
    if (!(Encounter.MaxDurationSeconds > 0.f) || !TerritoryGrid->IsValidCoord(Encounter.Cell)) return {};

    const auto Seed = HashCombine(GetTypeHash(Encounter.Cell), HashCombine(NextEncounterId, GetTypeHash(Encounter.Target)));
    FRandomStream Stream(Request.Seed.Get(static_cast<int32>(Seed)));
    FMythicPedSpawnRequest Spawn;
    Spawn.Purpose = EMythicPedPurpose::Dispatch;
    if (Kind) {
        Spawn.Species = Kind->SpeciesTag;
    } else {
        const auto* Definition = Named[Stream.RandHelper(Named.Num())];
        Spawn.Role = Definition->Role;
        Spawn.Faction = Definition->Faction;
        const auto* Role = Roles.Find(Spawn.Role);
        if (!Role || (Request.Target && !Role->CanFight())) return {};
    }

    FMythicPlacementParams Placement;
    Profile->Body.SetDimensions(Placement);
    if (Request.Target) Placement.ReachableGoal = Request.Center;
    if (Request.Scatter && (!FMath::IsFinite(*Request.Scatter) || *Request.Scatter < 0.f)) return {};
    if (Request.Scatter) Placement.ScatterRadius = *Request.Scatter;
    const double Lift = Placement.CapsuleHalfHeight + UMythicIdentitySettings::Get().GroundClearance;
    TArray<FMythicHumanoidPedData, TInlineAllocator<MythicPedFactory::MaxPedsPerRequest>> People;
    TArray<FMythicCreaturePedData, TInlineAllocator<MythicPedFactory::MaxPedsPerRequest>> Others;
    TArray<FVector, TInlineAllocator<MythicPedFactory::MaxPedsPerRequest>> Positions;
    MythicPedFactory::FRoleBatch Draw;
    for (int32 Index = 0; Index < Request.Count; ++Index) {
        const float Angle = Stream.FRandRange(0.f, UE_TWO_PI);
        const float Radius = Stream.FRandRange(Request.MinDistance, Request.MaxDistance);
        Placement.IdentitySeed = Stream.GetUnsignedInt();
        Placement.CellCenterXY = Request.Center + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.) * Radius;
        FTransform Site;
        if (!MythicPlacement::FindValidSpawn(World, Placement, Site)) continue;
        Spawn.Location = Site.GetLocation() - FVector::UpVector * Lift;
        if (Positions.ContainsByPredicate([&](const FVector& Other) {
                return FVector::DistSquaredXY(Other, Spawn.Location) < FMath::Square(2.f * Placement.CapsuleRadius);
            })) continue;
        Spawn.Cell = TerritoryGrid->WorldToCell(Spawn.Location);
        Spawn.Seed = static_cast<int32>(Placement.IdentitySeed);
        if (Kind) {
            FMythicCreaturePedData Ped;
            if (!MythicPedFactory::PrepareSpawn(*LivingWorld, Spawn, Ped)) continue;
            Others.Add(MoveTemp(Ped));
        } else {
            if ((!Draw.Owner || Draw.Cell != Spawn.Cell) && !MythicPedFactory::Resolve(*LivingWorld, Spawn, Draw)) continue;
            FMythicHumanoidPedData Ped;
            if (!MythicPedFactory::PrepareSpawn(*LivingWorld, Spawn, Draw, Ped)) continue;
            People.Add(MoveTemp(Ped));
        }
        Positions.Add(Spawn.Location);
    }
    if (Positions.IsEmpty()) return {};
    Encounter.OriginFaction = Draw.Faction;
    Encounter.SpawnedEntities = Kind ? MythicPedFactory::CreateCreatureEntities(Manager, Others, EMythicPedProjection::Encounter)
        : MythicPedFactory::CreateHumanoidEntities(Manager, People, EMythicPedProjection::Encounter);
    Encounter.EntityCount = Encounter.SpawnedEntities.Num();
    if (!Encounter.EntityCount) return {};

    TArray<MythicPedFactory::FAgentSite, TInlineAllocator<MythicPedFactory::MaxPedsPerRequest>> Sites;
    for (int32 i = 0; i < Encounter.EntityCount; ++i) Sites.Add({Encounter.SpawnedEntities[i], Positions[i]});
    MythicPedFactory::ActivateAgents(Manager, *LivingWorld, Sites);
    for (const auto& Site : Sites) {
        auto* Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Site.Entity);
        if (Fight) {
            Fight->Remember(Encounter.Target, Encounter.ActivationTime, true);
            if (Request.Target) Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Site.Entity).TravelTo(Request.Center);
            auto& Pose = Manager.GetFragmentDataChecked<FTransformFragment>(Site.Entity).GetMutableTransform();
            Pose.SetRotation((Request.Center - Site.Position).GetSafeNormal2D().ToOrientationQuat());
        }
        if (!Fight || !Views->Find(Site.Entity)) {
            MythicPedFactory::ReleaseAgents(Manager, Encounter.SpawnedEntities);
            for (auto Entity : Encounter.SpawnedEntities) {
                LivingWorld->TryRetireEntityIdentity(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId());
                Manager.DestroyEntity(Entity);
            }
            return {};
        }
    }
    Encounter.EncounterId = NextEncounterId++;
    const FMythicEncounterResult Result{Encounter.EncounterId, Encounter.EntityCount, Sites[0].Entity, Sites[0].Position};
    ActiveEncounters.Add(MoveTemp(Encounter));
    return Result;
}

void UMythicEncounterDirector::UpdateActiveEncounters() {
    auto* Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || Mass->GetEntityManager().RequiresDeferredCommands()) return;
    auto& Manager = Mass->GetMutableEntityManager();
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    const auto& Viewers = FMythicMassViewers::Read(*GetWorld());
    for (int32 Index = ActiveEncounters.Num() - 1; Index >= 0; --Index) {
        auto& Encounter = ActiveEncounters[Index];
        if (Encounter.State == EMythicEncounterState::Completing) {
            if (RetireMembers(Encounter)) ActiveEncounters.RemoveAtSwap(Index);
            continue;
        }
        const bool bPursuit = Encounter.Target.IsValid();
        bool bPresent = false;
        if (bPursuit) {
            for (const auto& Viewer : Viewers.All()) {
                if (Viewer.bTracksBody && PursuedPlayer(Viewer.Pawn.Get()) == Encounter.Target) {
                    bPresent = true;
                    break;
                }
            }
        }

        bool bDefeated = true;
        bool bTracking = false;
        for (const auto Entity : Encounter.SpawnedEntities) {
            if (!Manager.IsEntityActive(Entity) || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) continue;
            bDefeated = false;
            if (!bPursuit || !bPresent) break;
            auto* Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Entity);
            if (!Fight) continue;
            auto& Agent = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity);
            const bool bContact = Fight->Opponent == Encounter.Target;
            if (bContact) Agent.bTravel = false;
            // Reaching the last reported position can take longer than combat memory.
            if (bContact || (Agent.bTravel && !Manager.GetFragmentDataChecked<FMassVelocityFragment>(Entity).Value.IsNearlyZero())) {
                Fight->Remember(Encounter.Target, Now, true);
            }
            bTracking |= Now < Fight->RememberUntil;
        }
        if (bDefeated || Encounter.HasTimedOut(Now) || (bPursuit && !bTracking)) FinishEncounter(Index, bDefeated);
    }
}

void UMythicEncounterDirector::FinishEncounter(int32 Index, bool bDefeated) {
    auto& Encounter = ActiveEncounters[Index];
    if (Encounter.State != EMythicEncounterState::Active) return;
    Encounter.State = EMythicEncounterState::Completing;
    if (!Encounter.Dispatch.IsValid()) EmitEncounterCompletedEvent(Encounter, bDefeated);
    if (RetireMembers(Encounter)) ActiveEncounters.RemoveAtSwap(Index);
}

bool UMythicEncounterDirector::RetireMembers(FMythicActiveEncounter& Encounter) {
    UWorld* World = GetWorld();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || Mass->GetEntityManager().RequiresDeferredCommands()) return false;
    auto& Manager = Mass->GetMutableEntityManager();
    auto* Brain = World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const double Now = UMythicClockSubsystem::Now(*World);
    for (int32 Index = Encounter.SpawnedEntities.Num() - 1; Index >= 0; --Index) {
        const auto Entity = Encounter.SpawnedEntities[Index];
        if (Manager.IsEntityActive(Entity)) {
            const auto Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
            if (!Manager.DoesEntityHaveElement<FMythicEncounterRetirementFragment>(Entity)) {
                LivingWorld->CancelHuskRequest(Entity);
                if (Brain) Brain->ReleaseStrike(Id);
                if (auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity)) {
                    Agent->bEngaged = Agent->bHold = false;
                    Agent->TravelTo(Agent->Anchor);
                }
                Manager.AddFragmentToEntity(Entity, FMythicEncounterRetirementFragment::StaticStruct());
            }
            if (LivingWorld->HasHuskDemand(Entity) || (Views && Views->Lingers(Entity))) continue;

            auto& Retirement = Manager.GetFragmentDataChecked<FMythicEncounterRetirementFragment>(Entity);
            if (Retirement.NextObserverCheck > Now) continue;
            const auto* Shape = Manager.GetFragmentDataPtr<FMythicCombatCapsuleFragment>(Entity);
            const auto* Pose = Manager.GetFragmentDataPtr<FTransformFragment>(Entity);
            if (Shape && Pose && Views && Views->Find(Entity) && MythicPlacement::IsObserved(World,
                Pose->GetTransform().GetLocation() + FVector::UpVector * Shape->CenterHeightOffset, Shape->Radius, Shape->HalfHeight)) {
                Retirement.NextObserverCheck = Now + UMythicPopulationSettings::Get().BodyVisibilityCheckInterval;
                continue;
            }

            const auto Result = LivingWorld->TryRetireEntityIdentity(Id);
            if (Result == EMythicEntityRetirementResult::RejectedInvalid) continue;
            if (Result == EMythicEntityRetirementResult::RetainedByDurableReference) {
                Manager.RemoveFragmentFromEntity(Entity, FMythicEncounterRetirementFragment::StaticStruct());
                Manager.RemoveTagFromEntity(Entity, FMythicEncounterEntityTag::StaticStruct());
                if (auto* Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Entity)) {
                    Fight->Opponent.Reset();
                    Fight->Focus.Reset();
                    Fight->bOrdered = false;
                    Fight->RememberUntil = 0.;
                }
            } else {
                MythicPedFactory::ReleaseAgents(Manager, MakeArrayView(&Entity, 1));
                if (auto* Graph = LivingWorld->GetSocialGraph()) {
                    TArray<FMassEntityHandle> Neighbors;
                    Graph->RemoveAllEdges(Entity, Neighbors);
                }
                Manager.DestroyEntity(Entity);
            }
        }
        Encounter.SpawnedEntities.RemoveAtSwap(Index, EAllowShrinking::No);
    }
    return Encounter.SpawnedEntities.IsEmpty();
}

void UMythicEncounterDirector::MaybeOfferClearObjectives() {
    if (ActiveEncounters.Num() == 0) {
        return;
    }
    if (!ClearObjective) {
        return;
    }
    const UWorld *World = GetWorld();
    if (!World || !TerritoryGrid) {
        return;
    }

    for (const auto &Viewer : FMythicMassViewers::Read(*World).All()) {
        auto *PC = Cast<AMythicPlayerController>(Viewer.Controller.Get());
        if (!PC || !PC->HasAuthority() || !Viewer.Pawn.IsValid()) continue;
        if (!HasEncounterInCell(TerritoryGrid->WorldToCell(Viewer.Location))) continue;
        if (UObjectiveTracker *Tracker = PC->GetObjectiveTracker()) {
            Tracker->ServerAddObjective(ClearObjective);
        }
    }
}

void UMythicEncounterDirector::EmitEncounterCompletedEvent(const FMythicActiveEncounter &Encounter, bool bDefeated) const {
    if (!LivingWorld) {
        return;
    }
    FMythicWorldEvent CompletedEvent;
    CompletedEvent.EventTag = bDefeated ? TAG_LIVINGWORLD_EVENT_ENCOUNTER_DEFEATED : TAG_LIVINGWORLD_EVENT_ENCOUNTER_COMPLETED;
    CompletedEvent.Cell = Encounter.Cell;
    CompletedEvent.PrimaryFaction = Encounter.OriginFaction;
    CompletedEvent.Significance = bDefeated ? 0.6f : 0.5f;
    CompletedEvent.CategoryFlags = EMythicEventCategory::Encounter;
    LivingWorld->SubmitWorldEvent(CompletedEvent);
}


bool UMythicEncounterDirector::IsOnCooldown(const FGameplayTag &TemplateTag, double WorldTime, float CooldownSeconds) const {
    const double *LastActivation = TemplateCooldowns.Find(TemplateTag);
    if (!LastActivation) {
        return false;
    }
    return (WorldTime - *LastActivation) < static_cast<double>(CooldownSeconds);
}

int32 UMythicEncounterDirector::CountActiveInstances(const FGameplayTag &TemplateTag) const {
    int32 Count = 0;
    for (const FMythicActiveEncounter &E : ActiveEncounters) {
        if (E.TemplateTag == TemplateTag && E.State == EMythicEncounterState::Active) {
            ++Count;
        }
    }
    return Count;
}
