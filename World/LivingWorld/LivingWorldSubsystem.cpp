#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Simulation/MythicWeatherSimulation.h"
#include "Mass/MythicNpcAgent.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Effects/MythicRestoreCondition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "World/Entity/IMythicPresentableEntity.h"
#include "MassMovementFragments.h"
#include "MassCommonFragments.h"
#include "Replication/MythicNpcReplication.h"
#include "Replication/MythicMassViewers.h"
#include "MassEntityView.h"
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Chronicle/MythicWorldChronicleSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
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
#include "AI/NPCs/NPCDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/Spawn/MythicDesignerSpawner.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "AI/Party/PartySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Itemization/MythicLootSettings.h"
#include "Itemization/Inventory/InventoryProfile.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "World/Entity/MythicEntityViewerKnowledgeComponent.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicCombatContactProxySubsystem.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicMassWildlife.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/MythicNpcTemplates.h"
#include "MassSignalSubsystem.h"
#include "MassSpawnerSubsystem.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Debug/MythicLivingWorldDecisionHistory.h"
#include "Mass/Processors/CreatureEcologyProcessor.h"
#include "Mass/Processors/TravelerSpawnerProcessor.h"
#include "MassEntitySubsystem.h"
#include "MassEntityQuery.h"
#include "MassExecutionContext.h"
#include "Algo/Count.h"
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

UMythicLivingWorldSubsystem::~UMythicLivingWorldSubsystem() {
    StopSimulation();
}

void UMythicLivingWorldSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Collection.InitializeDependency<UMythicClockSubsystem>();
    Super::Initialize(Collection);

    UE_LOG(LogMythLivingWorld, Log, TEXT("Living World Subsystem initializing..."));

    WeatherView = Collection.InitializeDependency<UMythicWeatherViewSubsystem>();
    if (!LoadSettings() || !WeatherView || !WeatherView->GetCatalog().Num()) {
        UE_LOG(LogMythLivingWorld, Error, TEXT("Failed to load Living World settings. System will not start."));
        return;
    }

    Collection.InitializeDependency<UMythicNpcReplicationSubsystem>();
    if (!Collection.InitializeDependency<UMassSignalSubsystem>() || !Collection.InitializeDependency<UMassSpawnerSubsystem>()) return;
    if (!LoadSpawnCatalog()) return;
    InitializeSharedData();
}

bool UMythicLivingWorldSubsystem::PrepareWorld() {
    UWorld *World = GetWorld();
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock || !TerritoryConfig || !FactionDB || !TerritoryGrid || !CausalFabric || SimulationWorld.IsValid()) {
        return false;
    }
    // A listen host still looks standalone during subsystem initialization. Mass would cache a template without replication.
    if (!MythicPedFactory::PrepareTemplates(*World)) return false;
    SimulationWorld = World;
    FirstSimulationTick = Clock->GetWorldTime() + GetDefault<UMythicClockSettings>()->SimulationInterval();
    CausalFabric->BindWorld(World);
    const uint32 Seed = HashCombineFast(TerritoryConfig->BiomeWorldSeed, GetTypeHash(GetDefault<UMythicClockSettings>()->CalendarStart.GetTicks()));
    WeatherSimulation = MakePimpl<FMythicWeatherSimulation>(WeatherView->GetCatalog(), Seed, Clock->GetWorldTime());
    NpcInventory = UMythicLootSettings::Get().NpcInventory.LoadSynchronous();
    return true;
}

bool UMythicLivingWorldSubsystem::StartPreparedWorld() {
    UWorld *World = SimulationWorld.Get();
    if (!World || World->bIsTearingDown || SimThread) return false;
    Replicator = World->SpawnActor<AMythicLivingWorldReplicator>();
    if (!Replicator) return false;
    if (!AdoptWeather()) Replicator->PublishWeather(WeatherView->GetProjection());
    Replicator->SyncProxies(this);
    WarmEmbodimentPools();
    StartSimulation(FirstSimulationTick);
    return IsSystemActive();
}

void UMythicLivingWorldSubsystem::OnWorldEndPlay(UWorld &InWorld) {
    ReleaseWorld();
    Super::OnWorldEndPlay(InWorld);
}

void UMythicLivingWorldSubsystem::PreDeinitialize() {
    // Travel can cancel an asynchronous restore before EndPlay runs.
    ReleaseWorld();
    Super::PreDeinitialize();
}

void UMythicLivingWorldSubsystem::ReleaseWorld() {
    if (!SimulationWorld.IsValid() && !SimThread) return;
    StopSimulation();
    if (SettlementRegistry) {
        SettlementRegistry->DetachForTravel();
    }
    if (CausalFabric) {
        CausalFabric->BindWorld(nullptr);
    }
    SocialGraph->ResetForLivingWorldRestore();
    ClearConditionDeadlines();
    ResetHusks();
    IdleHusks.Reset();
    SimulationWorld.Reset();
    EmbodiedActors.Reset();
    BodyStatusSpills.Reset();
    EmbodimentPool.Reset();
    PooledCreatures = 0;
    Replicator = nullptr;
}

void UMythicLivingWorldSubsystem::WarmEmbodimentPools() {
    const auto &Population = UMythicPopulationSettings::Get();
    if (!Population.EmbodimentPool.bEnableEmbodimentPooling || Population.EmbodimentPool.EmbodimentPoolWarmCount <= 0) {
        return;
    }

    WarmHusks(Population.EmbodimentPool.EmbodimentPoolWarmCount);
    WarmEmbodimentPool(GetRoleBodyClass(), Population.EmbodimentPool.EmbodimentPoolWarmCount);
}

bool UMythicLivingWorldSubsystem::LoadSpawnCatalog() {
    const auto& Catalog = MythicPedFactory::GetKinds();
    Kinds = &Catalog;
    UE_LOG(LogMythLivingWorld, Log, TEXT("%s"), *Catalog.Report());
    if (!Catalog.Errors.IsEmpty()) {
        for (const auto& Error : Catalog.Errors) UE_LOG(LogMythLivingWorld, Error, TEXT("%s"), *Error);
        return false;
    }
    FactionConfig = UMythicWorldSimulationSettings::Get().FactionSettings.LoadSynchronous();
    const auto& Compiled = GetRoleCatalog();
    UE_LOG(LogMythLivingWorld, Log, TEXT("%s"), *Compiled.Report());
    if (!Compiled.Errors.IsEmpty()) {
        for (const auto& Error : Compiled.Errors) UE_LOG(LogMythLivingWorld, Error, TEXT("%s"), *Error);
        return false;
    }
    RoleBodyClass = Catalog.LoadRoleBody();
    if (!RoleBodyClass) {
        UE_LOG(LogMythLivingWorld, Error, TEXT("Role kind needs a combat-ready body."));
        return false;
    }
    return true;
}

const FMythicCreatureSpeciesRow *UMythicLivingWorldSubsystem::FindCreatureSpecies(uint8 SpeciesId) const {
    return Kinds->Species.FindRef(SpeciesId);
}

const FMythicCreatureSpeciesRow *UMythicLivingWorldSubsystem::FindCreatureSpecies(FGameplayTag SpeciesTag) const {
    return FindCreatureSpecies(Kinds->SpeciesIds.FindRef(SpeciesTag));
}

uint16 UMythicLivingWorldSubsystem::AllocateCreaturePackId() {
    const uint16 PackId = NextCreaturePackId++;
    if (NextCreaturePackId == 0) {
        NextCreaturePackId = 1;
    }
    return PackId;
}

const FMythicCreaturePresentationRow *UMythicLivingWorldSubsystem::FindCreaturePresentation(uint8 SpeciesId) const {
    return Kinds->Presentation.FindRef(SpeciesId);
}

static FMythicConditionFragment *FindBodyCondition(const FMassEntityView &View, const FMythicEntityId &Expected) {
    const auto *Identity = View.GetFragmentDataPtr<FMythicIdentityFragment>();
    if (!Expected.IsValid() || !Identity || Identity->GetEntityId() != Expected || View.HasTag<FMythicDeadTag>()) return nullptr;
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
    const auto *Actor = FindEmbodiedActor(View.GetEntity());
    const auto *Husk = FindHusk(View.GetEntity());
    if (Actor || Husk) {
        const auto *ASC = Actor ? LivingBodyASC(*Actor, Expected) : Husk->GetEntityId() == Expected ? &Husk->Abilities() : nullptr;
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
        const auto Needs = FMythicMetabolism::Initial(Expected, Creature && Kinds->KindRelations.HuntsSource(Creature->SpeciesId));
        Hunger = Needs.Hunger(Elapsed);
        Thirst = Needs.Thirst(Elapsed);
    }
    return true;
}

FMythicNpcEcologyState UMythicLivingWorldSubsystem::ReadCreatureEcology(const AMythicCreatureCharacter &Actor) const {
    FMythicNpcEcologyState State;
    State.Aggression = Actor.GetCurrentAggression();
    const UWorld *World = Actor.GetWorld();
    const auto &Expected = Actor.GetNPCDataRef().EntityId;
    const auto *ASC = LivingBodyASC(Actor, Expected);
    const auto *Survival = ASC ? ASC->GetSet<UMythicAttributeSet_Survival>() : nullptr;
    if (!Survival || !World || World != GetWorld()) return State;
    const auto Entity = Actor.GetMassSource();
    if (!Entity.IsSet() || FindEmbodiedActor(Entity) != &Actor || !FindBodyCondition(*GetWorld(), Entity, Expected)) return State;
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
            Creature->BaseAggression, State.bNearHome, UMythicPopulationSettings::Get().Ecology.TerritorialAggressionBoost);
    }
    return State;
}

bool UMythicLivingWorldSubsystem::RecordPredation(AMythicNpcHusk& Predator, const FMythicEntityId& Expected, FGameplayTag Prey) {
    if (!Expected.IsValid() || Predator.GetEntityId() != Expected || FindHusk(Predator.GetMassSource()) != &Predator
        || Predator.Health().IsDead()) return false;
    const auto& Matrix = GetKindRelations();
    if (Matrix.Get(Matrix.Find(Predator.GetKind()), Matrix.Find(Prey)).Predation <= 0.f) return false;
    auto& ASC = Predator.Abilities();
    const FGameplayEffectSpec Meal(GetDefault<UMythicGE_PredationMeal>(), ASC.MakeEffectContext(), 1.f);
    return ASC.ApplyGameplayEffectSpecToSelf(Meal).WasSuccessfullyApplied();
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
                if (Identity && Identity->GetEntityId() == VictimId && Creature && Creature->PackId != 0) {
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
    const auto *Rows = Kinds->Wild.Find(Biome);
    return Rows ? TConstArrayView<const FMythicCreatureSpeciesRow *>(*Rows) : TConstArrayView<const FMythicCreatureSpeciesRow *>();
}

void UMythicLivingWorldSubsystem::Deinitialize() {
    UE_LOG(LogMythLivingWorld, Log, TEXT("Living World Subsystem deinitializing..."));

    ReleaseWorld();
    RoleBodyClass = nullptr;

    CausalFabric = nullptr;
    FactionDB = nullptr;
    TerritoryGrid = nullptr;
    SettlementRegistry = nullptr;
    SocialGraph = nullptr;
    SchemeEngine = nullptr;
    FactionConfig = nullptr;
    TerritoryConfig = nullptr;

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
    return Identity ? FMythicLivingWorldDecisionHistory::Find(*World, Identity->GetEntityId()) : nullptr;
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
        if (const auto* Contacts = UWorld::GetSubsystem<UMythicCombatContactProxySubsystem>(Actor->GetWorld())) {
            Contacts->BindNpcMovement(*Actor);
        }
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


AMythicNpcHusk *UMythicLivingWorldSubsystem::FindHusk(FMassEntityHandle Entity) const {
    const auto *Active = ActiveHusks.Find(Entity);
    return Active ? Active->Body.Get() : nullptr;
}

void UMythicLivingWorldSubsystem::RefreshCombatScaling() {
    for (const auto &Row : EmbodiedActors) {
        if (auto *Body = Row.Value.Get()) Body->RefreshCombatScaling();
    }
    for (const auto &Row : ActiveHusks) {
        if (auto *Body = Row.Value.Body.Get()) Body->RefreshCombatScaling();
    }
}

AMythicNpcHusk *UMythicLivingWorldSubsystem::SpawnHusk(const UMythicNpcKindDefinition &Profile, bool bUnarmed) {
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    auto *Body = GetWorld()->SpawnActor<AMythicNpcHusk>(Params);
    if (Body) Body->Prepare(Profile, bUnarmed);
    return Body;
}

void UMythicLivingWorldSubsystem::WarmHusks(int32 Count) {
    const int32 Limit = UMythicPopulationSettings::Get().EmbodimentPool.HuskLimit(GetWorld()->GetNetMode());
    ActiveHusks.Reserve(Limit);
    IdleHusks.Reserve(Limit);
    // A pooled ASC keeps its granted ability when a different kind has the same attack.
    TSet<const UClass*> Ready;
    for (const auto& Entry : Kinds->Definitions) {
        const auto& Profile = *Entry.Get();
        for (const bool bUnarmed : {false, true}) {
            if (bUnarmed && &Profile != Kinds->RoleKind) continue;
            const auto* Ability = bUnarmed ? nullptr : Profile.Body.Attack.Get();
            if (Ready.Contains(Ability)) continue;
            Ready.Add(Ability);
            for (int32 Index = 0; Index < Count && NumHusks() < Limit; ++Index) {
                auto *Body = SpawnHusk(Profile, bUnarmed);
                if (!Body) return;
                IdleHusks.Add(Body);
            }
        }
    }
}

void UMythicLivingWorldSubsystem::ResetHusks() {
    TGuardValue<bool> Changing(bChangingHusks, true);
    PendingHusks.Reset();
    for (const auto &Entry : ActiveHusks) {
        if (auto *Body = Entry.Value.Body.Get()) {
            Body->Park();
            IdleHusks.Add(Body);
        }
    }
    ActiveHusks.Reset();
    ViewerHusks.Reset();
    bSortHusks = false;
    HuskOrder.Reset();
    MotionHusks.Reset();
    LastHuskMotion = -1.;
    RetiringHusks.Reset();
    HuskCycles = 0;
}

AMythicNpcHusk *UMythicLivingWorldSubsystem::TakeHusk(const UMythicNpcKindDefinition &Profile, bool bUnarmed) {
    const auto* Attack = bUnarmed ? nullptr : Profile.Body.Attack.Get();
    for (int32 Index = IdleHusks.Num() - 1; Index >= 0; --Index) {
        auto *Body = IdleHusks[Index].Get();
        if (Body && Body->GetAttackClass() != Attack) continue;
        IdleHusks.RemoveAtSwap(Index, EAllowShrinking::No);
        if (Body) {
            if (Body->GetProfile() != &Profile || Body->bCivilian != bUnarmed) Body->Prepare(Profile, bUnarmed);
            return Body;
        }
    }
    const int32 Limit = UMythicPopulationSettings::Get().EmbodimentPool.HuskLimit(GetWorld()->GetNetMode());
    if (NumHusks() < Limit) return SpawnHusk(Profile, bUnarmed);
    if (IdleHusks.IsEmpty()) return nullptr;
    auto *Body = IdleHusks.Pop(EAllowShrinking::No).Get();
    Body->Prepare(Profile, bUnarmed);
    return Body;
}

void UMythicLivingWorldSubsystem::UnchargeHusk(FMassViewerHandle Viewer) {
    if (Viewer.IsValid() && --ViewerHusks.FindChecked(Viewer) == 0) ViewerHusks.Remove(Viewer);
}

bool UMythicLivingWorldSubsystem::MakeHuskRoom(const FHuskRequest &Request, bool bTransfer) {
    const auto &Caps = UMythicPopulationSettings::Get().EmbodimentPool;
    const bool bLocal = Request.Viewer.IsValid() && ViewerHusks.FindRef(Request.Viewer) >= Caps.HusksPerPlayer;
    if (!bLocal && (bTransfer || ActiveHusks.Num() < Caps.HuskLimit(GetWorld()->GetNetMode()))) return true;
    FMassEntityHandle Farthest;
    double Distance = -1.;
    for (const auto &Entry : ActiveHusks) {
        const auto &Lease = Entry.Value;
        if ((bLocal && Lease.Viewer != Request.Viewer) || Lease.DistanceSquared <= Distance
            || Lease.HitFrame == GFrameCounter) continue;
        const auto *Body = Lease.Body.Get();
        if (!Body || !Body->CanRelease()) continue;
        if (Request.Priority == EMythicHuskDemand::Effect && Lease.DistanceSquared <= Request.DistanceSquared) continue;
        Farthest = Entry.Key;
        Distance = Lease.DistanceSquared;
    }
    return Farthest.IsSet() && ReleaseHusk(Farthest);
}

AMythicNpcHusk *UMythicLivingWorldSubsystem::AdmitHusk(FMassEntityHandle Entity, const FHuskRequest &Request, bool bDeadline) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPopulation_AdmitHusk);
    UWorld *World = SimulationWorld.Get();
    if (!World || bChangingHusks || bReplacingCheckpoint || FindEmbodiedActor(Entity) || FindHusk(Entity)) return nullptr;
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    const auto *Cadence = GetDefault<UMythicClockSettings>()->HuskCadence();
    if (!Mass || !Mass->GetEntityManager().IsEntityValid(Entity) || !Cadence || World->GetNetMode() == NM_Client) return nullptr;
    if (HuskFrame != GFrameCounter) {
        HuskFrame = GFrameCounter;
        HuskCycles = 0;
    }
    const uint64 Started = FPlatformTime::Cycles64();
    ON_SCOPE_EXIT { HuskCycles += FPlatformTime::Cycles64() - Started; };
    TGuardValue<bool> Changing(bChangingHusks, true);
    const FMassEntityView View(Mass->GetEntityManager(), Entity);
    auto *Row = FindBodyCondition(View, Request.Expected);
    if (!Row) return nullptr;
    const auto &Identity = View.GetFragmentData<FMythicIdentityFragment>();
    const auto *Origin = MythicPedFactory::ResolveOrigin(*this, Identity);
    const auto *KindRow = View.GetFragmentDataPtr<FMythicCreatureFragment>();
    const uint8 Index = KindRow ? KindRow->SpeciesId : 0;
    const auto *Profile = FindKind(Identity.GetKindTag());
    if (!Profile || !Origin) return nullptr;
    const auto *Position = View.GetFragmentDataPtr<FTransformFragment>();
    if (!Position && !bDeadline) return nullptr;
    const FTransform Transform = Position ? Position->GetTransform() :
        FTransform(Identity.bHasSpawnOverride ? Identity.SpawnOverridePos : TerritoryGrid->CellToWorld(Identity.Cell));
    const FMythicEmbodimentRole Setup(*this, View, Identity, Origin->CombatLevel);
    if (Setup.bWaitingForItems) return nullptr;
    AttachBodyCondition(Entity, Request.Expected, *Row);
    FMythicCondition Saved;
    if (!ReadBodyCondition(Entity, Request.Expected, Saved) || !MakeHuskRoom(Request)) return nullptr;
    auto *Body = TakeHusk(*Profile, Setup.bUnarmedCivilian);
    if (!Body) return nullptr;
    if (Setup.bDebugHumanoid) ResolveTemporaryPedInventory(Request.Expected, Identity.GetRoleTag());
    const auto *Capsule = View.GetFragmentDataPtr<FMythicCombatCapsuleFragment>();
    const auto *Look = View.GetFragmentDataPtr<FMythicNpcAnimationFragment>();
    Body->BodyScale = Look ? Look->Scale : Profile->Body.Scale;
    Body->CenterHeight = Capsule ? Capsule->CenterHeightOffset : 0.f;
    const auto *Post = View.GetFragmentDataPtr<FMythicPlacementFragment>();
    const auto *Named = Post && Post->NamedType.IsValid() ? GetRoleCatalog().FindNamed(Post->NamedType) : nullptr;
    const bool bBound = Body->Bind(Entity, Identity, Index, Setup.CombatLevel, Transform, Saved, Setup.bEquipResident,
        Named && Named->bPracticeTarget);
    if (!bBound || (bDeadline && !Body->Abilities().IsStatusPulseDue()) || !CompleteConditionTransfer(Entity, Request.Expected)) {
        Body->Park();
        IdleHusks.Add(Body);
        if (auto *Before = FindBodyCondition(*World, Entity, Request.Expected)) Before->Values.Life = Saved.Life;
        return nullptr;
    }
    const double Until = UMythicClockSubsystem::Now(*World) + Cadence->IntervalSeconds;
    if (Request.Viewer.IsValid()) ++ViewerHusks.FindOrAdd(Request.Viewer);
    ActiveHusks.Add(Entity, {Body, Until, Request.DistanceSquared, Request.Viewer,
        Request.Priority == EMythicHuskDemand::Hit || Request.Priority == EMythicHuskDemand::Strike ? GFrameCounter : 0});
    if (!bDeadline) {
        if (auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>()) Views->Publish(Mass->GetMutableEntityManager(), *this, Entity);
    }
    PendingHusks.Remove(Entity);
    return Body;
}

bool UMythicLivingWorldSubsystem::ReleaseHusk(FMassEntityHandle Entity, bool bDiscard) {
    const auto *Lease = ActiveHusks.Find(Entity);
    if (!Lease) return true;
    auto *Body = Lease->Body.Get();
    if (!Body) {
        UnchargeHusk(Lease->Viewer);
        ActiveHusks.Remove(Entity);
        return true;
    }
    TGuardValue<bool> Changing(bChangingHusks, true);
    if (!bDiscard && !Body->Health().IsDead()) {
        if (!Body->CanRelease()) return false;
        FMythicCondition Saved;
        Saved.Subject = Body->GetEntityId();
        if (!Saved.Capture(Body->Abilities())) return false;
        auto *Row = FindBodyCondition(*GetWorld(), Entity, Saved.Subject);
        if (!Row || Row->StatusSpill != INDEX_NONE || FindHusk(Entity) != Body) return false;
        if (!Body->Equipment.Release(true)) return false;
        StoreBodyCondition(Entity, *Row, MoveTemp(Saved));
    } else if (!Body->Equipment.Release(!bDiscard)) {
        return false;
    }
    UnchargeHusk(Lease->Viewer);
    ActiveHusks.Remove(Entity);
    Body->Park();
    IdleHusks.Add(Body);
    return true;
}

AMythicNpcHusk *UMythicLivingWorldSubsystem::ClaimHit(FMassEntityHandle Entity, const FMythicEntityId &Expected) {
    if (bChangingHusks || !Expected.IsValid()) return nullptr;
    if (auto *Lease = ActiveHusks.Find(Entity)) {
        auto *Body = Lease->Body.Get();
        if (!Body || Body->GetEntityId() != Expected || Body->Health().IsDead()) return nullptr;
        Lease->HitFrame = GFrameCounter;
        return Body;
    }
    auto *World = SimulationWorld.Get();
    const auto *Mass = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
    if (!Mass || !Mass->GetEntityManager().IsEntityValid(Entity)) return nullptr;
    const auto *Position = Mass->GetEntityManager().GetFragmentDataPtr<FTransformFragment>(Entity);
    if (!Position) return nullptr;
    int32 Viewer = INDEX_NONE;
    const auto &Viewers = FMythicMassViewers::Read(*World);
    const double Distance = Viewers.NearestSquared(Position->GetTransform().GetLocation(), 0., &Viewer);
    const auto Handle = Viewers.All().IsValidIndex(Viewer) ? Viewers.All()[Viewer].Handle : FMassViewerHandle{};
    return AdmitHusk(Entity, {Expected, Distance, Handle, EMythicHuskDemand::Hit});
}

bool UMythicLivingWorldSubsystem::RequestHusk(FMassEntityHandle Entity, const FMythicEntityId &Expected,
                                               EMythicHuskDemand Priority, FMassViewerHandle Viewer, double DistanceSquared, double Until) {
    if (bChangingHusks || !Expected.IsValid() || !Entity.IsSet() || !SimulationWorld.IsValid()
        || FindEmbodiedActor(Entity)) return false;
    if (auto *Lease = ActiveHusks.Find(Entity)) {
        auto *Body = Lease->Body.Get();
        if (!Body || Body->GetEntityId() != Expected || Body->Health().IsDead()) return false;
        if (Lease->Viewer != Viewer) {
            if (!MakeHuskRoom({Expected, DistanceSquared, Viewer, Priority}, true)) return false;
            UnchargeHusk(Lease->Viewer);
            if (Viewer.IsValid()) ++ViewerHusks.FindOrAdd(Viewer);
            Lease->Viewer = Viewer;
        }
        Lease->DistanceSquared = DistanceSquared;
        Lease->Until = Until;
        if (Priority == EMythicHuskDemand::Strike) Lease->HitFrame = GFrameCounter;
        return true;
    }
    auto &Request = PendingHusks.FindOrAdd(Entity);
    if (Request.Expected.IsValid() && Request.Expected != Expected) return false;
    Request = {Expected, DistanceSquared, Viewer, Priority, FMath::Min(Request.NeedBy, Until)};
    bSortHusks = true;
    return true;
}

void UMythicLivingWorldSubsystem::ServiceHusks(FMassEntityManager &Manager, double Now) {
    if (bChangingHusks || (ActiveHusks.IsEmpty() && PendingHusks.IsEmpty())) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPopulation_ServiceHusks);
    const auto Interval = GetDefault<UMythicCombatSettings>()->MovementSampleIntervalSeconds;
    const bool bSample = Interval > 0.f && (LastHuskMotion < 0. || Now < LastHuskMotion || Now - LastHuskMotion >= Interval);
    if (bSample) LastHuskMotion = Now;
    MotionHusks.Reset();
    RetiringHusks.Reset();
    for (const auto &Entry : ActiveHusks) {
        const auto &Lease = Entry.Value;
        auto *Body = Lease.Body.Get();
        if (!Body || !Manager.IsEntityValid(Entry.Key) || Body->Health().IsDead()) {
            RetiringHusks.Add(Entry.Key);
            continue;
        }
        const auto *Position = Manager.GetFragmentDataPtr<FTransformFragment>(Entry.Key);
        if (Position && !Body->GetActorTransform().Equals(Position->GetTransform())) {
            Body->SetActorTransform(Position->GetTransform());
        }
        if (Now > Lease.Until && Lease.HitFrame != GFrameCounter && Body->CanRelease()) RetiringHusks.Add(Entry.Key);
        else if (bSample && Position) MotionHusks.Add(Entry.Key);
    }
    for (const auto Entity : RetiringHusks) ReleaseHusk(Entity, !Manager.IsEntityValid(Entity));
    // GAS movement events can synchronously borrow or release a host. Finish walking the lease map first.
    for (const auto Entity : MotionHusks) {
        auto *Body = FindHusk(Entity);
        if (!Body || !Manager.IsEntityActive(Entity)) continue;
        if (const auto *Velocity = Manager.GetFragmentDataPtr<FMassVelocityFragment>(Entity)) {
            Body->Health().SampleMovement(Body->GetActorLocation(), Velocity->Value, false);
        }
    }
    if (PendingHusks.IsEmpty()) return;
    if (bSortHusks) {
        HuskOrder.Reset();
        PendingHusks.GenerateKeyArray(HuskOrder);
        HuskOrder.Sort([this](FMassEntityHandle A, FMassEntityHandle B) {
            const auto &Left = PendingHusks.FindChecked(A);
            const auto &Right = PendingHusks.FindChecked(B);
            if (Left.Priority != Right.Priority) return Left.Priority > Right.Priority;
            if (Left.NeedBy != Right.NeedBy) return Left.NeedBy > Right.NeedBy;
            if (Left.DistanceSquared != Right.DistanceSquared) return Left.DistanceSquared > Right.DistanceSquared;
            return A.AsNumber() > B.AsNumber();
        });
        bSortHusks = false;
    }
    const auto *Cadence = GetDefault<UMythicClockSettings>()->HuskCadence();
    const double Budget = FTimespan::FromMicroseconds(Cadence->BudgetFor(GetWorld()->GetNetMode())).GetTotalSeconds();
    while (!HuskOrder.IsEmpty()) {
        const auto Entity = HuskOrder.Last();
        const auto *Next = PendingHusks.Find(Entity);
        // Only preparation can wait. Renewing a reservation cannot push back its first deadline.
        if (Next && Next->Priority == EMythicHuskDemand::Approach && Now < Next->NeedBy
            && HuskFrame == GFrameCounter && FPlatformTime::ToSeconds64(HuskCycles) >= Budget) break;
        HuskOrder.Pop(EAllowShrinking::No);
        if (!Next) continue;
        const FHuskRequest Request = *Next;
        if (!AdmitHusk(Entity, Request)) PendingHusks.Remove(Entity);
    }
}

static AMythicNPCCharacter *SpawnMassBody(UWorld &World, UClass *ActorClass, const FVector &Loc, const FRotator &Rot) {
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    SpawnInfo.CustomPreSpawnInitialization = [](AActor *Actor) {
        CastChecked<AMythicNPCCharacter>(Actor)->ConfigureMassEmbodimentSpawn();
    };
    return World.SpawnActor<AMythicNPCCharacter>(ActorClass, Loc, Rot, SpawnInfo);
}

bool UMythicLivingWorldSubsystem::HasAgentBody(FMassEntityHandle Entity) const {
    if (HasHuskDemand(Entity)) return true;
    // The same body stays on screen when a fight ends and its GAS host returns to the pool.
    const auto *Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    return Views && Views->Find(Entity);
}

AMythicNPCCharacter *UMythicLivingWorldSubsystem::AcquireEmbodiedActor(
    FMassEntityHandle Entity, UClass *ActorClass, const FVector &Loc, const FRotator &Rot) {
    if (HasAgentBody(Entity)) return nullptr;
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client || !ActorClass || !ActorClass->IsChildOf(AMythicNPCCharacter::StaticClass())) {
        return nullptr;
    }
    const auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || !Mass->GetEntityManager().IsEntityValid(Entity)) return nullptr;
    const FMassEntityView View(Mass->GetEntityManager(), Entity);
    const auto *Identity = View.GetFragmentDataPtr<FMythicIdentityFragment>();
    if (!Identity || !Identity->GetEntityId().IsValid() || View.HasTag<FMythicDeadTag>()
        || !View.GetFragmentDataPtr<FMythicConditionFragment>()) return nullptr;
    const auto* Origin = MythicPedFactory::ResolveOrigin(*this, *Identity);
    if (!Origin) return nullptr;
    FMythicEmbodimentRole Role(*this, View, *Identity, Origin->CombatLevel);
    if (Role.bWaitingForItems) return nullptr;

    AMythicNPCCharacter *Body = nullptr;
    const auto &PoolConfig = UMythicPopulationSettings::Get().EmbodimentPool;
    if (PoolConfig.bEnableEmbodimentPooling && PoolConfig.EmbodimentPoolMaxPerClass > 0) {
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
        const bool bReplicate = ActorClass->GetDefaultObject<AMythicNPCCharacter>()->GetIsReplicated();
        if (Body->GetIsReplicated() != bReplicate) Body->SetReplicates(bReplicate);
        Body->SetActorLocationAndRotation(Loc, Rot, false, nullptr, ETeleportType::TeleportPhysics);
    } else {
        Body = SpawnMassBody(*World, ActorClass, Loc, Rot);
    }
    if (IsValid(Body)) {
        Body->PrepareForEmbodiment();
        Body->InitializeEmbodiment(FMassEntityView(Mass->GetEntityManager(), Entity), Role);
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

    const auto &PoolConfig = UMythicPopulationSettings::Get().EmbodimentPool;
    if (PoolConfig.bEnableEmbodimentPooling && PoolConfig.EmbodimentPoolMaxPerClass > 0) {
        const bool bCreature = Actor.IsA<AMythicCreatureCharacter>();
        if (bCreature && PooledCreatures >= UMythicPopulationSettings::Get().SpeciesBodiesPerPlayer) {
            for (auto &Entry : EmbodimentPool) {
                if (Entry.Key && Entry.Key->IsChildOf(AMythicCreatureCharacter::StaticClass())) {
                    PooledCreatures -= Entry.Value.DropStale();
                    if (PooledCreatures < UMythicPopulationSettings::Get().SpeciesBodiesPerPlayer) break;
                }
            }
        }

        FEmbodimentPool &Pool = EmbodimentPool.FindOrAdd(Actor.GetClass());
        if (Pool.Count >= PoolConfig.EmbodimentPoolMaxPerClass) {
            const int32 Removed = Pool.DropStale();
            if (bCreature) PooledCreatures -= Removed;
        }
        if (Pool.Count < PoolConfig.EmbodimentPoolMaxPerClass && (!bCreature || PooledCreatures < UMythicPopulationSettings::Get().SpeciesBodiesPerPlayer)) {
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
    if (PersistentNPCRegistry->FindResident(Id) || (DomesticPopulation && DomesticPopulation->Owns(Id))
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
    ASC->SettleDueCondition();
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
    const auto *Avatar = ASC ? ASC->GetAvatarActor() : nullptr;
    // GAS uses the PlayerState itself as the avatar until possession.
    if (!Avatar || Avatar == &Player) return true;
    if (ASC->GetOwnerActor() != &Player || Avatar != Player.GetPawn()) return false;
    FMythicCondition Saved;
    if (!DetachedConditions.Take(Id, Saved)) return false;
    if (Saved.Restore(*ASC)) return true;
    if (!DetachedConditions.BySubject.Contains(Id)) DetachedConditions.Add(Id) = MoveTemp(Saved);
    return false;
}

void UMythicLivingWorldSubsystem::SettleCheckpointConditions() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPersistence_SettleDueConditions);
    auto *World = SimulationWorld.Get();
    if (!World || World->GetNetMode() == NM_Client || bReplacingCheckpoint) return;
    const double Now = UMythicClockSubsystem::Now(*World);
    const auto *Saves = World->GetGameInstance()->GetSubsystem<UMythicSaveGameSubsystem>();
    // GAS can retire a body or trigger a drop. Finish the scan before dispatching any callbacks.
    TArray<TWeakObjectPtr<UMythicAbilitySystemComponent>> Due;
    const auto Collect = [&](UMythicAbilitySystemComponent *ASC) {
        if (ASC && ASC->HasDueCondition(Now)) Due.Add(ASC);
    };
    for (auto It = World->GetPlayerControllerIterator(); It; ++It) {
        auto *Controller = It->Get();
        const auto *Player = Controller ? LoadedConditionPlayer(Saves, Controller->PlayerState) : nullptr;
        if (Player && !DetachedConditions.BySubject.Contains(Player->GetPersistentEntityId())) {
            Collect(Player->GetMythicAbilitySystemComponent());
        }
    }
    for (const auto &Entry : EmbodiedActors) {
        const auto *Actor = Entry.Value.Get();
        if (Actor && !Actor->IsParkedInPool()) Collect(Cast<UMythicAbilitySystemComponent>(Actor->GetAbilitySystemComponent()));
    }
    for (const auto &Entry : ActiveHusks) {
        if (auto *Body = Entry.Value.Body.Get()) Collect(&Body->Abilities());
    }
    for (const auto &Entry : Due) {
        if (auto *ASC = Entry.Get()) ASC->SettleDueCondition();
    }
}

bool UMythicLivingWorldSubsystem::GatherConditions(FMythicConditionCheckpoint &Out, FString &Failure) const {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPersistence_GatherConditions);
    auto *World = SimulationWorld.Get();
    auto *Mass = World ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    if (!Mass || World->GetNetMode() == NM_Client) {
        Failure = TEXT("Conditions require authoritative Mass");
        return false;
    }
    const auto Reject = [&Failure](const FMythicEntityId &Id, const TCHAR *Reason) {
        Failure = FString::Printf(TEXT("Conditions %s %s"), *Id.ToDebugString(), Reason);
        return false;
    };
    const auto Capture = [&](const FMythicEntityId &Id, FMythicCondition &Saved, UMythicAbilitySystemComponent *ASC) {
        if (!ASC) return Reject(Id, TEXT("NoLiveBody"));
        FName Reason;
        return Saved.Capture(*ASC, &Reason) || Reject(Id, *Reason.ToString());
    };
    // A streamed-out resident can outlive its previous Mass allocation.
    for (const auto &Row : DetachedConditions.Rows) {
        if (Row.Subject.GetDomain() == EMythicEntityDomain::PlayerCharacter || IsRestorableSubject(Row.Subject)) {
            Out.Add(Row.Subject) = Row;
        }
    }
    const auto *Saves = GetWorld()->GetGameInstance()->GetSubsystem<UMythicSaveGameSubsystem>();
    for (auto It = World->GetPlayerControllerIterator(); It; ++It) {
        auto *Controller = It->Get();
        const auto *Player = Controller ? LoadedConditionPlayer(Saves, Controller->PlayerState) : nullptr;
        if (!Player) continue;
        const auto Id = Player->GetPersistentEntityId();
        if (DetachedConditions.BySubject.Contains(Id)) continue;
        auto *ASC = Player->GetMythicAbilitySystemComponent();
        if (!ASC || ASC->GetOwnerActor() != Player) continue;
        if (Out.BySubject.Contains(Id)) return Reject(Id, TEXT("DuplicatePlayer"));
        if (!Capture(Id, Out.Add(Id), ASC)) return false;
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
            const auto &Id = Identities[Index].GetEntityId();
            if (!IsRestorableSubject(Id)) continue;
            const auto Entity = Chunk.GetEntity(Index);
            if (Out.BySubject.Contains(Id)) {
                bComplete = Reject(Id, TEXT("DuplicateMassIdentity"));
                return;
            }
            auto &Saved = Out.Add(Id);
            if (auto *Actor = FindEmbodiedActor(Entity)) {
                bComplete = Capture(Id, Saved, LivingBodyASC(*Actor, Id));
            } else if (auto *Body = FindHusk(Entity)) {
                bComplete = Capture(Id, Saved, Body->GetEntityId() == Id ? &Body->Abilities() : nullptr);
            } else {
                const auto &Row = Conditions[Index];
                if (Row.Values.Subject.IsValid() && Row.Values.Subject != Id) {
                    bComplete = Reject(Id, TEXT("FragmentSubjectMismatch"));
                    return;
                }
                static_cast<FMythicConditionValues &>(Saved) = Row.Values;
                Saved.Subject = Id;
                if (Row.StatusSpill != INDEX_NONE) {
                    bComplete = BodyStatusSpills.IsValidIndex(Row.StatusSpill) && BodyStatusSpills[Row.StatusSpill].Entity == Entity;
                    if (!bComplete) {
                        Reject(Id, TEXT("StatusSpillOwnerMismatch"));
                        return;
                    }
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
    PendingHusks.Remove(Entity);
    if (auto *Body = FindHusk(Entity)) {
        const auto Id = Body->GetEntityId();
        if (!bReplacingCheckpoint && !Body->Health().IsDead() && IsRestorableSubject(Id)) {
            FMythicCondition Saved;
            Saved.Subject = Id;
            if (Saved.Capture(Body->Abilities())) {
                ArmConditionDeadline({}, Saved);
                DetachedConditions.Add(Id) = MoveTemp(Saved);
            }
        }
        ReleaseHusk(Entity, true);
        return;
    }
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
    Pending.Handle = Clock->ScheduleAt(FMath::Max(Earliest, Due.GetValue()),
        FSimpleDelegate::CreateUObject(this, &ThisClass::ResolveConditionDeadline, Saved.Subject, Pending.Generation));
}

void UMythicLivingWorldSubsystem::ResolveConditionDeadline(FMythicEntityId Id, uint64 Generation) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPopulation_ConditionDeadline);
    auto *World = SimulationWorld.Get();
    const auto *Pending = ConditionDeadlines.Find(Id);
    if (!World || World->GetNetMode() == NM_Client || !Pending || Pending->Generation != Generation) return;
    auto Entity = Pending->Entity;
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
        const auto Identity = MythicPedFactory::ProjectResident(*Record, *Resident, Resident->LastCell, GetRoleCatalog().Kind);
        Entity = MythicPedFactory::CreateBodyLink(Manager, Identity);
        if (!Entity.IsSet()) {
            Retry();
            return;
        }
        AttachBodyCondition(Entity, Id, Manager.GetFragmentDataChecked<FMythicConditionFragment>(Entity));
    }
    bool bKeepLink = false;
    ON_SCOPE_EXIT {
        if (bTemporary && !bKeepLink && Manager.IsEntityValid(Entity)) Manager.DestroyEntity(Entity);
    };
    ConditionDeadlines.Remove(Id);
    if (!Body) {
        if (FindEmbodiedActor(Entity) || FindHusk(Entity) || !FindBodyCondition(*World, Entity, Id)) return;
        Body = AdmitHusk(Entity, {Id}, true);
        if (!Body) {
            bKeepLink = true;
            Retry();
            return;
        }
        // Projection stops before the last pulse so GAS can decide mitigation, credit and drops.
        Body->Abilities().ExecuteDueStatusPulses();
    }
    if (FindHusk(Entity) != Body || Body->GetEntityId() != Id) return;
    if (!ReleaseHusk(Entity)) {
        bKeepLink = true;
        Retry();
    }
}

bool UMythicLivingWorldSubsystem::FreeBodyStatusSpill(FMassEntityHandle Entity, int32 Slot) {
    if (!BodyStatusSpills.IsValidIndex(Slot) || BodyStatusSpills[Slot].Entity != Entity) return false;
    BodyStatusSpills.RemoveAt(Slot);
    return true;
}

FMythicEncounterVitals UMythicLivingWorldSubsystem::ReadBodyVitals(
    FMassEntityHandle Entity, const FMythicConditionFragment &Row, double Now) const {
    const auto &Values = Row.Values;
    FMythicEncounterVitals Vitals;
    const double Elapsed = FMath::Max(0., Now - Values.WrittenAt);
    const auto *Spill = BodyStatusSpills.IsValidIndex(Row.StatusSpill) ? &BodyStatusSpills[Row.StatusSpill] : nullptr;
    if (Spill && Spill->Entity != Entity) Spill = nullptr;
    if (Values.MaxHealth > UE_SMALL_NUMBER) {
        // Use the same pulse order and rate changes as GAS restoration without copying stored effects.
        const float Health = Spill ? FMythicStatusProjection(Values, Spill->Groups, Spill->Recovery, Elapsed).Health
                                   : Values.Health.Read(Elapsed, Values.MaxHealth);
        Vitals.HealthFraction = Health / Values.MaxHealth;
    }
    if (Values.MaxStamina > UE_SMALL_NUMBER) {
        const float Recovered = Spill
            ? Spill->Recovery.Read(Values.Stamina, Elapsed, Values.MaxStamina, &FMythicRecovery::FChange::Stamina)
            : Values.Stamina.Read(Elapsed, Values.MaxStamina);
        Vitals.StaminaFraction = Recovered / Values.MaxStamina;
    }
    Vitals.Strain = MythicEncounter::DecayStrain(Values.Strain, Elapsed, MythicEncounter::GetTuning());
    Vitals.EffectivePressure = Values.EffectivePressure;
    return Vitals;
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
    if (HasAgentBody(Entity)) return false;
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
    if (!Actor->ActivatePreparedEmbodiment(&Saved) || !IsValid(Actor) || Actor->GetNPCDataRef().EntityId != Expected
        || Actor->GetMassSource() != Entity || !CompleteConditionTransfer(Entity, Expected)) return false;
    RegisterEmbodiedActor(Entity, Actor);
    return true;
}

bool UMythicLivingWorldSubsystem::CompleteConditionTransfer(FMassEntityHandle Entity, const FMythicEntityId &Expected) {
    auto *World = GetWorld();
    if (FindEmbodiedActor(Entity) || FindHusk(Entity)) return false;
    auto *Committed = FindBodyCondition(*World, Entity, Expected);
    if (!Committed) return false;
    if (Committed->StatusSpill != INDEX_NONE) {
        if (!FreeBodyStatusSpill(Entity, Committed->StatusSpill)) return false;
        Committed->StatusSpill = INDEX_NONE;
    }
    CancelConditionDeadline(Expected);
    const auto Life = Committed->Values.Life;
    Committed->Values = {};
    Committed->Values.Subject = Expected;
    Committed->Values.Life = Life;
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
        CurrentASC->SettleDueCondition();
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
    const auto &PoolConfig = UMythicPopulationSettings::Get().EmbodimentPool;
    if (!PoolConfig.bEnableEmbodimentPooling || PoolConfig.EmbodimentPoolMaxPerClass <= 0) {
        return;
    }
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return;
    }

    FEmbodimentPool &Pool = EmbodimentPool.FindOrAdd(ActorClass);
    Pool.DropStale();
    const int32 Target = FMath::Min(Count, PoolConfig.EmbodimentPoolMaxPerClass);
    for (int32 Index = Pool.Count; Index < Target; ++Index) {
        auto *Warmed = SpawnMassBody(*World, ActorClass, FVector::ZeroVector, FRotator::ZeroRotator);
        if (!Warmed) break;
        ParkEmbodiedActor(FMassEntityHandle(), *Warmed);
    }
}

bool UMythicLivingWorldSubsystem::SubmitWorldEvent(FMythicWorldEvent &Event, float *OutWitnessRadius, const FMythicDeathImpact *Death,
                                                  const FMythicWitnessClaim *Claim) {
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
    CausalFabric->Submit(Event, OutWitnessRadius, Death, 1.f, Claim);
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
    const auto *Saves = GetWorld()->GetGameInstance()->GetSubsystem<UMythicSaveGameSubsystem>();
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
        || (DomesticPopulation && DomesticPopulation->Owns(EntityId))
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

bool UMythicLivingWorldSubsystem::RegisterResident(const FMythicEntityId &EntityId, FMythicResidentRecord Resident) {
    const FMythicPersistentEntityIdentityRecord *Identity = PersistentNPCRegistry
        ? PersistentNPCRegistry->FindIdentityRecord(EntityId) : nullptr;
    if (!Identity) {
        return false;
    }

    if (PersistentNPCRegistry->FindResident(EntityId)
        || (Resident.Faction.IsValid() && !RollNpcPossessions(GetRoleCatalog(), Identity->NameSeed, Resident))) return false;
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
    if (!RollNpcPossessions(GetRoleCatalog(), Identity->NameSeed, Inventory)) return nullptr;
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
    CausalFabric = NewObject<UMythicCausalFabric>(this);
    CausalFabric->Initialize(UMythicWorldRecordSettings::Get().FabricCapacity);

    if (FactionConfig) {
        FactionDB = NewObject<UMythicFactionDatabase>(this);
        FactionDB->Initialize(FactionConfig);
    }
    else {
        UE_LOG(LogMythLivingWorld, Error, TEXT("Faction Database Settings not loaded. Factions will not function."));
    }

    const auto &WorldSim = UMythicWorldSimulationSettings::Get();
    TerritoryConfig = WorldSim.TerritorySettings.LoadSynchronous();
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
    DesignerSpawnerRegistry->Initialize(*this);
    DomesticPopulation = NewObject<UMythicDomesticPopulation>(this);
    DomesticPopulation->Initialize(*this);

    SocialGraph = NewObject<UMythicSocialGraph>(this);
    const auto *Knowledge = GetDefault<UMythicKnowledgeSettings>();
    SocialGraph->Initialize(Knowledge->SocialMaxEdgesPerEntity, Knowledge->SocialPruneStrengthThreshold, Knowledge->SocialEdgeDecayRate);

    SchemeEngine = NewObject<UMythicSchemeEngine>(this);
    SchemeEngine->Initialize(FactionDB, CausalFabric, TerritoryGrid, WorldSim.Schemes);
}

bool UMythicLivingWorldSubsystem::RequestWeather(FGameplayTag Tag, bool bInstant) {
    check(IsInGameThread());
    const int32 Target = WeatherView->GetCatalog().FindTag(Tag);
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

bool UMythicLivingWorldSubsystem::AdoptWeather() {
    FMythicWeatherProjection State;
    if (!WeatherSimulation || !WeatherSimulation->Read(State)) {
        return false;
    }
    do {
        WeatherView->ApplyWeather(State);
    } while (WeatherSimulation->Read(State));
    if (IsValid(Replicator)) {
        Replicator->PublishWeather(WeatherView->GetProjection());
    }
    return true;
}

void UMythicLivingWorldSubsystem::StartSimulation(double FirstTick) {
    if (!PlayerResourceDeltas) {
        PlayerResourceDeltas = MakeUnique<FMythicPlayerResourceDeltas>();
    }
    SimThread = MakeUnique<FMythicWorldSimThread>();
    SimThread->Setup(CausalFabric, FactionDB, TerritoryGrid, SettlementRegistry, GetDefault<UMythicClockSettings>()->SimulationInterval(), SchemeEngine,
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
    } else {
        OnPopulationReady.Broadcast();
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

void UMythicLivingWorldSubsystem::StopSimulation() {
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
    if (!SimThread) return;
    CausalFabric->OnPausedFrame.Unbind();
    SimThread->StopThread();
    SimThread->FlushPopulationCommands();
    SimThread.Reset();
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

    ResetHusks();
    for (TActorIterator<AMythicDesignerSpawner> It(World); It; ++It) {
        It->BeginLivingWorldRestore();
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
        if (DomesticPopulation) DomesticPopulation->ReleaseSites(EntityManager);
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
                    if (Identities[Index].GetEntityId().GetDomain()
                        == EMythicEntityDomain::LivingWorld) {
                        OldLogicalEntities.Add(Chunk.GetEntity(Index));
                    }
                }
            });
        if (auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>()) Views->Forget(OldLogicalEntities);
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
    if (DesignerSpawnerRegistry && !DesignerSpawnerRegistry->Restore()) return false;
    if (DomesticPopulation && !DomesticPopulation->Restore()) return false;

    // Keep offices and shops attached to people with a saved reconstruction source.
    TSet<FMythicEntityId> RestorableLogicalIdentities;
    const UMythicPartySubsystem *Party =
        World->GetSubsystem<UMythicPartySubsystem>();
    if (PersistentNPCRegistry) {
        RestorableLogicalIdentities.Reserve(
            PersistentNPCRegistry->GetIdentityCount());
        for (const FMythicPersistentEntityIdentityRecord &Record :
             PersistentNPCRegistry->GetIdentityRecords()) {
            if (PersistentNPCRegistry->FindResident(Record.EntityId) || (DomesticPopulation && DomesticPopulation->Owns(Record.EntityId))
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
        : Living(InLiving), Weather(InLiving.GetWeatherView().GetCatalog()) {}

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
            && Visit(EId::Domestic, Living.DomesticPopulation.Get(), Domestic)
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
        if (!Identity.IsValid() || !Living.DomesticPopulation->Prepare(Domestic, *Identity.Get(), Epoch.WorldTime)) return false;
        for (const auto &Balance : PlayerEconomy.Balances) {
            // A later conquest can allocate an unused index. Only the saved faction owns this balance.
            const auto Index = Balance.Faction.Index;
            if (!Factions.Factions.IsValidIndex(Index) || !Factions.Factions[Index].bHasEconomy) return false;
        }
        const auto *Statuses = Living.GetWorld()->GetGameInstance()->GetSubsystem<UMythicStatusRegistry>();
        TSet<FMythicEntityId> Companions;
        for (const auto &Members : Party) {
            for (const auto &Member : Members.Value) Companions.Add(Member.PersistedEntityId);
        }
        for (const auto &Row : Conditions.Rows) {
            if (!FMythicConditionCheckpoint::Valid(Row, Statuses, Epoch.WorldTime)) return false;
            if (Row.Subject.GetDomain() == EMythicEntityDomain::PlayerCharacter) continue;
            const auto *SubjectRecord = Identity->FindIdentityRecord(Row.Subject);
            if (!SubjectRecord || SubjectRecord->IsPermaDead()
                || (!Identity->FindResident(Row.Subject) && !Domestic.Subjects.Contains(Row.Subject)
                    && !Companions.Contains(Row.Subject) && SubjectRecord->Provenance != EMythicEntityIdentityProvenance::AuthoredNPC)) return false;
        }
        for (const auto &Entry : Placements.ByEntity) {
            const auto *Row = Identity->FindIdentityRecord(Entry.Key);
            const auto *Resident = Identity->FindResident(Entry.Key);
            const auto *Source = Placements.BySpawner.Find(Entry.Value.Key);
            if (!Row || !Row->IsPlaced() || Row->IsPermaDead() || !Row->Origin.IsSet() || !Resident
                || !Source || !Source->Alive.IsValidIndex(Entry.Value.Value)) return false;
            const auto &Post = Source->Alive[Entry.Value.Value];
            const auto *Grid = Living.GetTerritoryGrid();
            const auto &Roles = Living.GetRoleCatalog();
            if (Post.EntityId != Entry.Key || !Grid || !Grid->IsValidCoord(Grid->WorldToCell(Post.Placement.GetLocation()))
                || !Roles.Find(Resident->RoleTag) || Row->Origin.Kind != Roles.Kind) return false;
            const auto *Named = Post.NamedType.IsValid() ? Roles.FindNamed(Post.NamedType) : nullptr;
            if (Post.NamedType.IsValid() && (!Named || Named->Role != Row->Origin.Role)) return false;
            const bool bPractice = Named && Named->bPracticeTarget;
            if (bPractice == Resident->Faction.IsValid() || (bPractice && !Post.bStationary)) return false;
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

    bool Write(FMythicLivingWorldCapture &Captured, FString &Failure) {
        if (!Living.GatherConditions(Conditions, Failure)) return false;
        FMemoryWriter Frozen(Captured.Frozen);
        int32 Written = 0;
        const bool bWritten = VisitSections([&](EId Id, auto *Owner, auto &Pending) {
            if (!Owner || static_cast<int32>(Id) != Written) {
                Failure = FString::Printf(TEXT("Missing or out-of-order section %d"), Written);
                return false;
            }
            auto &Writer = Captured.Writers[Written++];
            using T = std::remove_pointer_t<decltype(Owner)>;
            if constexpr (std::is_same_v<T, FMythicWeatherSimulation::FCheckpoint>
                || std::is_same_v<T, UMythicPartySubsystem> || std::is_same_v<T, UMythicFactionDatabase>) {
                // Weather resolves asset paths, Party reads live beliefs and factions serialize localized text.
                const int64 Begin = Frozen.Tell();
                if (!FSections::Write(Frozen, Id, Owner)) {
                    if constexpr (std::is_same_v<T, FMythicWeatherSimulation::FCheckpoint>) {
                        Failure = TEXT("Weather");
                    } else {
                        Failure = GetNameSafe(Owner);
                    }
                    return false;
                }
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
                if (!Owner->CaptureCheckpoint(Section.Rows)) {
                    Failure = GetNameSafe(Owner);
                    return false;
                }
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
        });
        if (bWritten && Written == FSections::Count) return true;
        if (Failure.IsEmpty()) Failure = FString::Printf(TEXT("Incomplete section list at %d"), Written);
        return false;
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
    UMythicDomesticPopulation::FCheckpoint Domestic;
    const UMythicLivingWorldSubsystem &Living;
    const uint64 PreparedRun = Living.SimulationRun;
    FSimulationEpoch Epoch;
    FMythicWeatherSimulation::FCheckpoint Weather;
    FMythicPlayerResourceDeltas::FCheckpoint PlayerEconomy;
    FMythicConditionCheckpoint Conditions;
    FSections Sections;
};

TSharedPtr<FMythicLivingWorldCapture> UMythicLivingWorldSubsystem::CaptureLivingWorld(FString *OutFailure) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPersistence_GatherLivingWorld);
    check(IsInGameThread());
    UWorld *World = SimulationWorld.Get();
    const auto *Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    FString Ignored;
    FString &Failure = OutFailure ? *OutFailure : Ignored;
    Failure.Reset();
    if (bReplacingCheckpoint || !Clock || !WeatherSimulation || World->GetNetMode() == NM_Client) {
        Failure = TEXT("Invalid authority, Clock or weather epoch");
        return nullptr;
    }
    for (const auto &Entry : ActiveHusks) {
        const auto *Body = Entry.Value.Body.Get();
        if (!Body || !Body->Equipment.Archive()) {
            Failure = TEXT("NPC equipment could not be captured");
            return nullptr;
        }
    }
    for (TActorIterator<AMythicNPCCharacter> It(World); It; ++It) {
        if (!It->ArchiveResidentInventory()) {
            Failure = FString::Printf(TEXT("Resident inventory on %s"), *GetNameSafe(*It));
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
    if (!Frame.Write(*Captured, Failure)) return nullptr;
    return Captured;
}

void UMythicLivingWorldSubsystem::SaveLivingWorld(FArchive &Ar) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicLivingWorld_Save);
    if (!Ar.IsSaving() || Ar.IsError()) {
        Ar.SetError();
        return;
    }
    SettleCheckpointConditions();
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
    const auto *Saves = GetWorld()->GetGameInstance()->GetSubsystem<UMythicSaveGameSubsystem>();
    for (const auto &Viewer : Frame.Viewers) {
        const auto *Knowledge = Viewer.Get();
        auto *Player = Knowledge ? LoadedConditionPlayer(Saves, Cast<APlayerState>(Knowledge->GetOwner())) : nullptr;
        if (Player) bRestoredPlayers &= RestorePlayerCondition(*Player);
    }
    CausalFabric->BindWorld(GetWorld());
    AdoptWeather();
    if (auto *Chronicle = GetWorld()->GetSubsystem<UMythicWorldChronicleSubsystem>()) {
        Chronicle->OnRecordRestored();
    }
    FirstSimulationTick = Frame.Epoch.NextTick;
    if (bRestartSimulation) StartSimulation(FirstSimulationTick);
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
