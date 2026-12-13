#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Simulation/MythicWeatherSimulation.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/Effects/MythicRestoreCondition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "World/Entity/IMythicPresentableEntity.h"
#include "MassEntityView.h"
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
#include "World/Death/MythicCorpse.h"
#include "World/Death/MythicCorpseHazardSubsystem.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Simulation/WorldSimThread.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Simulation/SchemeEngine.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "World/LivingWorld/Spawn/MythicDesignerSpawner.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "Settings/MythicDeveloperSettings.h"
#include "AI/Party/PartySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "World/Entity/MythicEntityViewerKnowledgeComponent.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicMassWildlife.h"
#include "Mass/Tags/MythicMassTags.h"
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
#include "Serialization/MemoryWriter.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "Subsystem/SaveSystem/World/MythicWorldSections.h"
#include "UObject/StrongObjectPtr.h"
#include <type_traits>
#include "World/Harvesting/MythicHarvestRewardOutboxSubsystem.h"
#include "VisualLogger/VisualLogger.h"
#include "EngineUtils.h"
#include "Misc/ScopeExit.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameStateBase.h"

namespace {
FMythicEntityId GetEncounterEntityId(const AActor &Actor) {
    const auto *Presentable = Cast<IMythicPresentableEntity>(&Actor);
    const auto *Presentation = Presentable ? Presentable->GetEntityPresentationComponent_Implementation() : nullptr;
    return Presentation ? Presentation->GetAuthorityEntityId() : FMythicEntityId();
}

bool RollNpcPossessions(const MythicPedFactory::FRoleCatalog& Roles, uint32 Seed, FMythicResidentRecord& Resident) {
    const auto* Role = Roles.Find(Resident.RoleTag);
    if (!Role) return false;
    FRandomStream Random(HashCombine(Seed, 0xB34A2705u));
    for (const auto& Rule : Role->Possessions) {
        if (Random.FRand() < Rule.Chance) {
            Resident.Possessions.Add({Rule.Item.ToSoftObjectPath(), Random.RandRange(Rule.MinQuantity, Rule.MaxQuantity)});
        }
    }
    return true;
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

    if (!LoadSpawnCatalog()) return;
    InitializeSharedData();
    FWorldDelegates::OnWorldInitializedActors.AddUObject(this, &ThisClass::OnWorldReady);
    FWorldDelegates::OnWorldBeginTearDown.AddUObject(this, &ThisClass::OnWorldTearDown);
}

void UMythicLivingWorldSubsystem::OnWorldReady(const FActorsInitializedParams &Params) {
    UWorld *World = Params.World;
    if (!World || World->GetGameInstance() != GetGameInstance() || !World->IsGameWorld()
        || !World->GetAuthGameMode() || World->GetNetMode() == NM_Client || SimulationWorld == World) {
        return;
    }

    if (SimulationWorld.IsValid() || SimThread) {
        OnWorldTearDown(SimulationWorld.Get());
    }
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock || !TerritoryConfig || !FactionDB || !TerritoryGrid) {
        return;
    }
    SimulationWorld = World;
    double FirstTick = Clock->GetWorldTime() + GetDefault<UMythicClockSettings>()->SimulationInterval();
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
    if (SimulationWorld.Get() != World) {
        return;
    }
    const double NextTick = StopSimulation();
    if (SettlementRegistry) {
        SettlementRegistry->DetachForTravel();
    }
    if (const auto *Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr) {
        TravelEpoch = FSimulationEpoch{Clock->GetWorldTime(), NextTick, Clock->IsPaused()};
    }
    if (CausalFabric) {
        CausalFabric->BindWorld(nullptr);
    }
    SocialGraph->ResetForLivingWorldRestore();
    ClearConditionDeadlines();
    SimulationWorld.Reset();
    EmbodiedActors.Reset();
    BodyStatusSpills.Reset();
    EmbodimentPool.Reset();
    PooledCreatures = 0;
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

bool UMythicLivingWorldSubsystem::LoadSpawnCatalog() {
    LoadedCreatureSpeciesTable = Settings->CreatureSpeciesTable.LoadSynchronous();
    LoadedCreaturePresentationTable = GetDefault<UMythicDeveloperSettings>()->CreaturePresentationTable.LoadSynchronous();
    auto Catalog = MythicPedFactory::CompileSpawnCatalog(LoadedCreatureSpeciesTable, LoadedCreaturePresentationTable,
        MythicPedFactory::EAudit::References);
    UE_LOG(LogMythLivingWorld, Log, TEXT("%s"), *Catalog.Report());
    if (!Catalog.Errors.IsEmpty()) {
        for (const auto& Error : Catalog.Errors) UE_LOG(LogMythLivingWorld, Error, TEXT("%s"), *Error);
        return false;
    }
    FactionConfig = Settings->FactionSettings.LoadSynchronous();
    auto Compiled = MythicPedFactory::LoadRoles(FactionConfig, MythicPedFactory::EAudit::References);
    UE_LOG(LogMythLivingWorld, Log, TEXT("%s"), *Compiled.Report());
    if (!Compiled.Errors.IsEmpty()) {
        for (const auto& Error : Compiled.Errors) UE_LOG(LogMythLivingWorld, Error, TEXT("%s"), *Error);
        return false;
    }
    Roles = MoveTemp(Compiled);
    CreatureSpeciesRows = MoveTemp(Catalog.Species);
    CreatureSpeciesIds = MoveTemp(Catalog.SpeciesIds);
    CreaturePresentationRows = MoveTemp(Catalog.Presentation);
    DomesticCreatureSpecies = MoveTemp(Catalog.Domestic);
    WildCreatureSpecies = MoveTemp(Catalog.Wild);
    return true;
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

static FMythicConditionFragment *FindBodyCondition(const FMassEntityView &View, const FMythicEntityId &Expected) {
    const auto *Identity = View.GetFragmentDataPtr<FMythicIdentityFragment>();
    if (!Expected.IsValid() || !Identity || Identity->EntityId != Expected || View.HasTag<FMythicDeadTag>()) return nullptr;
    auto *Row = View.GetFragmentDataPtr<FMythicConditionFragment>();
    return Row && (!Row->Values.Subject.IsValid() || Row->Values.Subject == Expected) ? Row : nullptr;
}

static FMythicConditionFragment *FindBodyCondition(UWorld &World, FMassEntityHandle Entity, const FMythicEntityId &Expected) {
    const auto *Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || !Mass->GetEntityManager().IsEntityValid(Entity)) return nullptr;
    return FindBodyCondition(FMassEntityView(Mass->GetEntityManager(), Entity), Expected);
}

static UMythicAbilitySystemComponent *LivingBodyASC(const AMythicNPCCharacter &Actor, const FMythicEntityId &Expected) {
    if (!Expected.IsValid() || !Actor.HasAuthority() || Actor.IsParkedInPool() || Actor.GetNPCDataRef().EntityId != Expected
        || GetEncounterEntityId(Actor) != Expected) return nullptr;
    auto *ASC = Cast<UMythicAbilitySystemComponent>(Actor.GetAbilitySystemComponent());
    const auto *Life = ASC && ASC->GetAvatarActor() == &Actor ? ASC->GetSet<UMythicAttributeSet_Life>() : nullptr;
    return Life && Life->GetHealth() > 0.f ? ASC : nullptr;
}

bool UMythicLivingWorldSubsystem::ReadNpcNeeds(FMassEntityHandle Entity, const FMythicEntityId &Expected,
                                                float &Hunger, float &Thirst) const {
    auto *World = GetWorld();
    const auto *Mass = World ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    if (!Mass || !Mass->GetEntityManager().IsEntityValid(Entity)) return false;
    return ReadNpcNeeds(FMassEntityView(Mass->GetEntityManager(), Entity), Expected, UMythicClockSubsystem::Now(*World), Hunger, Thirst);
}

bool UMythicLivingWorldSubsystem::ReadNpcNeeds(const FMassEntityView &View, const FMythicEntityId &Expected, double Now,
                                                float &Hunger, float &Thirst) const {
    check(IsInGameThread());
    const auto *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client || !View.IsSet()) return false;
    const auto *Row = FindBodyCondition(View, Expected);
    if (!Row) return false;
    if (const auto *Actor = FindEmbodiedActor(View.GetEntity())) {
        const auto *ASC = LivingBodyASC(*Actor, Expected);
        const auto *Survival = ASC ? ASC->GetSet<UMythicAttributeSet_Survival>() : nullptr;
        if (!Survival) return false;
        Hunger = Survival->GetHunger();
        Thirst = Survival->GetThirst();
        return true;
    }

    const auto &Values = Row->Values;
    const double Elapsed = Now - Values.WrittenAt;
    if (Values.IsSet()) {
        Hunger = Values.Needs.Hunger(Elapsed);
        Thirst = Values.Needs.Thirst(Elapsed);
    } else {
        if (Values.Subject.IsValid()) return false;
        const auto *Creature = View.GetFragmentDataPtr<FMythicCreatureFragment>();
        const auto Needs = FMythicMetabolism::Initial(Expected, Creature && CreatureAggressionMatrix.Hunts(Creature->SpeciesId));
        Hunger = Needs.Hunger(Elapsed);
        Thirst = Needs.Thirst(Elapsed);
    }
    return true;
}

FMythicCreatureEcologyState UMythicLivingWorldSubsystem::ReadCreatureEcology(const AMythicCreatureCharacter &Actor) const {
    FMythicCreatureEcologyState State;
    State.Aggression = Actor.GetCurrentAggression();
    const UWorld *World = Actor.GetWorld();
    const auto &Expected = Actor.GetNPCDataRef().EntityId;
    const auto *ASC = LivingBodyASC(Actor, Expected);
    const auto *Survival = ASC ? ASC->GetSet<UMythicAttributeSet_Survival>() : nullptr;
    if (!Survival || !World || World != GetWorld()) return State;
    const auto Entity = Actor.GetMassSource();
    if (!Settings || !Entity.IsSet() || FindEmbodiedActor(Entity) != &Actor || !FindBodyCondition(*GetWorld(), Entity, Expected)) return State;
    State.Hunger = Survival->GetHunger();
    const auto &Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    const auto *Creature = Manager.GetFragmentDataPtr<FMythicCreatureFragment>(Entity);
    if (!Creature) return State;
    const auto *Identity = &Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    const FMythicCellCoord Cell = TerritoryGrid ? TerritoryGrid->WorldToCell(Actor.GetActorLocation()) : Identity->Cell;
    State.bNearHome = UMythicCreatureEcologyProcessor::IsNearDen(*Creature, Cell);
    State.Pressure = FMath::Max(Creature->EcologicalPressure, Creature->HerdThreat);
    State.Aggression = Creature->CurrentAggression;
    if (!Creature->IsDomestic() && Cell != Identity->Cell) {
        State.Aggression = UMythicCreatureEcologyProcessor::ComputeTerritorialAggression(
            Creature->BaseAggression, State.bNearHome, Settings->TerritorialAggressionBoost);
    }
    return State;
}

bool UMythicLivingWorldSubsystem::RecordCreaturePredation(AMythicCreatureCharacter &Predator, const FMythicEntityId &Expected) {
    auto *ASC = LivingBodyASC(Predator, Expected);
    auto *World = GetWorld();
    if (!World || Predator.GetWorld() != World || !ASC || !CreatureAggressionMatrix.Hunts(Predator.GetSpeciesId())) return false;
    const auto Entity = Predator.GetMassSource();
    if (!Entity.IsSet() || FindEmbodiedActor(Entity) != &Predator || !FindBodyCondition(*World, Entity, Expected)) return false;
    const FGameplayEffectSpec Meal(GetDefault<UMythicGE_PredationMeal>(), ASC->MakeEffectContext(), 1.f);
    return ASC->ApplyGameplayEffectSpecToSelf(Meal).WasSuccessfullyApplied();
}

void UMythicLivingWorldSubsystem::RecordEncounterDamage(UAbilitySystemComponent &Attacker, UAbilitySystemComponent &Defender,
                                                        float HealthLostFraction, bool bLethal) {
    AActor *Source = Attacker.GetAvatarActor();
    AActor *Victim = Defender.GetAvatarActor();
    UWorld *World = GetWorld();
    if (!World || !Source || !Victim || Source == Victim || Source->GetWorld() != World || Victim->GetWorld() != World
        || !Victim->HasAuthority() || !IsSystemActive() || HealthLostFraction <= 0.f) return;

    const FMythicEntityId SourceId = GetEncounterEntityId(*Source);
    const FMythicEntityId VictimId = GetEncounterEntityId(*Victim);
    if (!SourceId.IsValid() || !VictimId.IsValid() || SourceId == VictimId) return;
    const double Now = UMythicClockSubsystem::Now(*World);
    const auto &Tuning = MythicEncounter::GetTuning();
    const float DamageShare = FMath::Min(1.f, HealthLostFraction);
    UMythicAttributeSet_Life::AddEncounterStrain(Attacker, MythicEncounter::AttackerStrain(DamageShare, bLethal, Tuning), Now);
    if (!IsValid(Victim) || Defender.GetAvatarActor() != Victim || GetEncounterEntityId(*Victim) != VictimId) return;
    UMythicAttributeSet_Life::AddEncounterStrain(Defender, MythicEncounter::VictimStrain(DamageShare, Tuning), Now);

    if (const auto *Animal = Cast<AMythicCreatureCharacter>(Victim)) {
        if (auto *Mass = World->GetSubsystem<UMassEntitySubsystem>()) {
            FMassEntityManager &Manager = Mass->GetMutableEntityManager();
            const auto Entity = Animal->GetMassSource();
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

float UMythicLivingWorldSubsystem::ReadRecentEncounterStrain(const AActor &Actor, const UAbilitySystemComponent *ASC) const {
    const UWorld *World = Actor.GetWorld();
    if (!World || World != GetWorld() || !Actor.HasAuthority()) return 0.f;
    if (!ASC) ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(&Actor);
    const auto *Life = ASC && ASC->GetAvatarActor() == &Actor ? ASC->GetSet<UMythicAttributeSet_Life>() : nullptr;
    return Life ? Life->ReadEncounterStrain(UMythicClockSubsystem::Now(*World)) : 0.f;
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
    if (Actor && !Actor->IsHidden() && !Actor->IsA<AMythicCreatureCharacter>()) {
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


static AMythicNPCCharacter *SpawnMassBody(UWorld &World, UClass *ActorClass, const FVector &Loc, const FRotator &Rot,
                                         bool bConditionOnly = false) {
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    SpawnInfo.CustomPreSpawnInitialization = [bConditionOnly](AActor *Actor) {
        CastChecked<AMythicNPCCharacter>(Actor)->ConfigureMassEmbodimentSpawn(bConditionOnly);
    };
    return World.SpawnActor<AMythicNPCCharacter>(ActorClass, Loc, Rot, SpawnInfo);
}

AMythicNPCCharacter *UMythicLivingWorldSubsystem::AcquireEmbodiedActor(
    FMassEntityHandle Entity, UClass *ActorClass, const FVector &Loc, const FRotator &Rot) {
    return AcquireBody(Entity, ActorClass, Loc, Rot, false);
}

AMythicNPCCharacter *UMythicLivingWorldSubsystem::AcquireBody(
    FMassEntityHandle Entity, UClass *ActorClass, const FVector &Loc, const FRotator &Rot, bool bConditionOnly) {
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client || !ActorClass || !ActorClass->IsChildOf(AMythicNPCCharacter::StaticClass())) {
        return nullptr;
    }
    const auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || !Mass->GetEntityManager().IsEntityValid(Entity)) return nullptr;
    const FMassEntityView View(Mass->GetEntityManager(), Entity);
    const auto *Identity = View.GetFragmentDataPtr<FMythicIdentityFragment>();
    if (!Identity || !Identity->EntityId.IsValid() || View.HasTag<FMythicDeadTag>()
        || !View.GetFragmentDataPtr<FMythicConditionFragment>()) return nullptr;
    FMythicEmbodimentRole Role(*this, View, *Identity);
    Role.bConditionOnly = bConditionOnly;

    AMythicNPCCharacter *Body = nullptr;
    if (Settings && Settings->bEnableEmbodimentPooling && Settings->EmbodimentPoolMaxPerClass > 0) {
        if (FEmbodimentPool *Pool = EmbodimentPool.Find(ActorClass)) {
            const auto *Defaults = ActorClass->GetDefaultObject<AMythicNPCCharacter>();
            const FObjectKey Attack(Role.bUnarmedCivilian ? nullptr : Defaults->GetAttackAbility().Get());
            if (auto *Bucket = Pool->ByAttack.Find(Attack)) {
                const bool bCreature = ActorClass->IsChildOf(AMythicCreatureCharacter::StaticClass());
                while (!Bucket->IsEmpty() && !Body) {
                    --Pool->Count;
                    if (bCreature) --PooledCreatures;
                    Body = Bucket->Pop(EAllowShrinking::No).Get();
                }
            }
        }
    }

    if (Body) {
        const bool bReplicate = !bConditionOnly && ActorClass->GetDefaultObject<AMythicNPCCharacter>()->GetIsReplicated();
        if (Body->GetIsReplicated() != bReplicate) Body->SetReplicates(bReplicate);
        Body->SetActorLocationAndRotation(Loc, Rot, false, nullptr, ETeleportType::TeleportPhysics);
    } else {
        Body = SpawnMassBody(*World, ActorClass, Loc, Rot, bConditionOnly);
    }
    if (IsValid(Body)) {
        Body->PrepareForEmbodiment();
        Body->InitializeFromMassEntity(Entity, Role);
    }
    return IsValid(Body) ? Body : nullptr;
}

int32 UMythicLivingWorldSubsystem::FEmbodimentPool::DropStale() {
    const int32 Before = Count;
    for (auto &Entry : ByAttack) {
        Count -= Entry.Value.RemoveAllSwap([](const auto &Body) { return !Body.IsValid(); }, EAllowShrinking::No);
    }
    return Before - Count;
}

void UMythicLivingWorldSubsystem::ParkEmbodiedActor(FMassEntityHandle Entity, AMythicNPCCharacter &Actor) {
    const FObjectKey Attack(Actor.GetAttackAbility().Get());
    // A cancellation callback can release another body and move the buckets.
    Actor.SleepToPool();
    if (Entity.IsSet()) UnregisterEmbodiedActor(Entity);
    if (!IsValid(&Actor)) return;

    if (Settings && Settings->bEnableEmbodimentPooling && Settings->EmbodimentPoolMaxPerClass > 0) {
        const bool bCreature = Actor.IsA<AMythicCreatureCharacter>();
        if (bCreature && PooledCreatures >= Settings->MaxCreatureActors) {
            for (auto &Entry : EmbodimentPool) {
                if (Entry.Key && Entry.Key->IsChildOf(AMythicCreatureCharacter::StaticClass())) {
                    PooledCreatures -= Entry.Value.DropStale();
                    if (PooledCreatures < Settings->MaxCreatureActors) break;
                }
            }
        }

        FEmbodimentPool &Pool = EmbodimentPool.FindOrAdd(Actor.GetClass());
        if (Pool.Count >= Settings->EmbodimentPoolMaxPerClass) {
            const int32 Removed = Pool.DropStale();
            if (bCreature) PooledCreatures -= Removed;
        }
        if (Pool.Count < Settings->EmbodimentPoolMaxPerClass && (!bCreature || PooledCreatures < Settings->MaxCreatureActors)) {
            Pool.ByAttack.FindOrAdd(Attack).Add(&Actor);
            ++Pool.Count;
            if (bCreature) ++PooledCreatures;
            return;
        }
    }
    Actor.Destroy();
}

bool UMythicLivingWorldSubsystem::IsRestorableSubject(const FMythicEntityId &Id) const {
    const auto *Record = PersistentNPCRegistry ? PersistentNPCRegistry->FindIdentityRecord(Id) : nullptr;
    if (!Record || Record->IsPermaDead()) return false;
    if (PersistentNPCRegistry->FindResident(Id) || (DesignerSpawnerRegistry && DesignerSpawnerRegistry->Owns(Id))
        || Record->Provenance == EMythicEntityIdentityProvenance::AuthoredNPC) return true;
    const auto *Party = UWorld::GetSubsystem<UMythicPartySubsystem>(GetWorld());
    return Party && Party->ReferencesEntityIdentity(Id);
}

namespace {
AMythicPlayerState *LoadedConditionPlayer(const UMythicSaveGameSubsystem *Saves, APlayerState *State) {
    auto *Player = Cast<AMythicPlayerState>(State);
    if (!IsValid(Player) || Player->IsOnlyASpectator() || !Player->GetPersistentEntityId().IsValid()) return nullptr;
    return Saves && Saves->IsCharacterLoadedBy(Player->GetPersistentCharacterId(), Player) ? Player : nullptr;
}
}

bool UMythicLivingWorldSubsystem::DetachPlayerCondition(const AMythicPlayerState &Player) {
    if (!Player.HasAuthority() || Player.GetWorld() != SimulationWorld.Get()) return false;
    const auto Id = Player.GetPersistentEntityId();
    auto *ASC = Player.GetMythicAbilitySystemComponent();
    if (!Id.IsValid() || !ASC || ASC->GetOwnerActor() != &Player || DetachedConditions.BySubject.Contains(Id)) return false;
    ASC->SettleDepartingCondition();
    FMythicCondition Saved;
    Saved.Subject = Id;
    if (!IsValid(ASC) || !Saved.Capture(*ASC) || DetachedConditions.BySubject.Contains(Id)) return false;
    DetachedConditions.Add(Id) = MoveTemp(Saved);
    return true;
}

bool UMythicLivingWorldSubsystem::RestorePlayerCondition(AMythicPlayerState &Player) {
    const auto Id = Player.GetPersistentEntityId();
    if (!DetachedConditions.BySubject.Contains(Id)) return true;
    if (!Player.HasAuthority() || Player.GetWorld() != SimulationWorld.Get()) return false;
    auto *ASC = Player.GetMythicAbilitySystemComponent();
    // Login can finish before possession. The same owner retries when the authoritative avatar binds.
    if (!ASC || !ASC->GetAvatarActor()) return true;
    if (ASC->GetOwnerActor() != &Player || ASC->GetAvatarActor() != Player.GetPawn()) return false;
    FMythicCondition Saved;
    if (!DetachedConditions.Take(Id, Saved)) return false;
    if (Saved.Restore(*ASC)) return true;
    if (!DetachedConditions.BySubject.Contains(Id)) DetachedConditions.Add(Id) = MoveTemp(Saved);
    return false;
}

bool UMythicLivingWorldSubsystem::GatherConditions(FMythicConditionCheckpoint &Out) const {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPersistence_GatherConditions);
    auto *World = SimulationWorld.Get();
    auto *Mass = World ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    if (!Mass || World->GetNetMode() == NM_Client) return false;
    // A streamed-out resident can outlive its previous Mass allocation.
    for (const auto &Row : DetachedConditions.Rows) {
        if (Row.Subject.GetDomain() == EMythicEntityDomain::PlayerCharacter || IsRestorableSubject(Row.Subject)) {
            Out.Add(Row.Subject) = Row;
        }
    }
    const auto *Saves = GetGameInstance()->GetSubsystem<UMythicSaveGameSubsystem>();
    for (auto It = World->GetPlayerControllerIterator(); It; ++It) {
        auto *Controller = It->Get();
        const auto *Player = Controller ? LoadedConditionPlayer(Saves, Controller->PlayerState) : nullptr;
        if (!Player) continue;
        const auto Id = Player->GetPersistentEntityId();
        if (DetachedConditions.BySubject.Contains(Id)) continue;
        auto *ASC = Player->GetMythicAbilitySystemComponent();
        if (!ASC || ASC->GetOwnerActor() != Player) continue;
        if (Out.BySubject.Contains(Id) || !Out.Add(Id).Capture(*ASC)) return false;
    }
    auto &Manager = Mass->GetMutableEntityManager();
    TSharedPtr<FMassEntityManager> ManagerView(&Manager, [](FMassEntityManager *) {});
    FMassEntityQuery Query(ManagerView);
    Query.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Query.AddRequirement<FMythicConditionFragment>(EMassFragmentAccess::ReadOnly);
    Query.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    FMassExecutionContext Context(Manager);
    bool bComplete = true;
    Query.ForEachEntityChunk(Context, [&](FMassExecutionContext &Chunk) {
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Conditions = Chunk.GetFragmentView<FMythicConditionFragment>();
        for (int32 Index = 0; bComplete && Index < Identities.Num(); ++Index) {
            const auto &Id = Identities[Index].EntityId;
            if (!IsRestorableSubject(Id)) continue;
            const auto Entity = Chunk.GetEntity(Index);
            if (Out.BySubject.Contains(Id)) {
                bComplete = false;
                return;
            }
            auto &Saved = Out.Add(Id);
            if (auto *Actor = FindEmbodiedActor(Entity)) {
                auto *ASC = LivingBodyASC(*Actor, Id);
                bComplete = ASC && Saved.Capture(*ASC);
            } else {
                const auto &Row = Conditions[Index];
                if (Row.Values.Subject.IsValid() && Row.Values.Subject != Id) {
                    bComplete = false;
                    return;
                }
                static_cast<FMythicConditionValues &>(Saved) = Row.Values;
                Saved.Subject = Id;
                if (Row.StatusSpill != INDEX_NONE) {
                    bComplete = BodyStatusSpills.IsValidIndex(Row.StatusSpill) && BodyStatusSpills[Row.StatusSpill].Entity == Entity;
                    if (!bComplete) return;
                    Saved.Statuses = BodyStatusSpills[Row.StatusSpill].Groups;
                    Saved.Recovery = BodyStatusSpills[Row.StatusSpill].Recovery;
                }
            }
        }
    });
    // Local hazard objects cannot follow a save to another process. Source tags and the incident still do.
    Out.BySubject.Empty();
    for (auto &Row : Out.Rows) {
        for (auto &Group : Row.Statuses) Group.LocalSource = {};
    }
    return bComplete;
}

void UMythicLivingWorldSubsystem::StoreBodyCondition(FMassEntityHandle Entity, FMythicConditionFragment &Row, FMythicCondition &&Saved) {
    check(Row.StatusSpill == INDEX_NONE);
    Row.Values = Saved;
    if (auto *Pending = ConditionDeadlines.Find(Saved.Subject)) Pending->Entity = Entity;
    else ArmConditionDeadline(Entity, Saved);
    if (!Saved.Statuses.IsEmpty() || !Saved.Recovery.Changes.IsEmpty()) {
        Row.StatusSpill = BodyStatusSpills.Add(FBodyStatusSpill{Entity, MoveTemp(Saved.Statuses), MoveTemp(Saved.Recovery)});
    }
}

void UMythicLivingWorldSubsystem::AttachBodyCondition(FMassEntityHandle Entity, const FMythicEntityId &Id, FMythicConditionFragment &Row) {
    if (Row.StatusSpill != INDEX_NONE || Row.Values.IsSet() || DetachedConditions.Rows.IsEmpty()) return;
    FMythicCondition Saved;
    if (DetachedConditions.Take(Id, Saved)) StoreBodyCondition(Entity, Row, MoveTemp(Saved));
}

void UMythicLivingWorldSubsystem::DetachBodyCondition(FMassEntityHandle Entity, const FMythicConditionFragment &Row) {
    const auto &Id = Row.Values.Subject;
    const bool bKeep = Id.IsValid() && Row.Values.IsSet() && SimulationWorld.IsValid() && IsRestorableSubject(Id);
    const bool bSpilled = Row.StatusSpill != INDEX_NONE && BodyStatusSpills.IsValidIndex(Row.StatusSpill)
        && BodyStatusSpills[Row.StatusSpill].Entity == Entity;
    if (bKeep) {
        auto &Saved = DetachedConditions.Add(Id);
        static_cast<FMythicConditionValues &>(Saved) = Row.Values;
        if (bSpilled) {
            auto &Spill = BodyStatusSpills[Row.StatusSpill];
            Saved.Statuses = MoveTemp(Spill.Groups);
            Saved.Recovery = MoveTemp(Spill.Recovery);
        }
    }
    if (auto *Pending = ConditionDeadlines.Find(Id); Pending && Pending->Entity == Entity) {
        if (bKeep) Pending->Entity = {};
        else CancelConditionDeadline(Id);
    }
    if (bSpilled) FreeBodyStatusSpill(Entity, Row.StatusSpill);
}

void UMythicLivingWorldSubsystem::CancelConditionDeadline(const FMythicEntityId &Id) {
    FThresholdHandle Pending;
    if (!ConditionDeadlines.RemoveAndCopyValue(Id, Pending)) return;
    if (auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(SimulationWorld.Get())) Clock->Cancel(Pending.Handle);
}

void UMythicLivingWorldSubsystem::ClearConditionDeadlines() {
    if (auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(SimulationWorld.Get())) {
        for (const auto &Entry : ConditionDeadlines) Clock->Cancel(Entry.Value.Handle);
    }
    ConditionDeadlines.Reset();
    DetachedConditions = {};
}

void UMythicLivingWorldSubsystem::ArmConditionDeadline(
    FMassEntityHandle Entity, const FMythicCondition &Saved, double Earliest) {
    if (Saved.Statuses.IsEmpty()) return;
    const auto Due = Saved.LethalDeadline();
    if (!Due.IsSet()) return;
    auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(SimulationWorld.Get());
    if (!Clock) return;
    CancelConditionDeadline(Saved.Subject);
    auto &Pending = ConditionDeadlines.Add(Saved.Subject);
    Pending.Entity = Entity;
    Pending.Generation = ++ConditionGeneration;
    if (const auto *Body = FindEmbodiedActor(Entity)) Pending.BodyClass = Body->GetClass();
    Pending.Handle = Clock->ScheduleAt(FMath::Max(Earliest, Due.GetValue()),
        FSimpleDelegate::CreateUObject(this, &ThisClass::ResolveConditionDeadline, Saved.Subject, Pending.Generation));
}

void UMythicLivingWorldSubsystem::ResolveConditionDeadline(FMythicEntityId Id, uint64 Generation) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPopulation_ConditionDeadline);
    auto *World = SimulationWorld.Get();
    const auto *Pending = ConditionDeadlines.Find(Id);
    if (!World || World->GetNetMode() == NM_Client || !Pending || Pending->Generation != Generation) return;
    auto Entity = Pending->Entity;
    UClass *BodyClass = Pending->BodyClass.Get();
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    if (!Mass || !Clock || !PersistentNPCRegistry) {
        ConditionDeadlines.Remove(Id);
        return;
    }
    auto &Manager = Mass->GetMutableEntityManager();
    const bool bTemporary = !Entity.IsSet() || Pending->bTemporary;
    auto *Body = Pending->Retiring.Get();
    const auto Retry = [&] {
        // Leave the current owner intact. A contested inventory or callback must not drop or replay a hit.
        auto &Next = ConditionDeadlines.FindOrAdd(Id);
        Next.Entity = Entity;
        Next.BodyClass = BodyClass;
        Next.Generation = ++ConditionGeneration;
        Next.Retiring = Body;
        Next.bTemporary = bTemporary;
        Next.Handle = Clock->ScheduleAt(Clock->GetWorldTime() + GetDefault<UMythicClockSettings>()->SimulationInterval(),
            FSimpleDelegate::CreateUObject(this, &ThisClass::ResolveConditionDeadline, Id, Next.Generation));
    };
    if (Manager.RequiresDeferredCommands()) {
        Retry();
        return;
    }
    if (!Body && PersistentNPCRegistry->IsPermaDead(Id)) {
        ConditionDeadlines.Remove(Id);
        FMythicCondition Retired;
        DetachedConditions.Take(Id, Retired);
        return;
    }
    if (!Entity.IsSet()) {
        // A settlement can remain streamed out until after its resident's last pulse.
        const auto *Resident = PersistentNPCRegistry->FindResident(Id);
        const auto *Record = PersistentNPCRegistry->FindIdentityRecord(Id);
        if (!Resident || !Record || !DetachedConditions.BySubject.Contains(Id)) {
            // A party member or placement will bind its own class and resume from the same Clock stamp.
            ConditionDeadlines.Remove(Id);
            return;
        }
        FMythicIdentityFragment Identity;
        Identity.EntityId = Id;
        Identity.NameSeed = Record->NameSeed;
        Identity.RoleTag = Resident->RoleTag;
        Identity.Cell = Resident->LastCell;
        Identity.Faction = Resident->Faction;
        const UScriptStruct *Composition[] = {FMythicIdentityFragment::StaticStruct(), FMythicConditionFragment::StaticStruct()};
        Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Composition)));
        Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity) = Identity;
        AttachBodyCondition(Entity, Id, Manager.GetFragmentDataChecked<FMythicConditionFragment>(Entity));
    }
    bool bKeepLink = false;
    ON_SCOPE_EXIT {
        if (bTemporary && !bKeepLink && Manager.IsEntityValid(Entity)) Manager.DestroyEntity(Entity);
    };
    ConditionDeadlines.Remove(Id);
    if (!Body) {
        if (FindEmbodiedActor(Entity) || !FindBodyCondition(*World, Entity, Id)) return;
        const auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        if (!BodyClass) {
            const auto *Creature = Manager.GetFragmentDataPtr<FMythicCreatureFragment>(Entity);
            BodyClass = Creature ? FindCreatureEmbodimentClass(Creature->SpeciesId) : Settings->EmbodiedNPCClass.Get();
        }
        const FVector Site = Identity.bHasSpawnOverride ? Identity.SpawnOverridePos : TerritoryGrid->CellToWorld(Identity.Cell);
        Body = BodyClass ? AcquireBody(Entity, BodyClass, Site, FRotator::ZeroRotator, true) : nullptr;
        if (!CommitBodyCondition(Entity, Body, true)) {
            if (IsValid(Body) && Body->GetNPCDataRef().EntityId == Id) {
                if (!ReleaseEmbodiedActor(Entity, Body, EMythicBodyRelease::DiscardTimeline)) Body->Destroy();
            }
            Body = nullptr;
            if (!FindEmbodiedActor(Entity) && FindBodyCondition(*World, Entity, Id)) {
                bKeepLink = true;
                Retry();
            }
            return;
        }
        // Projection stops before the last hit. GAS owns mitigation, attribution, drops and the final outcome.
        if (auto *ASC = LivingBodyASC(*Body, Id)) ASC->ExecuteDueStatusPulses();
    }
    if (!IsValid(Body) || FindEmbodiedActor(Entity) != Body || Body->GetNPCDataRef().EntityId != Id) return;
    const auto Mode = LivingBodyASC(*Body, Id) ? EMythicBodyRelease::Return : EMythicBodyRelease::DiscardTimeline;
    if (!ReleaseEmbodiedActor(Entity, Body, Mode) && IsValid(Body) && FindEmbodiedActor(Entity) == Body) {
        bKeepLink = true;
        Retry();
    }
}

bool UMythicLivingWorldSubsystem::FreeBodyStatusSpill(FMassEntityHandle Entity, int32 Slot) {
    if (!BodyStatusSpills.IsValidIndex(Slot) || BodyStatusSpills[Slot].Entity != Entity) return false;
    BodyStatusSpills.RemoveAt(Slot);
    return true;
}

bool UMythicLivingWorldSubsystem::ReadBodyCondition(FMassEntityHandle Entity, const FMythicEntityId &Expected, FMythicCondition &Out) const {
    UWorld *World = GetWorld();
    const auto *Row = World ? FindBodyCondition(*World, Entity, Expected) : nullptr;
    if (!Row) return false;
    Out.Statuses.Reset();
    Out.Recovery.Changes.Reset();
    if (Row->StatusSpill != INDEX_NONE) {
        if (!BodyStatusSpills.IsValidIndex(Row->StatusSpill)) return false;
        const auto &Spill = BodyStatusSpills[Row->StatusSpill];
        if (Spill.Entity != Entity || Row->Values.Subject != Expected) return false;
        Out.Statuses = Spill.Groups;
        Out.Recovery = Spill.Recovery;
    }
    static_cast<FMythicConditionValues &>(Out) = Row->Values;
    Out.Subject = Expected;
    return true;
}

bool UMythicLivingWorldSubsystem::ActivateEmbodiedActor(FMassEntityHandle Entity, AMythicNPCCharacter *Actor) {
    return CommitBodyCondition(Entity, Actor, false);
}

bool UMythicLivingWorldSubsystem::CommitBodyCondition(FMassEntityHandle Entity, AMythicNPCCharacter *Actor, bool bConditionOnly) {
    UWorld *World = GetWorld();
    if (!World || !IsValid(Actor) || !Actor->HasAuthority() || Actor->GetWorld() != World
        || Actor->GetMassSource() != Entity || FindEmbodiedActor(Entity)) return false;
    const FMythicEntityId Expected = Actor->GetNPCDataRef().EntityId;
    auto *Before = FindBodyCondition(*World, Entity, Expected);
    if (!Before) return false;
    AttachBodyCondition(Entity, Expected, *Before);
    // GAS callbacks can move this entity to a different chunk. Hold a copy until presentation commits.
    FMythicCondition Saved;
    if (!ReadBodyCondition(Entity, Expected, Saved)) return false;
    const bool bReady = bConditionOnly ? Actor->RestorePreparedCondition(Saved) : Actor->ActivatePreparedEmbodiment(&Saved);
    if (!bReady || !IsValid(Actor) || Actor->GetNPCDataRef().EntityId != Expected
        || Actor->GetMassSource() != Entity || FindEmbodiedActor(Entity)) return false;
    if (bConditionOnly) {
        const auto *ASC = LivingBodyASC(*Actor, Expected);
        if (!ASC || !ASC->IsStatusPulseDue()) return false;
    }
    auto *Committed = FindBodyCondition(*World, Entity, Expected);
    if (!Committed) return false;
    if (Committed->StatusSpill != INDEX_NONE) {
        if (!FreeBodyStatusSpill(Entity, Committed->StatusSpill)) return false;
        Committed->StatusSpill = INDEX_NONE;
    }
    CancelConditionDeadline(Expected);
    Committed->Values = {};
    Committed->Values.Subject = Expected;
    RegisterEmbodiedActor(Entity, Actor);
    return true;
}

bool UMythicLivingWorldSubsystem::ReleaseEmbodiedActor(
    FMassEntityHandle Entity, AMythicNPCCharacter *Actor, EMythicBodyRelease Mode) {
    if (!IsValid(Actor)) {
        if (FindEmbodiedActor(Entity)) return false;
        UnregisterEmbodiedActor(Entity);
        return true;
    }
    if (!Actor->HasAuthority() || Actor->GetWorld() != GetWorld()) return false;
    if (Actor->IsParkedInPool()) return true;
    auto *Active = FindEmbodiedActor(Entity);
    if (Active && Active != Actor) return false;
    auto *CurrentASC = Cast<UMythicAbilitySystemComponent>(Actor->GetAbilitySystemComponent());
    if (CurrentASC && CurrentASC->IsConditionTransitionActive()) return false;
    if (CurrentASC && Mode == EMythicBodyRelease::Detach) {
        CurrentASC->SettleDepartingCondition();
        if (!IsValid(Actor) || FindEmbodiedActor(Entity) != Actor) return false;
    }
    const auto *Presentation = Actor->GetEntityPresentationComponent_Implementation();
    if (!Active && Presentation && Presentation->GetPublicIdentitySnapshot().IsActive()) return false;
    const FMythicEntityId Expected = Actor->GetNPCDataRef().EntityId;
    FMythicCondition Saved;
    if (Mode != EMythicBodyRelease::DiscardTimeline && Active) {
        const auto *Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
        if (!Mass || !Mass->GetEntityManager().IsEntityValid(Entity)) return false;
        if (!Mass->GetEntityManager().DoesEntityHaveElement<FMythicDeadTag>(Entity)) {
            auto *ASC = LivingBodyASC(*Actor, Expected);
            Saved.Subject = Expected;
            if (!ASC || !FindBodyCondition(*GetWorld(), Entity, Expected) || !Saved.Capture(*ASC)) return false;
        }
    }
    if (!Actor->RetireResidentInventory()) return false;
    if (!IsValid(Actor) || Actor->GetNPCDataRef().EntityId != Expected) return false;
    if (Saved.IsSet()) {
        auto *Row = FindBodyCondition(*GetWorld(), Entity, Expected);
        if (!Row || Row->StatusSpill != INDEX_NONE || FindEmbodiedActor(Entity) != Actor || !LivingBodyASC(*Actor, Expected)) return false;
        StoreBodyCondition(Entity, *Row, MoveTemp(Saved));
    }
    if (Mode == EMythicBodyRelease::Detach) {
        UnregisterEmbodiedActor(Entity);
        return true;
    }
    if (Mode == EMythicBodyRelease::RememberPose) {
        if (auto *Creature = Cast<AMythicCreatureCharacter>(Actor)) {
            GetWorld()->GetSubsystem<UMythicMassWildlifeSubsystem>()->Remember(Entity, *Creature);
        } else {
            GetWorld()->GetSubsystem<UMythicMassHumanoidInterestSubsystem>()->Remember(Entity, *Actor);
        }
    }
    UE_VLOG_LOCATION(Actor, LogMythLivingWorld, Log, Actor->GetActorLocation(), 45.f,
                     FColor::Silver, TEXT("Released Mass entity %s"), *Entity.DebugGetDescription());
    ParkEmbodiedActor(Entity, *Actor);
    return true;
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

    FEmbodimentPool &Pool = EmbodimentPool.FindOrAdd(ActorClass);
    Pool.DropStale();
    const int32 Target = FMath::Min(Count, Settings->EmbodimentPoolMaxPerClass);
    for (int32 Index = Pool.Count; Index < Target; ++Index) {
        auto *Warmed = SpawnMassBody(*World, ActorClass, FVector::ZeroVector, FRotator::ZeroRotator);
        if (!Warmed) break;
        ParkEmbodiedActor(FMassEntityHandle(), *Warmed);
    }
}

bool UMythicLivingWorldSubsystem::SubmitWorldEvent(FMythicWorldEvent &Event, float *OutWitnessRadius, const FMythicDeathImpact *Death) {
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
    CausalFabric->Submit(Event, OutWitnessRadius, Death);
    return true;
}

void UMythicLivingWorldSubsystem::RegisterSettlement(AMythicSettlement *Settlement) {
    if (!SettlementRegistry) {
        SettlementRegistry = NewObject<UMythicSettlementRegistry>(this);
    }

    if (SimThread) SimThread->FinishDispatchedWork();

    bool bRestored = false;
    const int32 SettlementId = SettlementRegistry->RegisterSettlement(Settlement, &bRestored);
    // A restored town already contributes to the saved territory and faction counts.
    if (SettlementId == INDEX_NONE || !TerritoryGrid) {
        return;
    }
    if (bRestored) {
        TerritoryGrid->CommitWrites();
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
    check(IsInGameThread());
    if (SimulationWorld.IsValid() && IsSystemActive() && SettlementRegistry && TerritoryGrid && FactionDB
        && SettlementRegistry->GetSettlementData(SettlementId) && FactionDB->GetFactionPopulation(NewFaction).IsSet()) {
        CausalFabric->QueueTransfer(SettlementId, NewFaction);
    }
}

void UMythicLivingWorldSubsystem::ReportLeaderCandidate(
    FMythicFactionId FactionId, const FMythicEntityId &EntityId, float Score) {
    check(IsInGameThread());
    if (!SimulationWorld.IsValid() || !IsSystemActive() || !FactionId.IsValid() || !PersistentNPCRegistry || !FMath::IsFinite(Score)) {
        return;
    }
    const auto *Identity = PersistentNPCRegistry->FindIdentityRecord(EntityId);
    if (Identity && !Identity->IsPermaDead()) {
        CausalFabric->NominateLeader(FactionId, EntityId, Score);
    }
}

bool UMythicLivingWorldSubsystem::IsLeaderOrShopOwner(const FMythicEntityId &EntityId) const {
    return (CausalFabric && CausalFabric->HasPendingNomination(EntityId))
        || (FactionDB && FactionDB->ReferencesEntityIdentity(EntityId))
        || (SettlementRegistry && SettlementRegistry->ReferencesEntityIdentity(EntityId));
}

bool UMythicLivingWorldSubsystem::SettleExpiredStake(const FMythicEntityId &Recipient, uint64 Revision,
                                                    const FVector &Site, int32 Coins) {
    check(IsInGameThread());
    UWorld *World = SimulationWorld.Get();
    const auto *Outbox = World ? World->GetSubsystem<UMythicHarvestRewardOutboxSubsystem>() : nullptr;
    const auto *Saves = GetGameInstance()->GetSubsystem<UMythicSaveGameSubsystem>();
    if (!Outbox || !Saves || !TerritoryGrid || !FactionDB || !PlayerResourceDeltas) return false;
    FMythicFactionId Holder = TerritoryGrid->GetDominantFaction(TerritoryGrid->WorldToCell(Site));
    if (!Holder.IsValid() || !FactionDB->HasEconomy(Holder)) Holder = {};
    return PlayerResourceDeltas->Settle(Recipient, Revision, Coins, Holder,
        Outbox->GetLastIssuedWorldSnapshotSequence(), Saves->GetCoveredDeliverySequence(*World));
}

void UMythicLivingWorldSubsystem::EnqueuePlayerResourceDelta(FMythicFactionId FactionId, EMythicResourceType Axis, float Delta) {
    check(IsInGameThread());
    if (SimulationWorld.IsValid() && PlayerResourceDeltas && FactionDB && FactionDB->HasEconomy(FactionId)) {
        PlayerResourceDeltas->Enqueue(FactionId, Axis, Delta);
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

    const auto DropDetached = [&] {
        if (DetachedConditions.BySubject.Contains(EntityId)) {
            FMythicCondition Retired;
            DetachedConditions.Take(EntityId, Retired);
            CancelConditionDeadline(EntityId);
        }
    };
    if (PersistentNPCRegistry->IsPermaDead(EntityId)) {
        DropDetached();
        return EMythicEntityRetirementResult::Tombstoned;
    }

    if (PersistentNPCRegistry->FindResident(EntityId)
        || (DesignerSpawnerRegistry && DesignerSpawnerRegistry->Owns(EntityId))
        || PersistentNPCRegistry->FindIdentityRecord(EntityId)->Provenance == EMythicEntityIdentityProvenance::AuthoredNPC
        || PersistentNPCRegistry->IsRetainedByLearnedDossier(EntityId) || IsLeaderOrShopOwner(EntityId)) {
        return EMythicEntityRetirementResult::RetainedByDurableReference;
    }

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

    if (!PersistentNPCRegistry->ReleaseUnreferencedEntityIdentity(EntityId)) return EMythicEntityRetirementResult::RejectedInvalid;
    DropDetached();
    return EMythicEntityRetirementResult::Retired;
}

void UMythicLivingWorldSubsystem::PreloadResidentPossessions() {
    TArray<FSoftObjectPath> Assets = Roles.ItemAssets;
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

    if (PersistentNPCRegistry->FindResident(EntityId) || !RollNpcPossessions(Roles, Identity->NameSeed, Resident)) return false;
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
    if (!RollNpcPossessions(Roles, Identity->NameSeed, Inventory)) return nullptr;
    return &PersistentNPCRegistry->TemporaryNpcInventories.Add(EntityId, MoveTemp(Inventory));
}

EMythicEntityRetirementResult
UMythicLivingWorldSubsystem::HandleUnrestorableLogicalEntity(
    const FMythicEntityId &EntityId) {
    check(IsInGameThread());
    if (!PersistentNPCRegistry
        || !PersistentNPCRegistry->ContainsEntityIdentity(EntityId)) {
        return EMythicEntityRetirementResult::RejectedInvalid;
    }

    if (SimThread) SimThread->FinishDispatchedWork();
    if (SimThread && CausalFabric->HasPendingNomination(EntityId) && SimThread->FlushPopulationCommands()) {
        OnSimCommitted(false, SimulationRun);
    }
    if (FactionDB && FactionDB->ClearLeaderReference(EntityId)) {
        FactionDB->CommitWrites();
    }
    if (SettlementRegistry) {
        SettlementRegistry->ClearUnrestorableShopOwner(EntityId);
    }
    return TryRetireEntityIdentity(EntityId);
}

bool UMythicLivingWorldSubsystem::CopySettlementAtCell(const FMythicCellCoord &Cell, FMythicSettlementData &Out) {
    if (!SettlementRegistry) {
        return false;
    }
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
    return SettlementRegistry->SettlementAt(Cell) != INDEX_NONE;
}

bool UMythicLivingWorldSubsystem::FindResidentScheduleStep(FMythicCellCoord From, const FMythicResidentRecord& Resident,
    bool bWork, bool bSocial, FMythicCellCoord& Out) {
    FMythicCellCoord Destination = bWork ? Resident.WorkCell : Resident.HomeCell;
    if (!SettlementRegistry || !TerritoryGrid || !TerritoryGrid->IsValidCoord(From) || !TerritoryGrid->IsValidCoord(Destination)) {
        return false;
    }
    const int32 Settlement = SettlementRegistry->SettlementAt(Resident.HomeCell);
    if (bSocial) {
        if (Settlement == INDEX_NONE) {
            return false;
        }
        Destination = SettlementRegistry->GetSettlementData(Settlement)->CenterCell;
    }
    if (From == Destination) {
        return false;
    }
    const auto Next = UMythicTravelerSpawnerProcessor::StepToward(From, Destination);
    if (Settlement == INDEX_NONE) {
        // Both endpoints of a resident's one-cell commute were verified when the roster was authored.
        if ((From != Resident.HomeCell && From != Resident.WorkCell) || Next != Destination
            || SettlementRegistry->SettlementAt(From) != INDEX_NONE || SettlementRegistry->SettlementAt(Next) != INDEX_NONE) {
            return false;
        }
        Out = Next;
        return true;
    }
    if (SettlementRegistry->SettlementAt(From) != Settlement || SettlementRegistry->SettlementAt(Destination) != Settlement) {
        return false;
    }
    for (const auto Candidate : {Next, FMythicCellCoord(Next.X, From.Y), FMythicCellCoord(From.X, Next.Y)}) {
        if (Candidate != From && SettlementRegistry->SettlementAt(Candidate) == Settlement) {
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
    SettlementRegistry->GetAllSettlementIds(OutIds);
}

void UMythicLivingWorldSubsystem::CopyLivestockAnchors(TArray<FMythicSpawnPoint> &OutAnchors) {
    OutAnchors.Reset();
    if (!SettlementRegistry) {
        return;
    }
    for (int32 Id : SettlementRegistry->GetActiveIds()) {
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
    return SettlementRegistry->GetSettlementCount();
}

AMythicSettlement *UMythicLivingWorldSubsystem::GetSettlementActorSafe(int32 SettlementId) {
    if (!SettlementRegistry) {
        return nullptr;
    }
    return SettlementRegistry->GetSettlementActor(SettlementId);
}

bool UMythicLivingWorldSubsystem::CopySimDiagnostics(uint64 &OutTickCount, float &OutTickIntervalSeconds, bool &OutRunning) {
    OutTickCount = 0;
    OutTickIntervalSeconds = 0.0f;
    OutRunning = false;
    if (!SimThread.IsValid()) {
        return false;
    }
    OutTickCount = SimThread->GetTickCount();
    OutTickIntervalSeconds = static_cast<float>(SimThread->GetTickIntervalSeconds());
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

    const auto *Clock = GetDefault<UMythicClockSettings>();
    const auto *Row = Clock->SimulationCadence();
    if (!Row || Clock->SimulationCadenceId.IsNone() || Clock->SimulationCadenceId == Clock->WeatherCadenceId
        || !FMath::IsFinite(Row->IntervalSeconds) || Row->IntervalSeconds <= 0. || Row->HostBudget <= 0 || Row->ServerBudget <= 0) {
        UE_LOG(LogMythLivingWorld, Error, TEXT("Mythic Clock needs a simulation cadence with a positive interval and budgets."));
        return false;
    }
    return true;
}

void UMythicLivingWorldSubsystem::InitializeSharedData() {
    check(Settings);

    CausalFabric = NewObject<UMythicCausalFabric>(this);
    CausalFabric->Initialize(Settings->FabricCapacity);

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
    do {
        ApplyWeather(State);
    } while (WeatherSimulation->Read(State));
    if (IsValid(Replicator)) {
        Replicator->PublishWeather(WeatherProjection);
    }
    return true;
}

void UMythicLivingWorldSubsystem::StartSimulation(double FirstTick) {
    if (!PlayerResourceDeltas) {
        PlayerResourceDeltas = MakeUnique<FMythicPlayerResourceDeltas>();
    }
    SimThread = MakeUnique<FMythicWorldSimThread>();
    SimThread->Setup(CausalFabric, FactionDB, TerritoryGrid, SettlementRegistry, Settings, GetDefault<UMythicClockSettings>()->SimulationInterval(), SchemeEngine,
                     PlayerResourceDeltas.Get(), WeatherSimulation.Get());
    SimThread->OnWorldSimCommitted.AddUObject(this, &ThisClass::OnSimCommitted, SimulationRun);
    SimThread->StartThread(FirstTick);
    CausalFabric->OnPausedFrame.BindRaw(SimThread.Get(), &FMythicWorldSimThread::WakeForRecords);
    auto *Clock = SimulationWorld->GetSubsystem<UMythicClockSubsystem>();
    SimulationDeadline = Clock->RegisterCadence(GetDefault<UMythicClockSettings>()->SimulationCadenceId, FirstTick,
        UMythicClockSubsystem::FCountedSteps::CreateUObject(this, &ThisClass::WakeSimulation));
    if (!SimulationDeadline) {
        UE_LOG(LogMythLivingWorld, Error, TEXT("Clock rejected the world simulation schedule."));
        StopSimulation();
    }
}

int32 UMythicLivingWorldSubsystem::WakeSimulation(int32 Requested) {
    UWorld *World = SimulationWorld.Get();
    if (!World || !SimThread || !SimThread->IsRunning()) {
        if (World) World->GetSubsystem<UMythicClockSubsystem>()->Cancel(SimulationDeadline);
        SimulationDeadline = 0;
        return 0;
    }
    const auto *Row = GetDefault<UMythicClockSettings>()->SimulationCadence();
    if (!Row) return 0;
    const int32 Limit = Row->BudgetFor(World->GetNetMode());
    const uint64 Outstanding = SimThread->OutstandingSteps();
    if (Outstanding >= static_cast<uint64>(Limit)) return 0;
    const int32 Steps = FMath::Min(Requested, Limit - static_cast<int32>(Outstanding));
    return SimThread->Wake(Steps, SampleSettlementSanitation()) ? Steps : 0;
}

void UMythicLivingWorldSubsystem::OnSimCommitted(bool bSimulated, uint64 Run) {
    AsyncTask(ENamedThreads::GameThread, [WeakThis = TWeakObjectPtr<UMythicLivingWorldSubsystem>(this), Run, bSimulated]() {
        UMythicLivingWorldSubsystem *Subsystem = WeakThis.Get();
        if (!Subsystem || Subsystem->SimulationRun != Run || !Subsystem->SimulationWorld.IsValid()) {
            return;
        }
        if (bSimulated) {
            Subsystem->AdoptWeather();
            Subsystem->RetryNpcPossessions();
        }
        if (IsValid(Subsystem->Replicator)) {
            Subsystem->Replicator->SyncProxies(Subsystem);
        }
        if (bSimulated) {
            Subsystem->OnWorldSimCommitted.Broadcast();
        }
    });
}

TArray<FMythicWorldSimThread::FSanitation> UMythicLivingWorldSubsystem::SampleSettlementSanitation() const {
    const UWorld *World = SimulationWorld.Get();
    const auto *Hazard = World ? World->GetSubsystem<UMythicCorpseHazardSubsystem>() : nullptr;
    TArray<FMythicWorldSimThread::FSanitation> Samples;
    if (!Hazard || !TerritoryGrid || !SettlementRegistry || Hazard->GetRegisteredCorpseCount() <= 0) return Samples;

    // Only the game thread reads corpse actors. The worker applies each town's cost on every accepted step.
    const UMythicSettlementRegistry::FReadScope Towns(*SettlementRegistry);
    for (const int32 Id : SettlementRegistry->GetActiveIds()) {
        const auto *Town = SettlementRegistry->GetSettlementData(Id);
        if (!Town) continue;
        const float Penalty = Hazard->GetSanitationPenaltyForLocation(TerritoryGrid->CellToWorld(Town->CenterCell));
        if (Penalty > 0.f) Samples.Add({Id, Penalty});
    }
    return Samples;
}

double UMythicLivingWorldSubsystem::StopSimulation() {
    ++SimulationRun;
    if (auto *World = SimulationWorld.Get()) {
        if (auto *Actions = World->GetSubsystem<UMythicActionEventSubsystem>()) {
            Actions->GetCombatIncidents().Flush();
        }
    }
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
    SimThread->FlushPopulationCommands();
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

    if (SimThread) SimThread->FinishDispatchedWork();
    SettlementRegistry->SeedTerritoryFromSettlements(TerritoryGrid, FactionDB);

    TerritoryGrid->CommitWrites();
    FactionDB->CommitWrites();

    UE_LOG(LogMythLivingWorld, Log, TEXT("Territory seeding complete."));
}

void UMythicLivingWorldSubsystem::BeginEntityIdentityRestoreBarrier() {
    check(IsInGameThread());
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return;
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
        // Placed actors own their link and survive the barrier. A transient direct spawn has no new-world placement.
        if (auto *Linked = Pair.Value.Get(); Linked && Linked->GetBodyLink() == Pair.Key) {
            Linked->ReleaseLinkedBody(true);
            if (!Linked->bDirectAuthoredBodyActive) Linked->Destroy();
            continue;
        }
        // A restore discards the old timeline. A body whose inventory cannot retire must never enter the pool.
        if (!ReleaseEmbodiedActor(Pair.Key, Pair.Value.Get(), EMythicBodyRelease::DiscardTimeline) && Pair.Value.IsValid()) {
            Pair.Value->Destroy();
        }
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
    if (SimThread) SimThread->FinishDispatchedWork();
    if (SettlementRegistry) SettlementRegistry->ClearUnrestorableShopOwners(RestorableLogicalIdentities);
    if (FactionDB) {
        FactionDB->ClearUnrestorableLeaderReferences(RestorableLogicalIdentities);
        FactionDB->CommitWrites();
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
    if (PersistentNPCRegistry && !PersistentNPCRegistry->PendingPossessions.IsEmpty()) {
        if (const auto *Hazards = World->GetSubsystem<UMythicCorpseHazardSubsystem>()) {
            for (const auto &WeakBody : Hazards->GetRegisteredCorpses()) {
                auto *Body = WeakBody.Get();
                if (!Body || !Body->CanReceivePossessions()) continue;
                auto *Pending = PersistentNPCRegistry->FindPossessions(Body->GetSourceEntityId());
                if (Pending && Pending->Incident == Body->GetDeathIncidentId()) Pending->Body = Body;
            }
        }
    }

    for (TActorIterator<AMythicNPCCharacter> It(World); It; ++It) {
        It->RefreshDirectAuthoredLivingWorldBody();
    }
    for (TActorIterator<AMythicDesignerSpawner> It(World); It; ++It) {
        It->CompleteLivingWorldRestore();
    }
    return true;
}

void UMythicLivingWorldSubsystem::FSimulationEpoch::Serialize(FArchive &Ar) {
    int32 Version = SaveVersion;
    uint8 Paused = bPaused;
    Ar << Version << WorldTime << NextTick << Paused;
    if (Version != SaveVersion || Paused > 1) {
        Ar.SetError();
        return;
    }
    bPaused = Paused != 0;
}

struct UMythicLivingWorldSubsystem::FSaveFrame {
    using FSections = FMythicWorldSections;
    using EId = FSections::EId;

    explicit FSaveFrame(const UMythicLivingWorldSubsystem &InLiving)
        : Living(InLiving), Weather(InLiving.WeatherCatalog) {}

    // Capture, validation and restore share this ordered list. Missing stateful owners invalidate the checkpoint.
    template <typename Visitor>
    bool VisitSections(Visitor &&Visit) {
        auto *World = Living.SimulationWorld.Get();
        return World && World->GetNetMode() != NM_Client && Living.WeatherSimulation
            && Visit(EId::Clock, &Epoch, Epoch)
            && Visit(EId::Weather, &Weather, Weather)
            && Visit(EId::WorldRecord, Living.CausalFabric.Get(), Record)
            && Visit(EId::Factions, Living.FactionDB.Get(), Factions)
            && Visit(EId::Territory, Living.TerritoryGrid.Get(), Territory)
            && Visit(EId::Schemes, Living.SchemeEngine.Get(), Schemes)
            && Visit(EId::Identity, Living.PersistentNPCRegistry.Get(), Identity)
            && Visit(EId::Settlements, Living.SettlementRegistry.Get(), Settlements)
            && Visit(EId::Party, World->GetSubsystem<UMythicPartySubsystem>(), Party)
            && Visit(EId::Placements, Living.DesignerSpawnerRegistry.Get(), Placements)
            && Visit(EId::PlayerEconomy, &PlayerEconomy, PlayerEconomy)
            && Visit(EId::Conditions, &Conditions, Conditions);
    }

    template <typename T, typename Storage>
    bool Stage(FMemoryReader &Ar, EId Id, T *Owner, Storage &Pending) {
        if constexpr (std::is_same_v<T, Storage>) {
            return Sections.Install(Ar, Id, &Pending);
        } else if constexpr (std::is_same_v<T, UMythicPersistentNPCRegistry>) {
            // Reuse Identity's complete validation and indexes while leaving live names and inventory bindings intact.
            if (!Owner->CanReplaceCheckpoint()) return false;
            Pending.Reset(NewObject<UMythicPersistentNPCRegistry>());
            return Sections.Install(Ar, Id, Pending.Get());
        } else {
            return Sections.Decode(Ar, Id, [&] {
                if constexpr (std::is_same_v<T, UMythicPartySubsystem>) {
                    Owner->SerializeCheckpoint(Ar, Pending, Identity.Get());
                } else if constexpr (std::is_same_v<T, UMythicSchemeEngine>) {
                    Owner->ReadCheckpoint(Ar, Pending);
                } else {
                    Owner->SerializeCheckpoint(Ar, Pending);
                }
            });
        }
    }

    bool ValidateReferences() {
        if (!Identity.IsValid()) return false;
        for (const auto &Balance : PlayerEconomy.Balances) {
            // A later conquest can allocate an unused index. Only the saved faction owns this balance.
            const auto Index = Balance.Faction.Index;
            if (!Factions.Factions.IsValidIndex(Index) || !Factions.Factions[Index].bHasEconomy) return false;
        }
        const auto *Statuses = Living.GetGameInstance()->GetSubsystem<UMythicStatusRegistry>();
        TSet<FMythicEntityId> Companions;
        for (const auto &Members : Party) {
            for (const auto &Member : Members.Value) Companions.Add(Member.PersistedEntityId);
        }
        for (const auto &Row : Conditions.Rows) {
            if (!FMythicConditionCheckpoint::Valid(Row, Statuses, Epoch.WorldTime)) return false;
            if (Row.Subject.GetDomain() == EMythicEntityDomain::PlayerCharacter) continue;
            const auto *SubjectRecord = Identity->FindIdentityRecord(Row.Subject);
            if (!SubjectRecord || SubjectRecord->IsPermaDead()
                || (!Identity->FindResident(Row.Subject) && !Placements.ByEntity.Contains(Row.Subject)
                    && !Companions.Contains(Row.Subject) && SubjectRecord->Provenance != EMythicEntityIdentityProvenance::AuthoredNPC)) return false;
        }
        for (const auto &Entry : Placements.ByEntity) {
            const auto *Row = Identity->FindIdentityRecord(Entry.Key);
            if (!Row || Row->Provenance != EMythicEntityIdentityProvenance::DesignerSpawner) return false;
        }
        // A joining controller may have received its character record before registering a pawn.
        PreparedWorld = Living.SimulationWorld;
        for (auto It = PreparedWorld->GetPlayerControllerIterator(); It; ++It) {
            const auto *Controller = It->Get();
            const auto *Player = Controller ? Controller->GetPlayerState<AMythicPlayerState>() : nullptr;
            auto *Knowledge = Player ? Player->GetEntityViewerKnowledgeComponent() : nullptr;
            if (!Knowledge) continue;
            if (Conditions.BySubject.Contains(Player->GetPersistentEntityId())) {
                const auto *ASC = Player->GetMythicAbilitySystemComponent();
                if (!ASC || ASC->IsConditionTransitionActive()
                    || (ASC->GetAvatarActor() && ASC->GetAvatarActor() != Player->GetPawn())) return false;
            }
            Viewers.Add(Knowledge);
            for (const auto &Dossier : Knowledge->GetLearnedDossiersForSave()) {
                if (Dossier.EntityId.GetDomain() == EMythicEntityDomain::LivingWorld
                    && !Identity->MarkRetainedByLearnedDossier(Dossier.EntityId)) return false;
            }
        }
        return true;
    }

    template <typename T>
    struct TCaptured {
        static constexpr int32 SaveVersion = T::SaveVersion;
        typename T::FCheckpoint Rows;

        void Serialize(FArchive &Ar) { T::SerializeCheckpoint(Ar, Rows); }
    };

    bool Write(FMythicLivingWorldCapture &Captured) {
        if (!Living.GatherConditions(Conditions)) return false;
        FMemoryWriter Frozen(Captured.Frozen);
        int32 Written = 0;
        return VisitSections([&](EId Id, auto *Owner, auto &Pending) {
            if (!Owner || static_cast<int32>(Id) != Written) return false;
            auto &Writer = Captured.Writers[Written++];
            using T = std::remove_pointer_t<decltype(Owner)>;
            if constexpr (std::is_same_v<T, FMythicWeatherSimulation::FCheckpoint>
                || std::is_same_v<T, UMythicPartySubsystem> || std::is_same_v<T, UMythicFactionDatabase>) {
                // Weather resolves asset paths, Party reads live beliefs and factions serialize localized text.
                const int64 Begin = Frozen.Tell();
                if (!FSections::Write(Frozen, Id, Owner)) return false;
                Writer = [Begin, Size = Frozen.Tell() - Begin](FArchive &Ar, TArray<uint8> &Bytes) {
                    Ar.Serialize(Bytes.GetData() + Begin, Size);
                    return !Ar.IsError();
                };
            } else if constexpr (std::is_same_v<T, FSimulationEpoch> || std::is_same_v<T, FMythicConditionCheckpoint>
                || std::is_same_v<T, FMythicPlayerResourceDeltas::FCheckpoint>) {
                Writer = [Id, Rows = MoveTemp(Pending)](FArchive &Ar, TArray<uint8> &) mutable {
                    return FSections::Write(Ar, Id, &Rows);
                };
            } else {
                TCaptured<T> Section;
                if (!Owner->CaptureCheckpoint(Section.Rows)) return false;
                if constexpr (std::is_same_v<T, UMythicTerritoryGrid>) {
                    Captured.EstimatedRowBytes += Section.Rows.Cells.GetAllocatedSize();
                } else if constexpr (std::is_same_v<T, UMythicPersistentNPCRegistry>) {
                    Captured.EstimatedRowBytes += Section.Rows.Identities.GetAllocatedSize() + Section.Rows.Details.Num();
                }
                Writer = [Id, Rows = MoveTemp(Section)](FArchive &Ar, TArray<uint8> &) mutable {
                    return FSections::Write(Ar, Id, &Rows);
                };
            }
            return true;
        }) && Written == FSections::Count;
    }

    bool Preflight(FMemoryReader &Ar, FName &OutDiagnostic) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicLivingWorld_PreflightSections);
        if (Living.bReplacingCheckpoint) {
            OutDiagnostic = TEXT("LivingWorldRestoreInProgress");
            Ar.SetError();
            return false;
        }
        int32 Version = 0;
        Ar << Version;
        if (Ar.IsError() || Version != FSections::LivingWorldSaveVersion) {
            OutDiagnostic = TEXT("UnsupportedLivingWorldVersion");
        } else if (!VisitSections([this, &Ar](EId Id, const auto *Owner, auto &) {
            return Sections.Inspect(Ar, Id, Owner);
        }) || !Sections.Complete(Ar)) {
            OutDiagnostic = TEXT("InvalidLivingWorldSection");
        } else if (!VisitSections([this, &Ar](EId Id, auto *Owner, auto &Pending) {
            return Stage(Ar, Id, Owner, Pending);
        })) {
            OutDiagnostic = TEXT("InvalidLivingWorldPayload");
        } else if (!FMath::IsFinite(Epoch.WorldTime) || Epoch.WorldTime < 0.0
            || GetDefault<UMythicClockSettings>()->GetTimespan(Epoch.WorldTime) == FTimespan::MaxValue()
            || !FMath::IsFinite(Epoch.NextTick) || Epoch.NextTick < 0.0) {
            OutDiagnostic = TEXT("InvalidWorldTime");
        } else if (!ValidateReferences()) {
            OutDiagnostic = TEXT("InvalidLivingWorldReferences");
        } else {
            bReady = true;
            OutDiagnostic = NAME_None;
            return true;
        }
        Ar.SetError();
        return false;
    }

    bool Install() {
        return VisitSections([this](EId Id, auto *Owner, auto &Pending) {
            using T = std::remove_pointer_t<decltype(Owner)>;
            using Storage = std::remove_reference_t<decltype(Pending)>;
            if constexpr (std::is_same_v<T, UMythicPersistentNPCRegistry>) {
                Owner->InstallCheckpoint(*Pending.Get());
            } else if constexpr (!std::is_same_v<T, Storage>) {
                Owner->InstallCheckpoint(MoveTemp(Pending));
            }
            // Settlement restore changes governors after the grid publishes its danger anchors.
            if (Id == EId::Settlements) Living.TerritoryGrid->CommitWrites();
            return true;
        });
    }

    TWeakObjectPtr<UWorld> PreparedWorld;
    TArray<TWeakObjectPtr<UMythicEntityViewerKnowledgeComponent>> Viewers;
    const uint64 PreparedAt = GFrameCounter;
    bool bReady = false;
    UMythicCausalFabric::FCheckpoint Record;
    UMythicFactionDatabase::FCheckpoint Factions;
    UMythicTerritoryGrid::FCheckpoint Territory;
    UMythicSchemeEngine::FCheckpoint Schemes;
    TStrongObjectPtr<UMythicPersistentNPCRegistry> Identity;
    UMythicSettlementRegistry::FCheckpoint Settlements;
    UMythicPartySubsystem::FCheckpoint Party;
    UMythicDesignerSpawnerRegistry::FCheckpoint Placements;
    const UMythicLivingWorldSubsystem &Living;
    const uint64 PreparedRun = Living.SimulationRun;
    FSimulationEpoch Epoch;
    FMythicWeatherSimulation::FCheckpoint Weather;
    FMythicPlayerResourceDeltas::FCheckpoint PlayerEconomy;
    FMythicConditionCheckpoint Conditions;
    FSections Sections;
};

TSharedPtr<FMythicLivingWorldCapture> UMythicLivingWorldSubsystem::CaptureLivingWorld() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPersistence_GatherLivingWorld);
    check(IsInGameThread());
    UWorld *World = SimulationWorld.Get();
    const auto *Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    if (bReplacingCheckpoint || !Clock || !WeatherSimulation || World->GetNetMode() == NM_Client) {
        return nullptr;
    }
    for (TActorIterator<AMythicDesignerSpawner> It(World); It; ++It) {
        It->SnapshotLivingPlacements();
    }
    for (TActorIterator<AMythicNPCCharacter> It(World); It; ++It) {
        if (!It->ArchiveResidentInventory()) {
            return nullptr;
        }
    }

    if (SimThread) SimThread->FinishDispatchedWork();
    if (SimThread && SimThread->FlushPopulationCommands()) {
        OnSimCommitted(false, SimulationRun);
    }
    FSaveFrame Frame(*this);
    Frame.Epoch.WorldTime = Clock->GetWorldTime();
    Frame.Epoch.NextTick = SimThread ? SimThread->GetNextTickTime()
                                     : Frame.Epoch.WorldTime + GetDefault<UMythicClockSettings>()->SimulationInterval();
    Frame.Epoch.bPaused = Clock->IsPaused();
    WeatherSimulation->Capture(Frame.Weather);
    if (PlayerResourceDeltas) PlayerResourceDeltas->Capture(Frame.PlayerEconomy);
    auto Captured = MakeShared<FMythicLivingWorldCapture>();
    if (!Frame.Write(*Captured)) return nullptr;
    return Captured;
}

void UMythicLivingWorldSubsystem::SaveLivingWorld(FArchive &Ar) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicLivingWorld_Save);
    if (!Ar.IsSaving() || Ar.IsError()) {
        Ar.SetError();
        return;
    }
    const auto Captured = CaptureLivingWorld();
    if (!Captured || !Captured->Serialize(Ar)) Ar.SetError();
}

void UMythicLivingWorldSubsystem::LoadLivingWorld(FMemoryReader &Ar) {
    FName Diagnostic;
    FSaveFrame Frame(*this);
    if (!Frame.Preflight(Ar, Diagnostic)) {
        UE_LOG(LogMythLivingWorld, Error, TEXT("Living World load refused: %s"), *Diagnostic.ToString());
        return;
    }
    if (!InstallLivingWorld(Frame)) Ar.SetError();
}

TSharedPtr<UMythicLivingWorldSubsystem::FSaveFrame> UMythicLivingWorldSubsystem::PrepareLivingWorld(
    const TArray<uint8> &Blob, FName &OutDiagnostic) const {
    FMemoryReader Reader(Blob, true);
    auto Frame = MakeShared<FSaveFrame>(*this);
    if (!Frame->Preflight(Reader, OutDiagnostic)) return nullptr;
    return Frame;
}

bool UMythicLivingWorldSubsystem::InstallLivingWorld(FSaveFrame &Frame) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicLivingWorld_Load);
    auto *Clock = SimulationWorld.IsValid() ? SimulationWorld->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    if (bReplacingCheckpoint || !Clock || !WeatherSimulation || !Frame.bReady || &Frame.Living != this
        || Frame.PreparedWorld != SimulationWorld || Frame.PreparedAt != GFrameCounter || Frame.PreparedRun != SimulationRun
        || !PersistentNPCRegistry->CanReplaceCheckpoint()) return false;
    // Stopping the worker retires every other frame from this run before callbacks can start a new one.
    TGuardValue<bool> Replacing(bReplacingCheckpoint, true);
    Frame.bReady = false;
    const bool bRestartSimulation = SimThread.IsValid() && SimThread->IsRunning();
    StopSimulation();
    // Revoke recognition before any canonical mapping changes under a viewer.
    for (const auto &Viewer : Frame.Viewers) {
        if (auto *Knowledge = Viewer.Get()) Knowledge->AuthorityClearRecognitionBindings();
    }
    BeginEntityIdentityRestoreBarrier();
    ClearConditionDeadlines();
    Clock->Restore(Frame.Epoch.WorldTime, Frame.Epoch.bPaused);
    WeatherSimulation->Restore(Frame.Weather);
    if (!PlayerResourceDeltas) PlayerResourceDeltas = MakeUnique<FMythicPlayerResourceDeltas>();
    PlayerResourceDeltas->Install(Frame.PlayerEconomy);
    // Party and placement restore may create their Mass rows during installation.
    DetachedConditions = MoveTemp(Frame.Conditions);
    for (const auto &Row : DetachedConditions.Rows) {
        if (Row.Subject.GetDomain() == EMythicEntityDomain::LivingWorld) ArmConditionDeadline({}, Row);
    }
    if (!Frame.Install() || !CompleteEntityIdentityRestoreBarrier()) {
        UE_LOG(LogMythLivingWorld, Error, TEXT("Living World identity publication failed."));
        return false;
    }
    // Restoration can run before or after login. Equipment grants are present for every player with a loaded claim.
    bool bRestoredPlayers = true;
    const auto *Saves = GetGameInstance()->GetSubsystem<UMythicSaveGameSubsystem>();
    for (const auto &Viewer : Frame.Viewers) {
        const auto *Knowledge = Viewer.Get();
        auto *Player = Knowledge ? LoadedConditionPlayer(Saves, Cast<APlayerState>(Knowledge->GetOwner())) : nullptr;
        if (Player) bRestoredPlayers &= RestorePlayerCondition(*Player);
    }
    CausalFabric->BindWorld(GetWorld());
    AdoptWeather();
    if (auto *Chronicle = GetGameInstance()->GetSubsystem<UMythicWorldChronicleSubsystem>()) {
        Chronicle->OnRecordRestored();
    }
    if (bRestartSimulation) StartSimulation(Frame.Epoch.NextTick);
    if (!bRestoredPlayers) return false;
    UE_LOG(LogMythLivingWorld, Log, TEXT("Living World state loaded successfully."));
    return true;
}

bool UMythicLivingWorldSubsystem::PreflightLoadLivingWorld(const TArray<uint8> &Blob, FName &OutDiagnostic) const {
    return PrepareLivingWorld(Blob, OutDiagnostic).IsValid();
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
