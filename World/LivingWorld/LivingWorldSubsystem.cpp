
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Simulation/MythicWeatherSimulation.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/NPCs/MythicNPCManager.h"
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Chronicle/MythicWorldChronicleSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Death/MythicCorpseHazardSubsystem.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Simulation/WorldSimThread.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Simulation/SchemeEngine.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "World/LivingWorld/Spawn/MythicDesignerSpawner.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "Settings/MythicDeveloperSettings.h"
#include "AI/Party/PartySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "World/Entity/MythicEntityViewerKnowledgeComponent.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Debug/MythicLivingWorldDecisionHistory.h"
#include "Mass/Processors/CreatureEcologyProcessor.h"
#include "Mass/Processors/TravelerSpawnerProcessor.h"
#include "MassEntitySubsystem.h"
#include "MassEntityQuery.h"
#include "MassExecutionContext.h"
#include "Async/Async.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Serialization/MemoryReader.h"
#include "VisualLogger/VisualLogger.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameStateBase.h"

namespace {
/** Bump on any change to a section's format. Another version is refused before the live world is torn down. */
constexpr int32 LivingWorldSaveVersion = 9;
constexpr int32 MaxRecentEncounters = 256;

FMythicEntityId GetEncounterEntityId(const AActor &Actor) {
    const auto *Presentation = Actor.FindComponentByClass<UMythicEntityPresentationComponent>();
    return Presentation ? Presentation->GetAuthorityEntityId() : FMythicEntityId();
}

void RollNpcPossessions(uint32 Seed, FMythicResidentRecord &Resident) {
    FRandomStream Random(HashCombine(Seed, 0xB34A2705u));
    for (const FMythicResidentPossessionRule &Rule : GetDefault<UMythicDeveloperSettings>()->ResidentPossessions) {
        if (Rule.Item.IsNull() || (Rule.Role.IsValid() && !Resident.RoleTag.MatchesTag(Rule.Role))
            || Random.FRand() >= Rule.Chance) {
            continue;
        }
        const int32 Min = FMath::Clamp(Rule.MinQuantity, 1, 64);
        const int32 Max = FMath::Clamp(Rule.MaxQuantity, Min, 64);
        Resident.Possessions.Add({Rule.Item.ToSoftObjectPath(), Random.RandRange(Min, Max)});
    }
}
}

bool UMythicLivingWorldSubsystem::ShouldCreateSubsystem(UObject *Outer) const {
    return true;
}

UMythicLivingWorldSubsystem::~UMythicLivingWorldSubsystem() {
    StopSimulation();
}

void UMythicLivingWorldSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);

    UE_LOG(LogMythLivingWorld, Log, TEXT("Living World Subsystem initializing..."));

    if (!LoadSettings() || !WeatherCatalog.Initialize()) {
        UE_LOG(LogMythLivingWorld, Error, TEXT("Failed to load Living World settings. System will not start."));
        return;
    }

    InitializeSharedData();

    LoadCreatureSpecies();
    LoadCreaturePresentation();
    FWorldDelegates::OnWorldInitializedActors.AddUObject(this, &ThisClass::OnWorldReady);
    FWorldDelegates::OnWorldBeginTearDown.AddUObject(this, &ThisClass::OnWorldTearDown);
}

void UMythicLivingWorldSubsystem::OnWorldReady(const FActorsInitializedParams &Params) {
    UWorld *World = Params.World;
    if (!World || World->GetGameInstance() != GetGameInstance() || !World->IsGameWorld()
        || !World->GetAuthGameMode() || World->GetNetMode() == NM_Client || SimulationWorld == World) {
        return;
    }

    if (UWorld *PreviousWorld = SimulationWorld.Get()) {
        OnWorldTearDown(PreviousWorld);
    }
    if (!TerritoryConfig || !FactionDB || !TerritoryGrid) {
        return;
    }
    SimulationWorld = World;
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    double FirstTick = Clock->GetWorldTime() + Settings->SimTickIntervalSeconds;
    if (TravelEpoch) {
        Clock->Restore(TravelEpoch->WorldTime, TravelEpoch->bPaused);
        FirstTick = TravelEpoch->NextTick;
        TravelEpoch.Reset();
    }
    CausalFabric->BindWorld(World);
    FActorSpawnParameters SpawnParams;
    SpawnParams.Name = TEXT("MythicLivingWorldReplicator");
    Replicator = World->SpawnActor<AMythicLivingWorldReplicator>(SpawnParams);
    if (!WeatherSimulation) {
        const uint32 Seed = HashCombineFast(TerritoryConfig->BiomeWorldSeed, GetTypeHash(GetDefault<UMythicClockSettings>()->CalendarStart.GetTicks()));
        WeatherSimulation = MakePimpl<FMythicWeatherSimulation>(WeatherCatalog, Seed, Clock->GetWorldTime());
    }
    if (!AdoptWeather() && Replicator) {
        Replicator->PublishWeather(WeatherProjection);
    }
    if (!bAuthorityAssetsLoaded) {
        LoadCreatureEmbodiments();
        LoadCreatureInteractions();
        PreloadResidentPossessions();
        bAuthorityAssetsLoaded = true;
    }
    WarmEmbodimentPools();
    StartSimulation(FirstTick);
}

void UMythicLivingWorldSubsystem::OnWorldTearDown(UWorld *World) {
    if (SimulationWorld != World) {
        return;
    }
    const double NextTick = StopSimulation();
    if (const auto *Clock = World->GetSubsystem<UMythicClockSubsystem>()) {
        TravelEpoch = FSimulationEpoch{Clock->GetWorldTime(), NextTick, Clock->IsPaused()};
    }
    if (CausalFabric) {
        CausalFabric->BindWorld(nullptr);
    }
    SocialGraph->ResetForLivingWorldRestore();
    SimulationWorld.Reset();
    EmbodiedActors.Reset();
    EmbodimentPool.Reset();
    Replicator = nullptr;
}

void UMythicLivingWorldSubsystem::WarmEmbodimentPools() {
    if (!Settings || !Settings->bEnableEmbodimentPooling || Settings->EmbodimentPoolWarmCount <= 0) {
        return;
    }

    UClass *HumanoidClass = AMythicNPCCharacter::StaticClass();
    if (!Settings->EmbodiedNPCClass.IsNull()) {
        if (UClass *Loaded = Settings->EmbodiedNPCClass.LoadSynchronous()) {
            HumanoidClass = Loaded;
        }
    }
    WarmEmbodimentPool(HumanoidClass, Settings->EmbodimentPoolWarmCount);
}

void UMythicLivingWorldSubsystem::LoadCreatureSpecies() {
    TArray<const FMythicCreatureSpeciesRow *> Rows;
    if (Settings->CreatureSpeciesTable.IsNull()) {
        for (const FMythicCreatureSpeciesRow &Row : MythicCreatureDefaults::GetCodeDefaultSpecies()) {
            Rows.Add(&Row);
        }
    } else if (UDataTable *Table = Settings->CreatureSpeciesTable.LoadSynchronous();
               Table && Table->GetRowStruct() == FMythicCreatureSpeciesRow::StaticStruct()) {
        LoadedCreatureSpeciesTable = Table;
        Table->ForeachRow<FMythicCreatureSpeciesRow>(TEXT("Creature species catalog"),
            [&](const FName &, const FMythicCreatureSpeciesRow &Row) { Rows.Add(&Row); });
    }

    TMap<uint8, int32> IdCounts;
    TMap<FGameplayTag, int32> TagCounts;
    for (const FMythicCreatureSpeciesRow *Row : Rows) {
        ++IdCounts.FindOrAdd(Row->SpeciesId);
        ++TagCounts.FindOrAdd(Row->SpeciesTag);
    }
    for (const FMythicCreatureSpeciesRow *Row : Rows) {
        if (Row->SpeciesId == 0 || !Row->SpeciesTag.IsValid() || IdCounts.FindRef(Row->SpeciesId) != 1
            || TagCounts.FindRef(Row->SpeciesTag) != 1) {
            UE_LOG(LogMythLivingWorld, Warning, TEXT("Creature species %d (%s) has an invalid or duplicate identity."),
                static_cast<int32>(Row->SpeciesId), *Row->SpeciesTag.ToString());
            continue;
        }
        CreatureSpeciesRows.Add(Row->SpeciesId, Row);
        CreatureSpeciesIds.Add(Row->SpeciesTag, Row->SpeciesId);
        if (Row->Habitat == EMythicCreatureHabitat::Domestic) {
            if (Row->DomesticAnimalsPerAnchor > 0) {
                DomesticCreatureSpecies.Add(Row);
            }
        } else {
            WildCreatureSpecies.FindOrAdd(Row->Biome).Add(Row);
        }
    }
    const auto BySpeciesId = [](const FMythicCreatureSpeciesRow &A, const FMythicCreatureSpeciesRow &B) {
        return A.SpeciesId < B.SpeciesId;
    };
    DomesticCreatureSpecies.Sort(BySpeciesId);
    for (auto &Entry : WildCreatureSpecies) {
        Entry.Value.Sort(BySpeciesId);
    }
}

void UMythicLivingWorldSubsystem::LoadCreatureEmbodiments() {
    for (const auto &Entry : CreatureSpeciesRows) {
        const FMythicCreatureSpeciesRow *Row = Entry.Value;
        if (Row->EmbodimentClass.IsNull()) {
            continue;
        }
        UClass *Class = Row->EmbodimentClass.LoadSynchronous();
        if (!AMythicCreatureCharacter::CanUseEmbodimentClass(Class)) {
            UE_LOG(LogMythLivingWorld, Warning, TEXT("Creature species %s has no ready mesh and animation class."),
                *Row->SpeciesTag.ToString());
            continue;
        }
        CreatureEmbodimentClasses.Add(Row->SpeciesId, Class);
    }
}

const FMythicCreatureSpeciesRow *UMythicLivingWorldSubsystem::FindCreatureSpecies(uint8 SpeciesId) const {
    return CreatureSpeciesRows.FindRef(SpeciesId);
}

const FMythicCreatureSpeciesRow *UMythicLivingWorldSubsystem::FindCreatureSpecies(FGameplayTag SpeciesTag) const {
    return FindCreatureSpecies(CreatureSpeciesIds.FindRef(SpeciesTag));
}

uint16 UMythicLivingWorldSubsystem::AllocateCreaturePackId() {
    const uint16 PackId = NextCreaturePackId++;
    if (NextCreaturePackId == 0) {
        NextCreaturePackId = 1;
    }
    return PackId;
}

void UMythicLivingWorldSubsystem::LoadCreaturePresentation() {
    const auto &Reference = GetDefault<UMythicDeveloperSettings>()->CreaturePresentationTable;
    if (Reference.IsNull()) {
        return;
    }
    UDataTable *Table = Reference.LoadSynchronous();
    if (!Table || Table->GetRowStruct() != FMythicCreaturePresentationRow::StaticStruct()) {
        UE_LOG(LogMythLivingWorld, Warning, TEXT("Could not load creature presentation table %s."), *Reference.ToString());
        return;
    }
    LoadedCreaturePresentationTable = Table;
    TSet<uint8> SeenSpecies;
    Table->ForeachRow<FMythicCreaturePresentationRow>(TEXT("Creature presentation catalog"),
        [this, &SeenSpecies](const FName &Name, const FMythicCreaturePresentationRow &Row) {
            bool bDuplicate = false;
            SeenSpecies.Add(Row.SpeciesId, &bDuplicate);
            if (bDuplicate) {
                CreaturePresentationRows.Remove(Row.SpeciesId);
            }
            if (bDuplicate || !CreatureSpeciesRows.Contains(Row.SpeciesId)) {
                UE_LOG(LogMythLivingWorld, Warning, TEXT("Creature presentation row %s has unknown or duplicate species %u."),
                    *Name.ToString(), static_cast<uint32>(Row.SpeciesId));
                return;
            }
            CreaturePresentationRows.Add(Row.SpeciesId, &Row);
        });
}

const FMythicCreaturePresentationRow *UMythicLivingWorldSubsystem::FindCreaturePresentation(uint8 SpeciesId) const {
    return CreaturePresentationRows.FindRef(SpeciesId);
}

void UMythicLivingWorldSubsystem::LoadCreatureInteractions() {
    TArray<const FMythicCreatureSpeciesRow *> Species;
    CreatureSpeciesRows.GenerateValueArray(Species);
    const auto *Developer = GetDefault<UMythicDeveloperSettings>();
    CreatureAggressionMatrix.Build(Settings->CreatureAggressionMatrix.LoadSynchronous(), Species, Developer->CreatureInteractionRules);
}

FMythicCreatureInteraction UMythicLivingWorldSubsystem::GetCreatureInteraction(uint8 ObserverSpecies, uint8 TargetSpecies) const {
    return CreatureAggressionMatrix.Get(ObserverSpecies, TargetSpecies);
}

FMythicCreatureEcologyState UMythicLivingWorldSubsystem::ReadCreatureEcology(const AMythicCreatureCharacter &Actor) const {
    FMythicCreatureEcologyState State;
    State.Aggression = Actor.GetCurrentAggression();
    const UWorld *World = Actor.GetWorld();
    if (!World || !Actor.HasAuthority()) {
        return State;
    }
    const FMassEntityHandle Entity = Actor.GetCreatureMassHandle();
    if (!Entity.IsSet()) {
        if (Actor.DirectHungerUpdatedAt >= 0.0) {
            const float TimeSinceUpdate = static_cast<float>(UMythicClockSubsystem::Now(*World) - Actor.DirectHungerUpdatedAt);
            State.Hunger = FMath::Clamp(Actor.DirectHunger + TimeSinceUpdate * UMythicCreatureEcologyProcessor::HungerPerSecond, 0.0f, 1.0f);
        }
        return State;
    }
    const auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Settings || !Mass || !Mass->GetEntityManager().IsEntityValid(Entity)) {
        return State;
    }
    const FMassEntityManager &Manager = Mass->GetEntityManager();
    const FMythicCreatureFragment *Creature = Manager.GetFragmentDataPtr<FMythicCreatureFragment>(Entity);
    const FMythicIdentityFragment *Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
    if (!Creature || !Identity) {
        return State;
    }
    const FMythicCellCoord Cell = TerritoryGrid ? TerritoryGrid->WorldToCell(Actor.GetActorLocation()) : Identity->Cell;
    State.bNearHome = UMythicCreatureEcologyProcessor::IsNearDen(*Creature, Cell);
    State.Hunger = Creature->Hunger < 0.0f ? UMythicCreatureEcologyProcessor::InitialHunger(Identity->EntityId) : Creature->Hunger;
    State.Pressure = FMath::Max(Creature->EcologicalPressure, Creature->HerdThreat);
    State.Aggression = Creature->CurrentAggression;
    if (!Creature->IsDomestic() && Cell != Identity->Cell) {
        State.Aggression = UMythicCreatureEcologyProcessor::ComputeTerritorialAggression(
            Creature->BaseAggression, State.bNearHome, Settings->TerritorialAggressionBoost);
    }
    return State;
}

void UMythicLivingWorldSubsystem::RecordCreaturePredation(AMythicCreatureCharacter &Predator) {
    auto *World = Predator.GetWorld();
    if (!World || !Predator.HasAuthority()) {
        return;
    }
    constexpr float HungerPerMeal = .65f;
    const FMassEntityHandle Entity = Predator.GetCreatureMassHandle();
    if (!Entity.IsSet()) {
        Predator.DirectHunger = FMath::Max(0.0f, ReadCreatureEcology(Predator).Hunger - HungerPerMeal);
        Predator.DirectHungerUpdatedAt = UMythicClockSubsystem::Now(*World);
        return;
    }
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (Mass && Mass->GetEntityManager().IsEntityValid(Entity)) {
        if (auto *Creature = Mass->GetMutableEntityManager().GetFragmentDataPtr<FMythicCreatureFragment>(Entity)) {
            if (Creature->Hunger < 0.0f) {
                const auto *Identity = Mass->GetEntityManager().GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
                Creature->Hunger = Identity ? UMythicCreatureEcologyProcessor::InitialHunger(Identity->EntityId) : 0.0f;
            }
            Creature->Hunger = FMath::Max(0.0f, Creature->Hunger - HungerPerMeal);
        }
    }
}

void UMythicLivingWorldSubsystem::RecordEncounterDamage(AActor &Source, AActor &Victim, float HealthLostFraction, bool bLethal) {
    UWorld *World = Victim.GetWorld();
    if (!World || Source.GetWorld() != World || &Source == &Victim || !Victim.HasAuthority()
        || !IsSystemActive() || HealthLostFraction <= 0.0f) {
        return;
    }
    const FMythicEntityId SourceId = GetEncounterEntityId(Source);
    const FMythicEntityId VictimId = GetEncounterEntityId(Victim);
    if (!SourceId.IsValid() || !VictimId.IsValid() || SourceId == VictimId) {
        return;
    }
    if (RecentEncounterWorld.Get() != World) {
        RecentEncounterWorld = World;
        RecentEncounters.Reset();
    }

    const double Now = UMythicClockSubsystem::Now(*World);
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    const auto AddStrain = [this, Now, &Tuning](const FMythicEntityId &Entity, float Amount) {
        if (FRecentEncounter *Existing = RecentEncounters.Find(Entity)) {
            Existing->Strain = FMath::Min(1.0f, MythicEncounter::DecayStrain(Existing->Strain, Now - Existing->UpdatedAt, Tuning) + Amount);
            Existing->UpdatedAt = Now;
            return;
        }
        if (RecentEncounters.Num() >= MaxRecentEncounters) {
            FMythicEntityId Oldest;
            double OldestTime = TNumericLimits<double>::Max();
            for (const auto &Entry : RecentEncounters) {
                if (Entry.Value.UpdatedAt < OldestTime) {
                    Oldest = Entry.Key;
                    OldestTime = Entry.Value.UpdatedAt;
                }
            }
            RecentEncounters.Remove(Oldest);
        }
        RecentEncounters.Add(Entity, FRecentEncounter{Amount, Now});
    };
    const float DamageShare = FMath::Min(1.0f, HealthLostFraction);
    AddStrain(SourceId, MythicEncounter::AttackerStrain(DamageShare, bLethal, Tuning));
    AddStrain(VictimId, MythicEncounter::VictimStrain(DamageShare, Tuning));

    if (const auto *Animal = Cast<AMythicCreatureCharacter>(&Victim); Animal && Animal->GetCreatureMassHandle().IsSet()) {
        if (auto *Mass = World->GetSubsystem<UMassEntitySubsystem>()) {
            FMassEntityManager &Manager = Mass->GetMutableEntityManager();
            const FMassEntityHandle Entity = Animal->GetCreatureMassHandle();
            if (Manager.IsEntityValid(Entity)) {
                const auto *Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
                auto *Creature = Manager.GetFragmentDataPtr<FMythicCreatureFragment>(Entity);
                if (Identity && Identity->EntityId == VictimId && Creature && Creature->PackId != 0) {
                    Creature->HerdThreat = FMath::Min(1.0f, Creature->HerdThreat + MythicEncounter::HerdThreatFromWound(DamageShare, Tuning));
                }
            }
        }
    }
}

float UMythicLivingWorldSubsystem::ReadRecentEncounterStrain(const AActor &Actor) const {
    const UWorld *World = Actor.GetWorld();
    if (RecentEncounters.IsEmpty() || !World || RecentEncounterWorld.Get() != World || !Actor.HasAuthority()) {
        return 0.0f;
    }
    const FRecentEncounter *Recent = RecentEncounters.Find(GetEncounterEntityId(Actor));
    return Recent ? MythicEncounter::DecayStrain(Recent->Strain, UMythicClockSubsystem::Now(*World) - Recent->UpdatedAt, MythicEncounter::GetTuning()) : 0.0f;
}

TConstArrayView<const FMythicCreatureSpeciesRow *> UMythicLivingWorldSubsystem::FindWildCreatureSpecies(EMythicBiome Biome) const {
    const auto *Rows = WildCreatureSpecies.Find(Biome);
    return Rows ? TConstArrayView<const FMythicCreatureSpeciesRow *>(*Rows) : TConstArrayView<const FMythicCreatureSpeciesRow *>();
}

UClass *UMythicLivingWorldSubsystem::FindCreatureEmbodimentClass(uint8 SpeciesId) const {
    return CreatureEmbodimentClasses.FindRef(SpeciesId).Get();
}

UClass *UMythicLivingWorldSubsystem::FindCreatureEmbodimentClass(FGameplayTag SpeciesTag) const {
    return FindCreatureEmbodimentClass(CreatureSpeciesIds.FindRef(SpeciesTag));
}

void UMythicLivingWorldSubsystem::Deinitialize() {
    UE_LOG(LogMythLivingWorld, Log, TEXT("Living World Subsystem deinitializing..."));

    FWorldDelegates::OnWorldInitializedActors.RemoveAll(this);
    FWorldDelegates::OnWorldBeginTearDown.RemoveAll(this);
    StopSimulation();
    if (CausalFabric) {
        CausalFabric->BindWorld(nullptr);
    }
    SimulationWorld.Reset();
    RecentEncounters.Reset();
    RecentEncounterWorld.Reset();
    ResidentPossessionLoad.Reset();
    CreatureEmbodimentClasses.Reset();
    CreatureSpeciesIds.Reset();
    CreatureSpeciesRows.Reset();
    CreaturePresentationRows.Reset();
    CreatureAggressionMatrix = {};
    WildCreatureSpecies.Reset();
    DomesticCreatureSpecies.Reset();
    LoadedCreatureSpeciesTable = nullptr;
    LoadedCreaturePresentationTable = nullptr;

    CausalFabric = nullptr;
    FactionDB = nullptr;
    TerritoryGrid = nullptr;
    SettlementRegistry = nullptr;
    SocialGraph = nullptr;
    SchemeEngine = nullptr;
    FactionConfig = nullptr;
    TerritoryConfig = nullptr;
    Settings = nullptr;

    if (IsValid(Replicator)) {
        Replicator->Destroy();
    }
    Replicator = nullptr;

    Super::Deinitialize();
}

bool UMythicLivingWorldSubsystem::IsSystemActive() const {
    return CausalFabric != nullptr
        && FactionDB != nullptr
        && TerritoryGrid != nullptr
        && SimThread.IsValid()
        && SimThread->IsRunning();
}

#if WITH_GAMEPLAY_DEBUGGER
static TSharedPtr<FMythicLivingWorldDecisionHistory> FindBodyWatch(UWorld* World, FMassEntityHandle Entity) {
    if (!World || !FMythicLivingWorldDecisionHistory::HasWatches(*World)) return nullptr;
    const auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || !Mass->GetEntityManager().IsEntityValid(Entity)) return nullptr;
    const auto* Identity = Mass->GetEntityManager().GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
    return Identity ? FMythicLivingWorldDecisionHistory::Find(*World, Identity->EntityId) : nullptr;
}
#endif

void UMythicLivingWorldSubsystem::RegisterEmbodiedActor(FMassEntityHandle Entity, AMythicNPCCharacter *Actor) {
    EmbodiedActors.Add(Entity, Actor);
    if (Actor && !Actor->IsA<AMythicCreatureCharacter>()) {
        if (auto* Interest = UWorld::GetSubsystem<UMythicMassHumanoidInterestSubsystem>(Actor->GetWorld())) {
            Interest->RegisterBody(Entity, *Actor);
        }
    }
    if (Actor) {
        UE_VLOG_LOCATION(Actor, LogMythLivingWorld, Log, Actor->GetActorLocation(), 45.f,
                         FColor::Green, TEXT("Embodied Mass entity %s"), *Entity.DebugGetDescription());
    }
#if WITH_GAMEPLAY_DEBUGGER
    if (auto Watch = FindBodyWatch(GetWorld(), Entity)) {
        Watch->Record(TEXT("Body registry"), FString::Printf(TEXT("Registered actor %s"), *GetNameSafe(Actor)));
    }
#endif
}

void UMythicLivingWorldSubsystem::UnregisterEmbodiedActor(FMassEntityHandle Entity) {
    if (auto* Interest = UWorld::GetSubsystem<UMythicMassHumanoidInterestSubsystem>(GetWorld())) {
        Interest->UnregisterBody(Entity);
    }
    if (EmbodiedActors.Remove(Entity) > 0) {
#if WITH_GAMEPLAY_DEBUGGER
        if (auto Watch = FindBodyWatch(GetWorld(), Entity)) Watch->Record(TEXT("Body registry"), TEXT("Unregistered active actor"));
#endif
    }
}

AMythicNPCCharacter *UMythicLivingWorldSubsystem::FindEmbodiedActor(FMassEntityHandle Entity) const {
    if (const TWeakObjectPtr<AMythicNPCCharacter> *Found = EmbodiedActors.Find(Entity)) {
        return Found->Get();
    }
    return nullptr;
}


AMythicNPCCharacter *UMythicLivingWorldSubsystem::AcquireEmbodiedActor(UClass *ActorClass, const FVector &Loc, const FRotator &Rot) {
    if (!ActorClass) {
        return nullptr;
    }
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return nullptr;
    }

    const bool bPoolingOn = Settings && Settings->bEnableEmbodimentPooling && Settings->EmbodimentPoolMaxPerClass > 0;

    if (bPoolingOn) {
        if (TArray<TWeakObjectPtr<AMythicNPCCharacter>> *Bucket = EmbodimentPool.Find(ActorClass)) {
            while (Bucket->Num() > 0) {
                TWeakObjectPtr<AMythicNPCCharacter> Weak = Bucket->Pop(EAllowShrinking::No);
                AMythicNPCCharacter *Reused = Weak.Get();
                if (!IsValid(Reused)) {
                    continue;
                }
                Reused->SetActorLocationAndRotation(Loc, Rot,false, nullptr, ETeleportType::TeleportPhysics);
                Reused->PrepareForEmbodiment();
                return Reused;
            }
        }
    }

    FActorSpawnParameters SpawnInfo;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    SpawnInfo.CustomPreSpawnInitialization = [](AActor *Actor) {
        CastChecked<AMythicNPCCharacter>(Actor)->ConfigureMassEmbodimentSpawn();
    };
    AMythicNPCCharacter *Spawned =
        World->SpawnActor<AMythicNPCCharacter>(ActorClass, Loc, Rot, SpawnInfo);
    if (Spawned) {
        Spawned->PrepareForEmbodiment();
    }
    return Spawned;
}

void UMythicLivingWorldSubsystem::ReleaseEmbodiedActor(FMassEntityHandle Entity, AMythicNPCCharacter *Actor) {
    if (!IsValid(Actor)) {
        UnregisterEmbodiedActor(Entity);
        return;
    }
    UE_VLOG_LOCATION(Actor, LogMythLivingWorld, Log, Actor->GetActorLocation(), 45.f,
                     FColor::Silver, TEXT("Released Mass entity %s"), *Entity.DebugGetDescription());

    const bool bPoolingOn = Settings && Settings->bEnableEmbodimentPooling && Settings->EmbodimentPoolMaxPerClass > 0;
    if (bPoolingOn) {
        int32 PooledCreatures = 0;
        const bool bCreature = Actor->IsA<AMythicCreatureCharacter>();
        if (bCreature) {
            for (auto &Entry : EmbodimentPool) {
                if (Entry.Key && Entry.Key->IsChildOf(AMythicCreatureCharacter::StaticClass())) {
                    Entry.Value.RemoveAllSwap([](const TWeakObjectPtr<AMythicNPCCharacter> &Existing) {
                        return !Existing.IsValid();
                    }, EAllowShrinking::No);
                    PooledCreatures += Entry.Value.Num();
                }
            }
        }
        if (!bCreature || PooledCreatures < Settings->MaxCreatureActors) {
            TArray<TWeakObjectPtr<AMythicNPCCharacter>> &Bucket = EmbodimentPool.FindOrAdd(Actor->GetClass());
            if (Bucket.Num() < Settings->EmbodimentPoolMaxPerClass) {
                Actor->SleepToPool();
                UnregisterEmbodiedActor(Entity);
                Bucket.Add(Actor);
                return;
            }
        }
    }

    Actor->OnReturnedToPool();
    UnregisterEmbodiedActor(Entity);
    Actor->Destroy();
}

void UMythicLivingWorldSubsystem::WarmEmbodimentPool(UClass *ActorClass, int32 Count) {
    if (!ActorClass || Count <= 0 || ActorClass->IsChildOf(AMythicCreatureCharacter::StaticClass())) {
        return;
    }
    if (!Settings || !Settings->bEnableEmbodimentPooling || Settings->EmbodimentPoolMaxPerClass <= 0) {
        return;
    }
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return;
    }

    TArray<TWeakObjectPtr<AMythicNPCCharacter>> &Bucket = EmbodimentPool.FindOrAdd(ActorClass);
    const int32 Target = FMath::Min(Count, Settings->EmbodimentPoolMaxPerClass);

    FActorSpawnParameters SpawnInfo;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    SpawnInfo.CustomPreSpawnInitialization = [](AActor *Actor) {
        CastChecked<AMythicNPCCharacter>(Actor)->ConfigureMassEmbodimentSpawn();
    };

    for (int32 i = Bucket.Num(); i < Target; ++i) {
        AMythicNPCCharacter *Warmed = World->SpawnActor<AMythicNPCCharacter>(ActorClass, FVector::ZeroVector, FRotator::ZeroRotator, SpawnInfo);
        if (!Warmed) {
            break;
        }
        Warmed->SleepToPool();
        Bucket.Add(Warmed);
    }
}

bool UMythicLivingWorldSubsystem::SubmitWorldEvent(FMythicWorldEvent &Event, float *OutWitnessRadius) {
    check(IsInGameThread());
    if (!CausalFabric || !SimulationWorld.IsValid() || !TerritoryGrid || !TerritoryGrid->IsValidCoord(Event.Cell)) {
        return false;
    }
    const FMythicEntityId &Subject = Event.Subject();
    for (const auto *Id : {&Event.PerpEntityId, &Event.VictimEntityId}) {
        if (Id->GetDomain() != EMythicEntityDomain::LivingWorld) {
            continue;
        }
        const auto *Identity = PersistentNPCRegistry->FindIdentityRecord(*Id);
        if (!Identity) {
            return false;
        }
        if (Id == &Subject) {
            Event.bRetainSubject = PersistentNPCRegistry->KeepsHistory(*Identity);
        }
    }
    CausalFabric->Submit(Event, OutWitnessRadius);
    return true;
}

void UMythicLivingWorldSubsystem::RegisterSettlement(AMythicSettlement *Settlement) {
    if (!SettlementRegistry) {
        SettlementRegistry = NewObject<UMythicSettlementRegistry>(this);
    }

    FScopeLock Lock(&SimulationLock);

    const int32 SettlementId = SettlementRegistry->RegisterSettlement(Settlement);
    if (SettlementId == INDEX_NONE || !TerritoryGrid) {
        return;
    }

    const FMythicSettlementData *Data = SettlementRegistry->GetSettlementData(SettlementId);
    if (FactionDB && Data && Data->GoverningFaction.IsValid()) {
        for (const FMythicCellCoord &Cell : Data->RasterizedCells) {
            TerritoryGrid->SetCellInfluence(Cell, Data->GoverningFaction, 1.0f);
        }

        FMythicFactionData *FactionData = FactionDB->GetFactionMutable(Data->GoverningFaction);
        if (FactionData) {
            FactionData->ControlledCellCount += Data->RasterizedCells.Num();
        }

        FactionDB->CommitWrites();

        UE_LOG(LogMythLivingWorld, Log, TEXT("Settlement '%s' seeded %d cells for faction %d."),
               *Data->DisplayName.ToString(), Data->RasterizedCells.Num(), Data->GoverningFaction.Index);
    }

    // A capital anchors the danger map whether or not it has a governor, so every registration publishes.
    TerritoryGrid->CommitWrites();
}

void UMythicLivingWorldSubsystem::TransferSettlement(int32 SettlementId, FMythicFactionId NewFaction) {
    if (!SettlementRegistry || !TerritoryGrid || !FactionDB) {
        return;
    }

    FScopeLock Lock(&SimulationLock);
    SettlementRegistry->TransferSettlement(SettlementId, NewFaction, TerritoryGrid, FactionDB, CausalFabric);
}

void UMythicLivingWorldSubsystem::ReportLeaderCandidate(
    FMythicFactionId FactionId, const FMythicEntityId &EntityId, float Score) {
    if (!FactionDB || !PersistentNPCRegistry
        || !PersistentNPCRegistry->ContainsEntityIdentity(EntityId)) {
        UE_LOG(LogMythLivingWorld, Warning,
               TEXT("Rejected faction leadership candidate without a registered LivingWorld identity."));
        return;
    }
    FScopeLock Lock(&SimulationLock);
    FactionDB->ReportLeaderCandidate(FactionId, EntityId, Score);
}

void UMythicLivingWorldSubsystem::ReportNpcDeath(FMythicFactionId FactionId, FGameplayTag RoleTag) {
    if (!FactionDB || !Settings || !FactionId.IsValid()) {
        return;
    }

    const int32 PopLoss = FMath::Max(0, Settings->KillPopulationLoss);
    const bool bArmed = RoleTag == TAG_NPC_ROLE_SOLDIER || RoleTag == TAG_NPC_ROLE_GUARD;
    const float ArmsLoss = FMath::Max(0.0f, Settings->KillMilitaryArmsLoss);

    FScopeLock Lock(&SimulationLock);
    FMythicFactionData *F = FactionDB->GetFactionMutable(FactionId);
    if (!F) {
        return;
    }

    F->Population = FMath::Max(0, F->Population - PopLoss);

    if (bArmed && ArmsLoss > 0.0f) {
        F->Reserves.Arms = FMath::Max(0.0f, F->Reserves.Arms - ArmsLoss);
    }

    FactionDB->CommitWrites();
}

void UMythicLivingWorldSubsystem::EnqueuePlayerResourceDelta(FMythicFactionId FactionId, EMythicResourceType Axis, float Delta) {
    check(IsInGameThread());
    if (SimulationWorld.IsValid() && PlayerResourceDeltas && FactionDB && FactionDB->HasEconomy(FactionId)) {
        PlayerResourceDeltas->Enqueue(FactionId, Axis, Delta);
    }
}

void UMythicLivingWorldSubsystem::HandlePermanentEntityDeath(
    const FMythicEntityId &EntityId, double WorldTime) {
    if (!SettlementRegistry && !FactionDB) {
        return;
    }
    FScopeLock Lock(&SimulationLock);
    if (SettlementRegistry) {
        SettlementRegistry->HandleNPCDeath(EntityId, WorldTime);
    }
    if (FactionDB) {
        if (FactionDB->HandlePermanentEntityDeath(EntityId)) {
            FactionDB->CommitWrites();
        }
    }
}

EMythicEntityRetirementResult
UMythicLivingWorldSubsystem::TryRetireEntityIdentity(
    const FMythicEntityId &EntityId) {
    check(IsInGameThread());
    if (!PersistentNPCRegistry
        || !PersistentNPCRegistry->ContainsEntityIdentity(EntityId)) {
        UE_LOG(LogMythLivingWorld, Error,
               TEXT("Rejected retirement for an invalid or unregistered canonical entity."));
        return EMythicEntityRetirementResult::RejectedInvalid;
    }

    if (PersistentNPCRegistry->IsPermaDead(EntityId)) {
        return EMythicEntityRetirementResult::Tombstoned;
    }

    if (PersistentNPCRegistry->FindResident(EntityId) || (DesignerSpawnerRegistry && DesignerSpawnerRegistry->Owns(EntityId))
        || PersistentNPCRegistry->FindIdentityRecord(EntityId)->Provenance == EMythicEntityIdentityProvenance::AuthoredNPC) {
        return EMythicEntityRetirementResult::RetainedByDurableReference;
    }

    // World subsystems and player components mutate on the game thread, so these checks remain stable for the rest
    // of this transaction. The simulation-owned references are checked while its lock is held below.
    if (UWorld *World = GetWorld()) {
        if (const UMythicPartySubsystem *Party =
                World->GetSubsystem<UMythicPartySubsystem>();
            Party && Party->ReferencesEntityIdentity(EntityId)) {
            return EMythicEntityRetirementResult::RetainedByDurableReference;
        }

        for (FConstPlayerControllerIterator It =
                 World->GetPlayerControllerIterator();
             It; ++It) {
            const APlayerController *Controller = It->Get();
            const AMythicPlayerState *PlayerState = Controller
                ? Controller->GetPlayerState<AMythicPlayerState>()
                : nullptr;
            const UMythicEntityViewerKnowledgeComponent *Knowledge =
                PlayerState
                    ? PlayerState->GetEntityViewerKnowledgeComponent()
                    : nullptr;
            if (Knowledge && Knowledge->HasLearnedDossierForEntity(EntityId)) {
                return EMythicEntityRetirementResult::RetainedByDurableReference;
            }
        }
    }

    FScopeLock Lock(&SimulationLock);
    if (PersistentNPCRegistry->IsRetainedByLearnedDossier(EntityId)
        || (FactionDB && FactionDB->ReferencesEntityIdentity(EntityId))
        || (SettlementRegistry
            && SettlementRegistry->ReferencesEntityIdentity(EntityId))) {
        return EMythicEntityRetirementResult::RetainedByDurableReference;
    }

    return PersistentNPCRegistry->ReleaseUnreferencedEntityIdentity(EntityId)
               ? EMythicEntityRetirementResult::Retired
               : EMythicEntityRetirementResult::RejectedInvalid;
}

void UMythicLivingWorldSubsystem::PreloadResidentPossessions() {
    TArray<FSoftObjectPath> Assets;
    for (const FMythicResidentPossessionRule &Rule : GetDefault<UMythicDeveloperSettings>()->ResidentPossessions) {
        if (!Rule.Item.IsNull()) {
            Assets.AddUnique(Rule.Item.ToSoftObjectPath());
        }
    }
    if (PersistentNPCRegistry) {
        PersistentNPCRegistry->AppendResidentItemAssets(Assets);
    }
    if (Assets.IsEmpty()) {
        return;
    }

    ResidentPossessionLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(
        Assets, FStreamableDelegate::CreateWeakLambda(this, [this, Assets] {
            UMythicItemFactorySubsystem *Factory = GetGameInstance()->GetSubsystem<UMythicItemFactorySubsystem>();
            if (!Factory) {
                return;
            }
            for (const FSoftObjectPath &Path : Assets) {
                if (UItemDefinition *Definition = Cast<UItemDefinition>(Path.ResolveObject())) {
                    Factory->RequestItemDefinitionReadyAsync(Definition, FOnMythicItemDefinitionReady());
                } else {
                    UE_LOG(LogMythLivingWorld, Warning, TEXT("Resident item definition could not load: %s"), *Path.ToString());
                }
            }
        }));
}

bool UMythicLivingWorldSubsystem::RegisterResident(const FMythicEntityId &EntityId, FMythicResidentRecord Resident) {
    const FMythicPersistentEntityIdentityRecord *Identity = PersistentNPCRegistry
        ? PersistentNPCRegistry->FindIdentityRecord(EntityId) : nullptr;
    if (!Identity) {
        return false;
    }

    RollNpcPossessions(Identity->NameSeed, Resident);
    return PersistentNPCRegistry->AddResident(EntityId, Resident);
}

const FMythicResidentRecord *UMythicLivingWorldSubsystem::ResolveTemporaryPedInventory(
    const FMythicEntityId &EntityId, FGameplayTag Role) {
    const auto *Identity = PersistentNPCRegistry ? PersistentNPCRegistry->FindIdentityRecord(EntityId) : nullptr;
    if (!Identity || Identity->Provenance != EMythicEntityIdentityProvenance::Runtime
        || !Role.IsValid() || PersistentNPCRegistry->IsPermaDead(EntityId)) {
        return nullptr;
    }
    if (const auto *Inventory = PersistentNPCRegistry->FindNpcInventory(EntityId)) {
        return Inventory;
    }
    FMythicResidentRecord Inventory;
    Inventory.RoleTag = Role;
    RollNpcPossessions(Identity->NameSeed, Inventory);
    return &PersistentNPCRegistry->TemporaryNpcInventories.Add(EntityId, MoveTemp(Inventory));
}

bool UMythicLivingWorldSubsystem::TransferNpcPossessionsToCorpse(
    const FMythicEntityId &EntityId, UMythicInventoryComponent &Inventory) {
    const FMythicResidentRecord *Resident = PersistentNPCRegistry
        ? PersistentNPCRegistry->FindNpcInventory(EntityId) : nullptr;
    AActor *Owner = Inventory.GetOwner();
    if (!Resident || Resident->bPossessionsClaimed || Resident->Possessions.IsEmpty() || !Resident->InventorySnapshot.IsEmpty()
        || !PersistentNPCRegistry->IsPermaDead(EntityId) || !Owner || !Owner->HasAuthority()) {
        return false;
    }

    UMythicItemFactorySubsystem *Factory = GetGameInstance()->GetSubsystem<UMythicItemFactorySubsystem>();
    AGameStateBase *State = Owner->GetWorld() ? Owner->GetWorld()->GetGameState() : nullptr;
    if (!Factory || !State) {
        return false;
    }

    TArray<UMythicItemInstance *, TInlineAllocator<8>> Staged;
    for (int32 Index = 0; Index < Resident->Possessions.Num(); ++Index) {
        const FMythicResidentPossession &Possession = Resident->Possessions[Index];
        FMythicCreateItemRequest Request;
        Request.ItemDefinition = Cast<UItemDefinition>(Possession.Definition.ResolveObject());
        Request.Quantity = Possession.Quantity;
        Request.OwningActor = State;
        Request.ServerSeed = HashCombine(GetTypeHash(EntityId), GetTypeHash(Index));
        const FMythicCreateItemResult Result = Factory->CreateItemReady(Request);
        if (!Result.IsSuccess()) {
            UE_LOG(LogMythLivingWorld, Warning, TEXT("Resident possessions unavailable for %s: %s"),
                   *EntityId.ToDebugString(), *Result.DiagnosticCode.ToString());
            break;
        }
        Staged.Add(Result.Item);
    }

    if (Staged.Num() == Resident->Possessions.Num() && Inventory.TryInsertItemsIntoEmptyCarriedSlots(Staged)) {
        const bool bClaimed = PersistentNPCRegistry->MarkResidentPossessionsClaimed(EntityId);
        ensure(bClaimed);
        return bClaimed;
    }
    for (UMythicItemInstance *Item : Staged) {
        Item->Destroy();
    }
    return false;
}

EMythicEntityRetirementResult
UMythicLivingWorldSubsystem::HandleUnrestorableLogicalEntity(
    const FMythicEntityId &EntityId) {
    check(IsInGameThread());
    if (!PersistentNPCRegistry
        || !PersistentNPCRegistry->ContainsEntityIdentity(EntityId)) {
        return EMythicEntityRetirementResult::RejectedInvalid;
    }

    {
        FScopeLock Lock(&SimulationLock);
        if (FactionDB && FactionDB->ClearLeaderReference(EntityId)) {
            FactionDB->CommitWrites();
        }
        if (SettlementRegistry) {
            SettlementRegistry->ClearUnrestorableShopOwner(EntityId);
        }
    }
    return TryRetireEntityIdentity(EntityId);
}

bool UMythicLivingWorldSubsystem::CopySettlementAtCell(const FMythicCellCoord &Cell, FMythicSettlementData &Out) {
    if (!SettlementRegistry) {
        return false;
    }
    FScopeLock Lock(&SimulationLock);
    if (const FMythicSettlementData *Found = SettlementRegistry->GetSettlementAtCell(Cell)) {
        Out = *Found;
        return true;
    }
    return false;
}

bool UMythicLivingWorldSubsystem::IsSettlementCell(const FMythicCellCoord &Cell) {
    if (!SettlementRegistry) {
        return false;
    }
    FScopeLock Lock(&SimulationLock);
    return SettlementRegistry->GetSettlementAtCell(Cell) != nullptr;
}

bool UMythicLivingWorldSubsystem::FindResidentScheduleStep(FMythicCellCoord From, const FMythicResidentRecord& Resident,
    bool bWork, bool bSocial, FMythicCellCoord& Out) {
    FMythicCellCoord Destination = bWork ? Resident.WorkCell : Resident.HomeCell;
    if (!SettlementRegistry || !TerritoryGrid || !TerritoryGrid->IsValidCoord(From) || !TerritoryGrid->IsValidCoord(Destination)) {
        return false;
    }
    FScopeLock Lock(&SimulationLock);
    const auto* Settlement = SettlementRegistry->GetSettlementAtCell(Resident.HomeCell);
    if (bSocial) {
        if (!Settlement) {
            return false;
        }
        Destination = Settlement->CenterCell;
    }
    if (From == Destination) {
        return false;
    }
    const auto Next = UMythicTravelerSpawnerProcessor::StepToward(From, Destination);
    if (!Settlement) {
        // Both endpoints of a resident's one-cell commute were verified when the roster was authored.
        if ((From != Resident.HomeCell && From != Resident.WorkCell) || Next != Destination
            || SettlementRegistry->GetSettlementAtCell(From) || SettlementRegistry->GetSettlementAtCell(Next)) {
            return false;
        }
        Out = Next;
        return true;
    }
    if (SettlementRegistry->GetSettlementAtCell(From) != Settlement || SettlementRegistry->GetSettlementAtCell(Destination) != Settlement) {
        return false;
    }
    for (const auto Candidate : {Next, FMythicCellCoord(Next.X, From.Y), FMythicCellCoord(From.X, Next.Y)}) {
        if (Candidate != From && SettlementRegistry->GetSettlementAtCell(Candidate) == Settlement) {
            Out = Candidate;
            return true;
        }
    }
    return false;
}

bool UMythicLivingWorldSubsystem::CopySettlementById(int32 SettlementId, FMythicSettlementData &Out) {
    if (!SettlementRegistry) {
        return false;
    }
    FScopeLock Lock(&SimulationLock);
    if (const FMythicSettlementData *Found = SettlementRegistry->GetSettlementData(SettlementId)) {
        Out = *Found;
        return true;
    }
    return false;
}

void UMythicLivingWorldSubsystem::CopyAllSettlementIds(TArray<int32> &OutIds) {
    OutIds.Reset();
    if (!SettlementRegistry) {
        return;
    }
    FScopeLock Lock(&SimulationLock);
    SettlementRegistry->GetAllSettlementIds(OutIds);
}

void UMythicLivingWorldSubsystem::CopyLivestockAnchors(TArray<FMythicSpawnPoint> &OutAnchors) {
    OutAnchors.Reset();
    if (!SettlementRegistry) {
        return;
    }
    FScopeLock Lock(&SimulationLock);
    TArray<int32> Ids;
    SettlementRegistry->GetAllSettlementIds(Ids);
    Ids.Sort();
    for (int32 Id : Ids) {
        const FMythicSettlementData *Settlement = SettlementRegistry->GetSettlementData(Id);
        if (!Settlement || Settlement->bIsHostileCamp) {
            continue;
        }
        for (const FMythicSpawnPoint &Anchor : Settlement->SpawnPoints) {
            if (Anchor.Purpose == EMythicSpawnPointPurpose::Livestock) {
                OutAnchors.Add(Anchor);
            }
        }
    }
}

int32 UMythicLivingWorldSubsystem::GetSettlementCountSafe() {
    if (!SettlementRegistry) {
        return 0;
    }
    FScopeLock Lock(&SimulationLock);
    return SettlementRegistry->GetSettlementCount();
}

AMythicSettlement *UMythicLivingWorldSubsystem::GetSettlementActorSafe(int32 SettlementId) {
    if (!SettlementRegistry) {
        return nullptr;
    }
    FScopeLock Lock(&SimulationLock);
    return SettlementRegistry->GetSettlementActor(SettlementId);
}

bool UMythicLivingWorldSubsystem::CopySimDiagnostics(uint64 &OutTickCount, float &OutTickIntervalSeconds, bool &OutRunning) {
    OutTickCount = 0;
    OutTickIntervalSeconds = 0.0f;
    OutRunning = false;
    if (!SimThread.IsValid()) {
        return false;
    }
    FScopeLock Lock(&SimulationLock);
    OutTickCount = SimThread->GetTickCount();
    OutTickIntervalSeconds = SimThread->GetTickIntervalSeconds();
    OutRunning = SimThread->IsRunning();
    return true;
}

bool UMythicLivingWorldSubsystem::LoadSettings() {
    const UMythicDeveloperSettings *DevSettings = GetDefault<UMythicDeveloperSettings>();
    if (!DevSettings || DevSettings->LivingWorldSettings.IsNull()) {
        UE_LOG(LogMythLivingWorld, Error,
               TEXT("Living World Settings not configured. Assign a UMythicLivingWorldSettings asset in Project Settings > Game > Mythic > Living World."));
        return false;
    }

    Settings = DevSettings->LivingWorldSettings.LoadSynchronous();

    if (!Settings) {
        UE_LOG(LogMythLivingWorld, Error,
               TEXT("Failed to load Living World Settings asset '%s'. Verify the asset exists and is valid."),
               *DevSettings->LivingWorldSettings.ToString());
        return false;
    }

    if (!FMath::IsFinite(Settings->SimTickIntervalSeconds) || Settings->SimTickIntervalSeconds <= 0.0f) {
        UE_LOG(LogMythLivingWorld, Error, TEXT("Living World needs a positive simulation tick interval."));
        return false;
    }
    return true;
}

void UMythicLivingWorldSubsystem::InitializeSharedData() {
    check(Settings);

    CausalFabric = NewObject<UMythicCausalFabric>(this);
    CausalFabric->Initialize(Settings->FabricCapacity);

    FactionConfig = Settings->FactionSettings.LoadSynchronous();
    if (FactionConfig) {
        FactionDB = NewObject<UMythicFactionDatabase>(this);
        FactionDB->Initialize(FactionConfig);
    }
    else {
        UE_LOG(LogMythLivingWorld, Error, TEXT("Faction Database Settings not loaded. Factions will not function."));
    }

    TerritoryConfig = Settings->TerritorySettings.LoadSynchronous();
    if (TerritoryConfig) {
        TerritoryGrid = NewObject<UMythicTerritoryGrid>(this);
        TerritoryGrid->Initialize(TerritoryConfig);
    }
    else {
        UE_LOG(LogMythLivingWorld, Error, TEXT("Territory Grid Settings not loaded. Territory system will not function."));
    }

    SettlementRegistry = NewObject<UMythicSettlementRegistry>(this);

    PersistentNPCRegistry = NewObject<UMythicPersistentNPCRegistry>(this);

    DesignerSpawnerRegistry = NewObject<UMythicDesignerSpawnerRegistry>(this);

    SocialGraph = NewObject<UMythicSocialGraph>(this);
    const auto *Knowledge = GetDefault<UMythicKnowledgeSettings>();
    SocialGraph->Initialize(Knowledge->SocialMaxEdgesPerEntity, Knowledge->SocialPruneStrengthThreshold, Knowledge->SocialEdgeDecayRate);

    SchemeEngine = NewObject<UMythicSchemeEngine>(this);
    SchemeEngine->Initialize(FactionDB, CausalFabric, TerritoryGrid, Settings);
}

bool UMythicLivingWorldSubsystem::RequestWeather(FGameplayTag Tag, bool bInstant) {
    check(IsInGameThread());
    const int32 Target = WeatherCatalog.FindTag(Tag);
    if (!SimulationWorld.IsValid() || !WeatherSimulation || Target == INDEX_NONE) {
        return false;
    }
    WeatherSimulation->Request(Target, bInstant);
    return true;
}

void UMythicLivingWorldSubsystem::SetWeatherPaused(bool bPaused) {
    check(IsInGameThread());
    if (SimulationWorld.IsValid() && WeatherSimulation) {
        WeatherSimulation->SetPaused(bPaused);
    }
}

void UMythicLivingWorldSubsystem::SetWindTarget(const FLinearColor &Position) {
    check(IsInGameThread());
    if (SimulationWorld.IsValid() && WeatherSimulation && FMythicWindTarget::IsFinite(Position)) {
        WeatherSimulation->SetWind(Position);
    }
}

void UMythicLivingWorldSubsystem::ApplyWeather(const FMythicWeatherProjection &State) {
    check(IsInGameThread());
    if (!WeatherCatalog.GetAsset(State.Current)) {
        return;
    }
    WeatherProjection = State;
    const auto &Front = WeatherCatalog.GetEntry(State.Current);
    Weather = {Front.Tag, Front.bImpairsPerception};
    OnWeatherChanged.Broadcast();
}

bool UMythicLivingWorldSubsystem::AdoptWeather() {
    FMythicWeatherProjection State;
    if (!WeatherSimulation || !WeatherSimulation->Read(State)) {
        return false;
    }
    ApplyWeather(State);
    if (IsValid(Replicator)) {
        Replicator->PublishWeather(State);
    }
    return true;
}

void UMythicLivingWorldSubsystem::StartSimulation(double FirstTick) {
    if (!PlayerResourceDeltas) {
        PlayerResourceDeltas = MakeUnique<FMythicPlayerResourceDeltas>();
    }
    SimThread = MakeUnique<FMythicWorldSimThread>();
    SimThread->Setup(CausalFabric, FactionDB, TerritoryGrid, SettlementRegistry, Settings, Settings->SimTickIntervalSeconds, &SimulationLock, SchemeEngine,
                     PlayerResourceDeltas.Get(), WeatherSimulation.Get());
    SimThread->OnWorldSimCommitted.AddUObject(this, &ThisClass::OnSimCommitted, SimulationRun);
    SimThread->StartThread(FirstTick);
    CausalFabric->OnPausedFrame.BindRaw(SimThread.Get(), &FMythicWorldSimThread::WakeForRecords);
    auto *Clock = SimulationWorld->GetSubsystem<UMythicClockSubsystem>();
    SimulationDeadline = Clock->ScheduleAt(FirstTick, FSimpleDelegate::CreateUObject(this, &ThisClass::WakeSimulation, FirstTick));
}

void UMythicLivingWorldSubsystem::WakeSimulation(double Due) {
    if (!SimulationWorld.IsValid() || !SimThread || !SimThread->IsRunning()) {
        return;
    }
    SimThread->Wake();
    // Scheduling from the current time would lose ticks after a hitch.
    const double Next = Due + SimThread->GetTickIntervalSeconds();
    auto *Clock = SimulationWorld->GetSubsystem<UMythicClockSubsystem>();
    SimulationDeadline = Clock->ScheduleAt(Next, FSimpleDelegate::CreateUObject(this, &ThisClass::WakeSimulation, Next));
}

void UMythicLivingWorldSubsystem::OnSimCommitted(uint64 Run) {
    AsyncTask(ENamedThreads::GameThread, [WeakThis = TWeakObjectPtr<UMythicLivingWorldSubsystem>(this), Run]() {
        UMythicLivingWorldSubsystem *Subsystem = WeakThis.Get();
        if (!Subsystem || Subsystem->SimulationRun != Run || !Subsystem->SimulationWorld.IsValid()) {
            return;
        }
        Subsystem->AdoptWeather();
        Subsystem->ApplySettlementSanitationPressure();
        if (IsValid(Subsystem->Replicator)) {
            Subsystem->Replicator->SyncProxies(Subsystem);
        }
        Subsystem->OnWorldSimCommitted.Broadcast();
    });
}

void UMythicLivingWorldSubsystem::ApplySettlementSanitationPressure() {
    const UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    const UMythicCorpseHazardSubsystem *Hazard = World->GetSubsystem<UMythicCorpseHazardSubsystem>();
    if (!Hazard || !TerritoryGrid) {
        return;
    }
    if (Hazard->GetRegisteredCorpseCount() <= 0) {
        return;
    }

    TArray<int32> SettlementIds;
    CopyAllSettlementIds(SettlementIds);
    for (const int32 Id : SettlementIds) {
        FMythicSettlementData Data;
        if (!CopySettlementById(Id, Data) || !Data.GoverningFaction.IsValid()) {
            continue;
        }
        const float Penalty = Hazard->GetSanitationPenaltyForLocation(TerritoryGrid->CellToWorld(Data.CenterCell));
        if (Penalty <= 0.0f) {
            continue;
        }
        EnqueuePlayerResourceDelta(Data.GoverningFaction, EMythicResourceType::Food, -Penalty);
    }
}

double UMythicLivingWorldSubsystem::StopSimulation() {
    ++SimulationRun;
    if (SimulationDeadline) {
        if (UWorld *World = SimulationWorld.Get()) {
            if (auto *Clock = World->GetSubsystem<UMythicClockSubsystem>()) {
                Clock->Cancel(SimulationDeadline);
            }
        }
        SimulationDeadline = 0;
    }
    if (!SimThread) {
        return 0.0;
    }
    CausalFabric->OnPausedFrame.Unbind();
    SimThread->StopThread();
    const double NextTick = SimThread->GetNextTickTime();
    SimThread.Reset();
    return NextTick;
}

void UMythicLivingWorldSubsystem::RegisterClientReplicator(AMythicLivingWorldReplicator *InReplicator) {
    Replicator = InReplicator;
    OnLivingWorldProxiesChanged.Broadcast();
}

const FMythicFactionProxyItem *UMythicLivingWorldSubsystem::GetFactionProxy(FMythicFactionId FactionId) const {
    return Replicator ? Replicator->GetFactionProxy(FactionId) : nullptr;
}

bool UMythicLivingWorldSubsystem::GetTerritoryProxy(FMythicCellCoord Cell, FMythicTerritoryProxyItem &OutProxy) const {
    return Replicator ? Replicator->GetTerritoryProxy(Cell, OutProxy) : false;
}

const TArray<FMythicFactionProxyItem> &UMythicLivingWorldSubsystem::GetAllFactionProxies() const {
    static const TArray<FMythicFactionProxyItem> Empty;
    return Replicator ? Replicator->GetAllFactionProxies() : Empty;
}

const TArray<FMythicEncounterProxyItem> &UMythicLivingWorldSubsystem::GetAllEncounterProxies() const {
    static const TArray<FMythicEncounterProxyItem> Empty;
    return Replicator ? Replicator->GetAllEncounterProxies() : Empty;
}

const TArray<FMythicTerritoryProxyItem> &UMythicLivingWorldSubsystem::GetAllTerritoryProxies() const {
    static const TArray<FMythicTerritoryProxyItem> Empty;
    return Replicator ? Replicator->GetAllTerritoryProxies() : Empty;
}

const TArray<FMythicSettlementProxyItem> &UMythicLivingWorldSubsystem::GetAllSettlementProxies() const {
    static const TArray<FMythicSettlementProxyItem> Empty;
    return Replicator ? Replicator->GetAllSettlementProxies() : Empty;
}


bool UMythicLivingWorldSubsystem::K2_GetFactionProxy(FMythicFactionId FactionId, FMythicFactionProxyItem &OutProxy) const {
    if (const FMythicFactionProxyItem *Proxy = GetFactionProxy(FactionId)) {
        OutProxy = *Proxy;
        return true;
    }
    return false;
}

TArray<FMythicFactionProxyItem> UMythicLivingWorldSubsystem::K2_GetAllFactionProxies() const {
    return GetAllFactionProxies();
}

bool UMythicLivingWorldSubsystem::K2_GetTerritoryProxy(FMythicCellCoord Cell, FMythicTerritoryProxyItem &OutProxy) const {
    return GetTerritoryProxy(Cell, OutProxy);
}

TArray<FMythicEncounterProxyItem> UMythicLivingWorldSubsystem::K2_GetAllEncounterProxies() const {
    return GetAllEncounterProxies();
}

void UMythicLivingWorldSubsystem::SeedTerritoryFromSettlements() {
    if (!SettlementRegistry || !TerritoryGrid || !FactionDB) {
        UE_LOG(LogMythLivingWorld, Warning, TEXT("Cannot seed territory: missing registry, grid, or faction DB."));
        return;
    }

    {
        FScopeLock Lock(&SimulationLock);
        SettlementRegistry->SeedTerritoryFromSettlements(TerritoryGrid, FactionDB);

        TerritoryGrid->CommitWrites();
        FactionDB->CommitWrites();
    }

    UE_LOG(LogMythLivingWorld, Log, TEXT("Territory seeding complete."));
}

void UMythicLivingWorldSubsystem::BeginEntityIdentityRestoreBarrier() {
    check(IsInGameThread());
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return;
    }

    // Recognition is embodiment-scoped and must be revoked before any canonical mapping changes underneath it.
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator();
         It; ++It) {
        APlayerController *Controller = It->Get();
        AMythicPlayerState *PlayerState = Controller
            ? Controller->GetPlayerState<AMythicPlayerState>()
            : nullptr;
        if (UMythicEntityViewerKnowledgeComponent *Knowledge = PlayerState
                ? PlayerState->GetEntityViewerKnowledgeComponent()
                : nullptr) {
            Knowledge->AuthorityClearRecognitionBindings();
        }
    }

    for (TActorIterator<AMythicDesignerSpawner> It(World); It; ++It) {
        It->BeginLivingWorldRestore();
    }
    if (UMythicNPCManager *NPCManager =
            GetGameInstance()->GetSubsystem<UMythicNPCManager>()) {
        NPCManager->ResetForLivingWorldRestore();
    }

    TArray<TPair<FMassEntityHandle, TWeakObjectPtr<AMythicNPCCharacter>>>
        EmbodiedSnapshot;
    EmbodiedSnapshot.Reserve(EmbodiedActors.Num());
    for (const TPair<FMassEntityHandle,
                     TWeakObjectPtr<AMythicNPCCharacter>> &Pair :
         EmbodiedActors) {
        EmbodiedSnapshot.Add(Pair);
    }
    for (const TPair<FMassEntityHandle,
                     TWeakObjectPtr<AMythicNPCCharacter>> &Pair :
         EmbodiedSnapshot) {
        ReleaseEmbodiedActor(Pair.Key, Pair.Value.Get());
    }
    EmbodiedActors.Reset();

    if (UMythicEntityPresentationRegistry *PresentationRegistry =
            World->GetSubsystem<UMythicEntityPresentationRegistry>()) {
        TArray<UMythicEntityPresentationComponent *> Presentations;
        PresentationRegistry->GetRegisteredComponents(Presentations);
        for (UMythicEntityPresentationComponent *Presentation : Presentations) {
            if (Presentation
                && Presentation->GetAuthorityEntityId().GetDomain()
                       == EMythicEntityDomain::LivingWorld) {
                Presentation->AuthorityDeactivateEmbodiment();
            }
        }
        PresentationRegistry->ResetAuthorityDomain(
            EMythicEntityDomain::LivingWorld);
    }

    if (UMassEntitySubsystem *MassSubsystem =
            World->GetSubsystem<UMassEntitySubsystem>()) {
        FMassEntityManager &EntityManager =
            MassSubsystem->GetMutableEntityManager();
        TSharedPtr<FMassEntityManager> EntityManagerView(
            &EntityManager, [](FMassEntityManager *) {});
        FMassEntityQuery IdentityQuery(EntityManagerView);
        IdentityQuery.AddRequirement<FMythicIdentityFragment>(
            EMassFragmentAccess::ReadOnly);

        TArray<FMassEntityHandle> OldLogicalEntities;
        FMassExecutionContext Context(EntityManager);
        IdentityQuery.ForEachEntityChunk(
            Context, [&OldLogicalEntities](FMassExecutionContext &Chunk) {
                const TConstArrayView<FMythicIdentityFragment> Identities =
                    Chunk.GetFragmentView<FMythicIdentityFragment>();
                for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index) {
                    if (Identities[Index].EntityId.GetDomain()
                        == EMythicEntityDomain::LivingWorld) {
                        OldLogicalEntities.Add(Chunk.GetEntity(Index));
                    }
                }
            });
        for (const FMassEntityHandle Entity : OldLogicalEntities) {
            if (EntityManager.IsEntityValid(Entity)) {
                EntityManager.DestroyEntity(Entity);
            }
        }
    }

    if (SocialGraph) {
        SocialGraph->ResetForLivingWorldRestore();
    }
    if (UMythicEncounterDirector *EncounterDirector =
            World->GetSubsystem<UMythicEncounterDirector>()) {
        EncounterDirector->ResetForLivingWorldRestore();
    }
}

bool UMythicLivingWorldSubsystem::CompleteEntityIdentityRestoreBarrier() {
    check(IsInGameThread());
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return true;
    }
    if (DesignerSpawnerRegistry && PersistentNPCRegistry) {
        TArray<FName> Spawners;
        DesignerSpawnerRegistry->GetAllDesignerIds(Spawners);
        for (FName Spawner : Spawners) {
            const auto* State = DesignerSpawnerRegistry->Find(Spawner);
            for (int32 i = State->Alive.Num() - 1; i >= 0; --i) {
                const auto Id = State->Alive[i].EntityId;
                const auto* Identity = PersistentNPCRegistry->FindIdentityRecord(Id);
                if (!Identity || Identity->Provenance != EMythicEntityIdentityProvenance::DesignerSpawner) return false;
                if (PersistentNPCRegistry->IsPermaDead(Id)) DesignerSpawnerRegistry->RemoveLive(Spawner, Id);
            }
        }
    }

    // Character persistence may have restored dossiers before the LivingWorld blob. Reassert sticky ownership now
    // that the replacement identity registry is installed.
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator();
         It; ++It) {
        APlayerController *Controller = It->Get();
        AMythicPlayerState *PlayerState = Controller
            ? Controller->GetPlayerState<AMythicPlayerState>()
            : nullptr;
        const UMythicEntityViewerKnowledgeComponent *Knowledge = PlayerState
            ? PlayerState->GetEntityViewerKnowledgeComponent()
            : nullptr;
        if (!Knowledge) {
            continue;
        }
        for (const FMythicEntityLearnedDossier &Dossier :
             Knowledge->GetLearnedDossiersForSave()) {
            if (Dossier.EntityId.GetDomain()
                    == EMythicEntityDomain::LivingWorld
                && (!PersistentNPCRegistry
                    || !PersistentNPCRegistry->MarkRetainedByLearnedDossier(
                        Dossier.EntityId))) {
                UE_LOG(LogMythLivingWorld, Error,
                       TEXT("LivingWorld restore rejected a learned dossier whose canonical entity is absent from the matching world snapshot."));
                return false;
            }
        }
    }

    // Keep offices and shops attached to people with a saved reconstruction source.
    TSet<FMythicEntityId> RestorableLogicalIdentities;
    const UMythicPartySubsystem *Party =
        World->GetSubsystem<UMythicPartySubsystem>();
    if (PersistentNPCRegistry) {
        RestorableLogicalIdentities.Reserve(
            PersistentNPCRegistry->GetIdentityCount());
        for (const FMythicPersistentEntityIdentityRecord &Record :
             PersistentNPCRegistry->GetIdentityRecords()) {
            if (PersistentNPCRegistry->FindResident(Record.EntityId) || (DesignerSpawnerRegistry && DesignerSpawnerRegistry->Owns(Record.EntityId))
                || Record.Provenance == EMythicEntityIdentityProvenance::AuthoredNPC
                || (Party && Party->ReferencesEntityIdentity(Record.EntityId))) {
                RestorableLogicalIdentities.Add(Record.EntityId);
            }
        }
    }
    if (FactionDB) {
        FScopeLock Lock(&SimulationLock);
        FactionDB->ClearUnrestorableLeaderReferences(
            RestorableLogicalIdentities);
        if (SettlementRegistry) {
            SettlementRegistry->ClearUnrestorableShopOwners(
                RestorableLogicalIdentities);
        }
        FactionDB->CommitWrites();
    }
    else if (SettlementRegistry) {
        FScopeLock Lock(&SimulationLock);
        SettlementRegistry->ClearUnrestorableShopOwners(
            RestorableLogicalIdentities);
    }

    // Logical Mass state is intentionally rebuilt, so discard loaded ambient records that have no durable owner.
    // Tombstones, restorable parties, shop owners, and learned dossiers remain registered.
    if (PersistentNPCRegistry) {
        TArray<FMythicEntityId> LoadedIdentities;
        LoadedIdentities.Reserve(PersistentNPCRegistry->GetIdentityCount());
        for (const FMythicPersistentEntityIdentityRecord &Record :
             PersistentNPCRegistry->GetIdentityRecords()) {
            LoadedIdentities.Add(Record.EntityId);
        }
        for (const FMythicEntityId &EntityId : LoadedIdentities) {
            TryRetireEntityIdentity(EntityId);
        }
    }
    PreloadResidentPossessions();

    for (TActorIterator<AMythicNPCCharacter> It(World); It; ++It) {
        It->RefreshDirectAuthoredLivingWorldBody();
    }
    for (TActorIterator<AMythicDesignerSpawner> It(World); It; ++It) {
        It->CompleteLivingWorldRestore();
    }
    return true;
}

void UMythicLivingWorldSubsystem::SaveLivingWorld(FArchive &Ar) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicLivingWorld_Save);

    if (UWorld *World = GetGameInstance()->GetWorld()) {
        for (TActorIterator<AMythicDesignerSpawner> It(World); It; ++It) It->SnapshotLivingPlacements();
        for (TActorIterator<AMythicNPCCharacter> It(World); It; ++It) {
            if (!It->ArchiveResidentInventory()) {
                Ar.SetError();
                return;
            }
        }
    }

    int32 Version = LivingWorldSaveVersion;
    int32 SectionMask = GetLiveSectionMask();
    Ar << Version;
    Ar << SectionMask;
    if (!SimulationWorld.IsValid() || !WeatherSimulation) {
        Ar.SetError();
        return;
    }
    const auto *Clock = SimulationWorld->GetSubsystem<UMythicClockSubsystem>();
    FScopeLock Lock(&SimulationLock);
    double WorldTime = Clock->GetWorldTime();
    double NextTick = SimThread ? SimThread->GetNextTickTime() : WorldTime + Settings->SimTickIntervalSeconds;
    bool bPaused = Clock->IsPaused();
    Ar << WorldTime << NextTick << bPaused;
    WeatherSimulation->Serialize(Ar);
    if (Ar.IsError()) {
        return;
    }

    UE_LOG(LogMythLivingWorld, Log, TEXT("Saving Living World state..."));

    if (CausalFabric) {
        CausalFabric->Serialize(Ar);
    }

    if (FactionDB) {
        FactionDB->Serialize(Ar);
    }

    if (TerritoryGrid) {
        TerritoryGrid->Serialize(Ar);
    }

    if (SchemeEngine) {
        SchemeEngine->Serialize(Ar);
    }

    if (PersistentNPCRegistry) {
        PersistentNPCRegistry->Serialize(Ar);
    }

    if (SettlementRegistry) {
        SettlementRegistry->Serialize(Ar);
    }

    if (UWorld *World = GetGameInstance()->GetWorld()) {
        if (UMythicPartySubsystem *Party = World->GetSubsystem<UMythicPartySubsystem>()) {
            Party->Serialize(Ar);
        }
    }

    if (DesignerSpawnerRegistry) {
        DesignerSpawnerRegistry->Serialize(Ar);
    }

    UE_LOG(LogMythLivingWorld, Log, TEXT("Living World state saved successfully."));
}

void UMythicLivingWorldSubsystem::LoadLivingWorld(FArchive &Ar) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicLivingWorld_Load);

    FName Diagnostic;
    FSimulationEpoch Epoch;
    if (!ReadSaveHeader(Ar, Diagnostic, Epoch)) {
        UE_LOG(LogMythLivingWorld, Error, TEXT("Living World load refused: %s"), *Diagnostic.ToString());
        return;
    }

    if (!SimulationWorld.IsValid() || !WeatherSimulation) {
        Ar.SetError();
        return;
    }
    const bool bRestartSimulation = SimThread.IsValid() && SimThread->IsRunning();
    StopSimulation();
    BeginEntityIdentityRestoreBarrier();
    GetWorld()->GetSubsystem<UMythicClockSubsystem>()->Restore(Epoch.WorldTime, Epoch.bPaused);

    {
        FScopeLock Lock(&SimulationLock);

        UE_LOG(LogMythLivingWorld, Log, TEXT("Loading Living World state..."));

        WeatherSimulation->Serialize(Ar);
        if (!Ar.IsError() && CausalFabric) {
            CausalFabric->Serialize(Ar);
        }

        if (!Ar.IsError() && FactionDB) {
            FactionDB->Serialize(Ar);
        }

        if (!Ar.IsError() && TerritoryGrid) {
            TerritoryGrid->Serialize(Ar);
        }

        if (!Ar.IsError() && SchemeEngine) {
            SchemeEngine->Serialize(Ar);
        }

        if (!Ar.IsError() && PersistentNPCRegistry) {
            PersistentNPCRegistry->Serialize(Ar);
        }

        if (!Ar.IsError() && SettlementRegistry) {
            SettlementRegistry->Serialize(Ar);
        }

        // The grid published its danger anchors before the registry restored conquered governors.
        if (!Ar.IsError() && TerritoryGrid) {
            TerritoryGrid->CommitWrites();
        }

        if (!Ar.IsError()) {
            if (UWorld *World = GetGameInstance()->GetWorld()) {
                if (UMythicPartySubsystem *Party =
                        World->GetSubsystem<UMythicPartySubsystem>()) {
                    Party->Serialize(Ar);
                }
            }
        }

        if (!Ar.IsError() && DesignerSpawnerRegistry) {
            DesignerSpawnerRegistry->Serialize(Ar);
        }
    }

    if (!Ar.IsError() && CompleteEntityIdentityRestoreBarrier()) {
        UE_LOG(LogMythLivingWorld, Log,
               TEXT("Living World state loaded successfully."));
    }
    else {
        Ar.SetError();
        UE_LOG(LogMythLivingWorld, Error,
               TEXT("Living World restore failed after entering the identity barrier; stale public mappings remain revoked."));
    }

    if (!Ar.IsError()) {
        CausalFabric->BindWorld(GetWorld());
        AdoptWeather();
        if (auto *Chronicle = GetGameInstance()->GetSubsystem<UMythicWorldChronicleSubsystem>()) {
            Chronicle->OnRecordRestored();
        }
        if (bRestartSimulation) {
            StartSimulation(Epoch.NextTick);
        }
    }
}

int32 UMythicLivingWorldSubsystem::GetLiveSectionMask() const {
    const UWorld *World = GetGameInstance()->GetWorld();
    int32 Mask = 0;
    if (CausalFabric) { Mask |= (1 << 0); }
    if (FactionDB) { Mask |= (1 << 1); }
    if (TerritoryGrid) { Mask |= (1 << 2); }
    if (SchemeEngine) { Mask |= (1 << 3); }
    if (PersistentNPCRegistry) { Mask |= (1 << 4); }
    if (SettlementRegistry) { Mask |= (1 << 5); }
    if (World && World->GetSubsystem<UMythicPartySubsystem>()) { Mask |= (1 << 6); }
    if (DesignerSpawnerRegistry) { Mask |= (1 << 7); }
    return Mask;
}

bool UMythicLivingWorldSubsystem::ReadSaveHeader(FArchive &Ar, FName &OutDiagnostic, FSimulationEpoch &Epoch) const {
    int32 Version = 0;
    int32 SectionMask = 0;
    Ar << Version;
    Ar << SectionMask;
    Ar << Epoch.WorldTime << Epoch.NextTick << Epoch.bPaused;
    if (Ar.IsError() || Version != LivingWorldSaveVersion) {
        OutDiagnostic = TEXT("UnsupportedLivingWorldVersion");
    }
    else if (!FMath::IsFinite(Epoch.WorldTime) || Epoch.WorldTime < 0.0
             || GetDefault<UMythicClockSettings>()->GetTimespan(Epoch.WorldTime) == FTimespan::MaxValue()
             || !FMath::IsFinite(Epoch.NextTick) || Epoch.NextTick < 0.0) {
        OutDiagnostic = TEXT("InvalidWorldTime");
    }
    else if (SectionMask != GetLiveSectionMask()) {
        // Sections are unframed, so a stream with a different set cannot be aligned.
        OutDiagnostic = TEXT("LivingWorldSectionSetMismatch");
    }
    else {
        return true;
    }
    Ar.SetError();
    return false;
}

bool UMythicLivingWorldSubsystem::PreflightLoadLivingWorld(const TArray<uint8> &Blob, FName &OutDiagnostic) const {
    FMemoryReader Reader(Blob, true);
    FSimulationEpoch Epoch;
    return ReadSaveHeader(Reader, OutDiagnostic, Epoch);
}

bool UMythicLivingWorldSubsystem::IsAnyFactionInFamine() const {
    if (!FactionDB) {
        return false;
    }
    bool bFamine = false;
    FactionDB->ForEachAliveFaction([&bFamine](FMythicFactionId, const FMythicFactionData &Data) {
        bFamine |= Data.bFamineActive;
    });
    return bFamine;
}
