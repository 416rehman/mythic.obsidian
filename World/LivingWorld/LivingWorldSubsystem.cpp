#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/EmergentQuests/MythicEmergentQuestSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/MythicWorldStateSubsystem.h"
#include "World/LivingWorld/Simulation/MythicWeatherSimulation.h"
#include "Interaction/WorldActions/MythicWorldActions.h"
#include "Mass/MythicNpcAgent.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Life/MythicCondition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicTags_GAS.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Farming/MythicFarms.h"
#include "GAS/Life/MythicLifeState.h"
#include "MassMovementFragments.h"
#include "MassCommonFragments.h"
#include "Replication/MythicNpcReplication.h"
#include "Replication/MythicMassViewers.h"
#include "MassEntityView.h"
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
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Simulation/WorldSimThread.h"
#include "World/LivingWorld/Social/MythicBirthTies.h"
#include "World/LivingWorld/Relations/MythicReputation.h"
#include "World/LivingWorld/Settlements/MythicTownLife.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Simulation/SchemeEngine.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "Itemization/Loot/MythicWorldItems.h"
#include "World/Areas/MythicAreas.h"
#include "World/Death/MythicCorpses.h"
#include "World/Death/MythicGraves.h"
#include "World/Hunting/MythicSpoor.h"
#include "World/Props/MythicPlacedProps.h"
#include "World/Sites/MythicWorldSites.h"
#include "World/Switches/MythicSwitches.h"
#include "Itemization/Storage/MythicWorldStorage.h"
#include "Itemization/Vendor/MythicWorldVendors.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "Settings/MythicDecisionSettings.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "AI/Party/PartySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/MythicLootSettings.h"
#include "Itemization/Inventory/InventoryProfile.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicResidentPack.h"
#include "World/Entity/MythicEntityViewerKnowledgeComponent.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/MythicNpcTemplates.h"
#include "MassSignalSubsystem.h"
#include "MassSpawnerSubsystem.h"
#include "Mass/Tags/MythicMassTags.h"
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
#include "Misc/ScopeExit.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameStateBase.h"
#include "World/Influence/MythicInfluenceSubsystem.h"
#include "World/Influence/MythicTags_Influence.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Senses/MythicSigns.h"
#include "World/LivingWorld/Social/MythicPeople.h"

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
    if (!MythicNpcSpawner::PrepareTemplates(*World)) return false;
    MythicNpcSpawner::WatchNewGroups(*World);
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
    Replicator->PublishSwitches(Switches->GetUsed());
    Replicator->SyncProxies(this);
    Sites->Start();
    Areas->Start();
    Farms->Start();
    NewsCadence = UMythicClockSubsystem::RegisterWorldCadence(World, GetDefault<UMythicClockSettings>()->NewsCadenceId, {},
        FSimpleDelegate::CreateUObject(this, &ThisClass::SpreadNews));
    TownLifeCadence = UMythicClockSubsystem::RegisterWorldCadence(World, GetDefault<UMythicClockSettings>()->TownLifeCadenceId, {},
        FSimpleDelegate::CreateUObject(this, &ThisClass::LiveInTowns));
    DesignerSpawnerRegistry->Start();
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

void UMythicLivingWorldSubsystem::SpreadNews() {
    const auto &Settings = *GetDefault<UMythicClockSettings>();
    const auto &World = *GetWorld();
    const auto *Cadence = Settings.GetCadence(Settings.NewsCadenceId);
    if (Cadence) Minds->SpreadNews(Cadence->BudgetFor(World.GetNetMode()), UMythicClockSubsystem::Now(World));
}

void UMythicLivingWorldSubsystem::LiveInTowns() {
    const auto &Settings = *GetDefault<UMythicClockSettings>();
    const auto &World = *GetWorld();
    const auto *Cadence = Settings.GetCadence(Settings.TownLifeCadenceId);
    if (Cadence && IsSystemActive()) TownLife->Step(Cadence->BudgetFor(World.GetNetMode()), UMythicClockSubsystem::Now(World));
}

void UMythicLivingWorldSubsystem::StartRanking(TUniqueFunction<void()> Work) {
    FinishRanking();
    Ranking = UE::Tasks::Launch(TEXT("MythicNpcRanking"), MoveTemp(Work));
}

void UMythicLivingWorldSubsystem::FinishRanking() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcAwaitRanking);
    if (Ranking.IsValid()) Ranking.Wait();
    Ranking = {};
}

void UMythicLivingWorldSubsystem::ReleaseWorld() {
    FinishRanking();
    ResetVitalEffects();
    if (!SimulationWorld.IsValid() && !SimThread) return;
    StopSimulation();
    if (Sites) Sites->Stop();
    if (Areas) Areas->Stop();
    if (Farms) Farms->Stop();
    UMythicClockSubsystem::CancelHandle(GetWorld(), NewsCadence);
    UMythicClockSubsystem::CancelHandle(GetWorld(), TownLifeCadence);
    if (DesignerSpawnerRegistry) DesignerSpawnerRegistry->Stop();
    if (WorldItems) WorldItems->Stop();
    if (Corpses) Corpses->Stop();
    if (Signs) Signs->Reset();
    if (People) People->Reset();
    if (SettlementRegistry) {
        SettlementRegistry->DetachForTravel();
    }
    if (CausalFabric) {
        CausalFabric->BindWorld(nullptr);
    }
    SocialGraph->Reset();
    Minds->Reset();
    TownLife->Reset();
    Reputation->Reset();
    ClearConditionDeadlines();
    Combat.Reset();
    SimulationWorld.Reset();
    BodyStatusSpills.Reset();
    Replicator = nullptr;
}

bool UMythicLivingWorldSubsystem::LoadSpawnCatalog() {
    FinishRanking();
    const auto& Catalog = MythicNpcSpawner::GetKinds();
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
    return true;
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

bool UMythicLivingWorldSubsystem::ReadNpcNeeds(FMassEntityHandle Entity, const FMythicEntityId &Expected,
                                                float &Hunger, float &Thirst) const {
    auto *World = GetWorld();
    const auto *Mass = World ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    if (!Mass || !Mass->GetEntityManager().IsEntityValid(Entity)) return false;
    return ReadNpcNeeds(FMassEntityView(Mass->GetEntityManager(), Entity), Expected, UMythicClockSubsystem::Now(*World), Hunger, Thirst);
}

bool UMythicLivingWorldSubsystem::CanRespond(const FMassEntityView& View, const FMythicEntityId& Expected, double Now) const {
    const auto* Row = View.IsSet() ? FindBodyCondition(View, Expected) : nullptr;
    if (!Row || !Row->Values.Life.IsAlive()) return false;
    if (Row->StatusSpill == INDEX_NONE) return true;
    if (!BodyStatusSpills.IsValidIndex(Row->StatusSpill)) return false;
    const auto& Spill = BodyStatusSpills[Row->StatusSpill];
    const double Elapsed = FMath::Max(0., Now - Row->Values.WrittenAt);
    return Spill.Entity == View.GetEntity() && !Spill.Groups.ContainsByPredicate([Elapsed](const FMythicStatusSpill& Group) {
        return !Group.bInhibited && Group.Remaining > Elapsed
            && (Group.Grants(GAS_DEBUFF_STUNNED) || Group.Grants(GAS_DEBUFF_FROZEN));
    });
}

bool UMythicLivingWorldSubsystem::ReadNpcNeeds(const FMassEntityView &View, const FMythicEntityId &Expected, double Now,
                                                float &Hunger, float &Thirst) const {
    const auto *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client || !View.IsSet()) return false;
    const auto *Row = FindBodyCondition(View, Expected);
    if (!Row) return false;
    const auto &Values = Row->Values;
    const double Elapsed = Now - Values.WrittenAt;
    if (Values.IsSet()) {
        Hunger = Values.Needs.Hunger(Elapsed);
        Thirst = Values.Needs.Thirst(Elapsed);
    } else {
        if (Values.Subject.IsValid()) return false;
        const auto Tag = View.GetFragmentData<FMythicIdentityFragment>().GetKindTag();
        const auto Needs = FMythicMetabolism::Initial(Expected, Kinds->KindRelations.Hunts(Kinds->KindRelations.Find(Tag)));
        Hunger = Needs.Hunger(Elapsed);
        Thirst = Needs.Thirst(Elapsed);
    }
    return true;
}

void UMythicLivingWorldSubsystem::RecordEncounterDamage(const AActor *Source, const AActor *Victim, float HealthLost,
                                                        float MaximumHealth, float Weight, bool bLethal) {
    UWorld *World = GetWorld();
    if (!World || !IsValid(Source) || !IsValid(Victim) || Source == Victim || Source->GetWorld() != World || Victim->GetWorld() != World
        || !Victim->HasAuthority() || !IsSystemActive() || HealthLost <= 0.f || Weight <= 0.f) return;

    const auto SourceId = MythicCurrency::ResolveEntityId(Source);
    const auto VictimId = MythicCurrency::ResolveEntityId(Victim);
    if (!SourceId.IsValid() || !VictimId.IsValid() || SourceId == VictimId) return;
    const auto Entity = FMythicLifeRules::ResolveMassEntity(World, Victim);
    const double Now = UMythicClockSubsystem::Now(*World);
    const MythicEncounter::FWound Wound(HealthLost, MaximumHealth, Weight, bLethal);
    if (auto *Attacker = UMythicLifeComponent::FindHealthComponent(Source)) Attacker->AddEncounterStrain(Wound.Attacker, Now);
    if (auto *Defender = UMythicLifeComponent::FindHealthComponent(Victim)) Defender->AddEncounterStrain(Wound.Victim, Now);

    auto *Mass = Entity.IsSet() ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    if (!Mass) return;
    auto &Manager = Mass->GetMutableEntityManager();
    if (!Manager.IsEntityActive(Entity)) return;
    const auto *Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
    if (!Identity || Identity->GetEntityId() != VictimId) return;
    if (auto *Member = Manager.GetFragmentDataPtr<FMythicHabitatFragment>(Entity)) Member->RememberWound(Wound.HerdThreat);
}

float UMythicLivingWorldSubsystem::ReadRecentEncounterStrain(const AActor &Actor) const {
    const UWorld *World = Actor.GetWorld();
    if (!World || World != GetWorld() || !Actor.HasAuthority()) return 0.f;
    const auto *Life = UMythicLifeComponent::FindHealthComponent(&Actor);
    return Life ? Life->ReadEncounterStrain(UMythicClockSubsystem::Now(*World)) : 0.f;
}

TConstArrayView<const FMythicNpcProfile *> UMythicLivingWorldSubsystem::FindWildKinds(EMythicBiome Biome) const {
    const auto *Rows = Kinds->Wild.Find(Biome);
    return Rows ? TConstArrayView<const FMythicNpcProfile *>(*Rows) : TConstArrayView<const FMythicNpcProfile *>();
}

void UMythicLivingWorldSubsystem::Deinitialize() {
    UE_LOG(LogMythLivingWorld, Log, TEXT("Living World Subsystem deinitializing..."));

    ReleaseWorld();

    CausalFabric = nullptr;
    FactionDB = nullptr;
    TerritoryGrid = nullptr;
    SettlementRegistry = nullptr;
    SocialGraph = nullptr;
    Minds = nullptr;
    TownLife = nullptr;
    Reputation = nullptr;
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

TSharedRef<FMythicVitalSchedule> UMythicLivingWorldSubsystem::VitalEffects() {
    if (!VitalSchedule) VitalSchedule = MakeShared<FMythicVitalSchedule>(*GetWorld()->GetSubsystem<UMythicClockSubsystem>());
    return VitalSchedule.ToSharedRef();
}

void UMythicLivingWorldSubsystem::CancelVitalEffects(FMassEntityHandle Entity, bool bIncludeStatuses) {
    if (VitalSchedule) VitalSchedule.ToSharedRef()->Cancel(Entity, bIncludeStatuses);
}

void UMythicLivingWorldSubsystem::ResetVitalEffects() {
    if (VitalSchedule) {
        VitalSchedule->Stop();
        VitalSchedule.Reset();
    }
}

MythicMassCombat::FCombat &UMythicLivingWorldSubsystem::MassCombat() {
    if (!Combat) Combat = MakePimpl<MythicMassCombat::FCombat>(*this);
    return *Combat;
}

bool UMythicLivingWorldSubsystem::ResolveCombatRole(const FMassEntityView &View, FCombatRole &Out) {
    const auto &Identity = View.GetFragmentData<FMythicIdentityFragment>();
    Out = {};
    if (!Identity.GetRoleTag().IsValid()) return true;
    const auto Id = Identity.GetEntityId();
    const auto *Record = PersistentNPCRegistry ? PersistentNPCRegistry->FindIdentityRecord(Id) : nullptr;
    if (!Record || Record->IsPermaDead()) return false;
    if (Record->Provenance == EMythicEntityIdentityProvenance::Runtime && !View.HasTag<FMythicDebugNpcTag>()) return true;
    if (Record->IsPlaced() && !View.GetFragmentDataPtr<FMythicPlacementFragment>()) return true;
    const auto *Inventory = PersistentNPCRegistry->FindNpcInventory(Id);
    const auto Role = Inventory ? Inventory->RoleTag : Identity.GetRoleTag();
    const auto *Definition = GetRoleCatalog().Find(Role);
    const bool bTrained = Definition && Definition->CanFight();
    // Whoever picked up a weapon can use it, whatever their work is.
    Out.bEquip = bTrained || (Definition && FMythicResidentPack::IsWearing(*this, Id));
    Out.bUnarmed = Role.IsValid() && !bTrained && !(Out.bEquip && FMythicResidentPack::IsArmed(*this, Id));
    Inventory = PersistentNPCRegistry->FindNpcInventory(Id);
    if (Out.bEquip && (!Inventory || !Inventory->bPossessionsClaimed)) {
        const auto *Items = UGameInstance::GetSubsystem<UItemizationSubsystem>(GetWorld()->GetGameInstance());
        if (!Items || !Items->AreItemCreationClosuresPrewarmed()) return false;
    }
    if (Definition && !Definition->Possessions.IsEmpty()) FMythicResidentPack::Prepare(*this, Id);
    return true;
}

void UMythicLivingWorldSubsystem::CancelNpcAttack(FMassEntityHandle Entity) {
    if (Combat) Combat->Cancel(Entity);
}

bool UMythicLivingWorldSubsystem::HasCombatAction(FMassEntityHandle Entity) const {
    return Combat && Combat->HasAction(Entity);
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
    auto *ASC = Player.GetCombatComponent();
    if (!Id.IsValid() || !ASC || ASC->GetOwner() != &Player || DetachedConditions.BySubject.Contains(Id)) return false;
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
    auto *ASC = Player.GetCombatComponent();
    const auto *Avatar = ASC ? ASC->GetAvatarActor() : nullptr;
    // The player state stands in for the body until they have one.
    if (!Avatar || Avatar == &Player) return true;
    if (ASC->GetOwner() != &Player || Avatar != Player.GetPawn()) return false;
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
    // An effect can retire a body or trigger a drop. Finish the scan before dispatching any callbacks.
    TArray<TWeakObjectPtr<UMythicCombatComponent>> Due;
    const auto Collect = [&](UMythicCombatComponent *ASC) {
        if (ASC && ASC->HasDueCondition(Now)) Due.Add(ASC);
    };
    for (auto It = World->GetPlayerControllerIterator(); It; ++It) {
        auto *Controller = It->Get();
        const auto *Player = Controller ? LoadedConditionPlayer(Saves, Controller->PlayerState) : nullptr;
        if (Player && !DetachedConditions.BySubject.Contains(Player->GetPersistentEntityId())) {
            Collect(Player->GetCombatComponent());
        }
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
    const auto Capture = [&](const FMythicEntityId &Id, FMythicCondition &Saved, UMythicCombatComponent *ASC) {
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
        auto *ASC = Player->GetCombatComponent();
        if (!ASC || ASC->GetOwner() != Player) continue;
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
            const auto &Row = Conditions[Index];
            if (Row.Values.Subject.IsValid() && Row.Values.Subject != Id) {
                bComplete = Reject(Id, TEXT("FragmentSubjectMismatch"));
                return;
            }
            static_cast<FMythicConditionValues &>(Saved) = Row.Values;
            if (Combat) Combat->KeepPermanentShield(Entity, Saved);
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
    });
    // Local hazard objects cannot follow a save to another process. Source tags and the incident still do.
    Out.BySubject.Empty();
    for (auto &Row : Out.Rows) {
        for (auto &Group : Row.Statuses) Group.LocalSource = {};
    }
    return bComplete;
}

void UMythicLivingWorldSubsystem::StoreBodyCondition(FMassEntityHandle Entity, FMythicConditionFragment &Row,
        FMythicCondition &&Saved, bool bLive) {
    check(Row.StatusSpill == INDEX_NONE);
    Row.Values = Saved;
    // A save names the owner of every body. One that nothing has happened to has none until its first change.
    if (!Saved.IsSet() && Saved.Life.IsAlive()) Row.Values.Subject = {};
    if (bLive) CancelConditionDeadline(Saved.Subject);
    else if (auto *Pending = ConditionDeadlines.Find(Saved.Subject)) Pending->Entity = Entity;
    else ArmConditionDeadline(Entity, Saved);
    if (!Saved.Statuses.IsEmpty() || !Saved.Recovery.IsEmpty()) {
        Row.StatusSpill = BodyStatusSpills.Add(FBodyStatusSpill{Entity, MoveTemp(Saved.Statuses), MoveTemp(Saved.Recovery), {}});
        auto &Spill = BodyStatusSpills[Row.StatusSpill];
        if (bLive) Spill.Pulse = Combat->Schedule(Row.StatusSpill, Row.Values.WrittenAt, Spill.Groups);
    }
    RefreshAgentMovement(Entity, Row, UMythicClockSubsystem::Now(*GetWorld()));
}

void UMythicLivingWorldSubsystem::ResolveBodyPulse(FMassEntityManager &Manager, const UE::MassAbilities::FDue &Due, double Now) {
    const int32 Slot = static_cast<int32>(Due.Payload);
    if (!BodyStatusSpills.IsValidIndex(Slot)) return;
    const auto &Spill = BodyStatusSpills[Slot];
    if (Spill.Pulse != Due.Effect || !Manager.IsEntityActive(Spill.Entity)) return;
    const auto *Row = Manager.GetFragmentDataPtr<FMythicConditionFragment>(Spill.Entity);
    if (!Row || Row->StatusSpill != Slot) return;
    const FMythicStrikeTarget Target{Spill.Entity, Row->Values.Subject};
    const double Through = FMath::Max(Now, (Due.Time + FTimespan(1)).GetTotalSeconds());
    if (Combat->SettleDue(Manager, Target, Through, true)) return;

    FMythicCondition Saved;
    if (ReadBodyCondition(Target.Entity, Target.Id, Saved)) ArmConditionDeadline(Target.Entity, Saved);
}

void UMythicLivingWorldSubsystem::AttachBodyCondition(FMassEntityHandle Entity, const FMythicEntityId &Id, FMythicConditionFragment &Row) {
    if (Row.StatusSpill != INDEX_NONE || Row.Values.IsSet() || DetachedConditions.Rows.IsEmpty()) return;
    FMythicCondition Saved;
    if (DetachedConditions.Take(Id, Saved)) StoreBodyCondition(Entity, Row, MoveTemp(Saved));
}

void UMythicLivingWorldSubsystem::DetachBodyCondition(FMassEntityHandle Entity, const FMythicConditionFragment &Row) {
    if (Combat) Combat->Cancel(Entity);
    const auto &Id = Row.Values.Subject;
    const bool bKeep = Id.IsValid() && Row.Values.IsSet() && SimulationWorld.IsValid() && IsRestorableSubject(Id);
    const bool bSpilled = Row.StatusSpill != INDEX_NONE && BodyStatusSpills.IsValidIndex(Row.StatusSpill)
        && BodyStatusSpills[Row.StatusSpill].Entity == Entity;
    if (bKeep) {
        auto &Saved = DetachedConditions.Add(Id);
        static_cast<FMythicConditionValues &>(Saved) = Row.Values;
        if (Combat) Combat->KeepPermanentShield(Entity, Saved);
        if (bSpilled) {
            auto &Spill = BodyStatusSpills[Row.StatusSpill];
            Saved.Statuses = MoveTemp(Spill.Groups);
            Saved.Recovery = MoveTemp(Spill.Recovery);
            if (Spill.Pulse.IsValid()) ArmConditionDeadline({}, Saved);
        }
    }
    if (auto *Pending = ConditionDeadlines.Find(Id); Pending && Pending->Entity == Entity) {
        if (bKeep) Pending->Entity = {};
        else CancelConditionDeadline(Id);
    }
    if (Combat) Combat->ClearShields(Entity);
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
    const auto Retry = [&] {
        // Leave the current owner intact. A contested inventory or callback must not drop or replay a hit.
        auto &Next = ConditionDeadlines.FindOrAdd(Id);
        Next.Entity = Entity;
        Next.Generation = ++ConditionGeneration;
        Next.bTemporary = bTemporary;
        Next.Handle = Clock->ScheduleAt(Clock->GetWorldTime() + GetDefault<UMythicClockSettings>()->SimulationInterval(),
            FSimpleDelegate::CreateUObject(this, &ThisClass::ResolveConditionDeadline, Id, Next.Generation));
    };
    if (Manager.RequiresDeferredCommands()) {
        Retry();
        return;
    }
    if (PersistentNPCRegistry->IsPermaDead(Id)) {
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
        const auto Identity = MythicNpcSpawner::ProjectResident(*Record, *Resident, Resident->LastCell, GetRoleCatalog().Kind);
        Entity = MythicNpcSpawner::CreateBodyLink(Manager, Identity);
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
    if (!FindBodyCondition(*World, Entity, Id)) return;
    if (!MassCombat().SettleDue(Manager, {Entity, Id}, Clock->GetWorldTime(), false)) {
        bKeepLink = true;
        Retry();
    }
}

void UMythicLivingWorldSubsystem::RefreshAgentMovement(FMassEntityHandle Entity, const FMythicConditionFragment &Row, double Now) {
    if (!Row.Values.IsSet()) return;
    const auto *Spill = BodyStatusSpills.IsValidIndex(Row.StatusSpill) ? &BodyStatusSpills[Row.StatusSpill] : nullptr;
    if (Row.StatusSpill != INDEX_NONE && (!Spill || Spill->Entity != Entity)) return;
    const auto Groups = Spill ? MakeConstArrayView(Spill->Groups) : TConstArrayView<FMythicStatusSpill>{};
    const auto Motion = Row.Values.ProjectMovement(Groups, Now);
    FMythicLifeRules::ApplyMovementScale(GetWorld(), Entity, Row.Values.Subject, Motion.Scale, Motion.NextChange);
}

bool UMythicLivingWorldSubsystem::FreeBodyStatusSpill(FMassEntityHandle Entity, int32 Slot) {
    if (!BodyStatusSpills.IsValidIndex(Slot) || BodyStatusSpills[Slot].Entity != Entity) return false;
    const auto Pulse = BodyStatusSpills[Slot].Pulse;
    if (Combat && Pulse.IsValid()) Combat->Unschedule(Pulse);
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
    if (Spill) {
        const auto& Signals = UMythicDecisionSettings::Get().FireSignals;
        Vitals.bShowsFire = Spill->Groups.ContainsByPredicate([&](const FMythicStatusSpill& Group) {
            return !Group.bInhibited && Group.Remaining > Elapsed && Group.GrantsAny(Signals);
        });
    }
    if (Values.MaxHealth > UE_SMALL_NUMBER) {
        // Use the same pulse order and rate changes as a restored body without copying stored effects.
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

bool UMythicLivingWorldSubsystem::ReadBodyStates(FMassEntityHandle Entity, const FMythicEntityId &Expected, FGameplayTagContainer &Out) const {
    auto *World = GetWorld();
    const auto *Row = World ? FindBodyCondition(*World, Entity, Expected) : nullptr;
    if (!Row || !Row->Values.Life.IsAlive()) return false;
    Out.Reset();
    if (Row->StatusSpill == INDEX_NONE) return true;
    if (!BodyStatusSpills.IsValidIndex(Row->StatusSpill)) return false;
    const auto &Spill = BodyStatusSpills[Row->StatusSpill];
    if (Spill.Entity != Entity) return false;
    const double Elapsed = FMath::Max(0., UMythicClockSubsystem::Now(*World) - Row->Values.WrittenAt);
    for (const auto &Group : Spill.Groups) {
        if (!Group.bInhibited && Group.Remaining > Elapsed) {
            for (const auto Tag : Group.GrantedTags) Out.AddTag(Tag);
        }
    }
    return true;
}

bool UMythicLivingWorldSubsystem::ReadBodyCondition(FMassEntityHandle Entity, const FMythicEntityId &Expected, FMythicCondition &Out) const {
    UWorld *World = GetWorld();
    const auto *Row = World ? FindBodyCondition(*World, Entity, Expected) : nullptr;
    if (!Row) return false;
    Out.Statuses.Reset();
    Out.Recovery = {};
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

bool UMythicLivingWorldSubsystem::SubmitWorldEvent(FMythicWorldEvent &Event, const FMythicDeathImpact *Death,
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
    CausalFabric->Submit(Event, Death, 1.f, Claim);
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
    return PlayerResourceDeltas->Settle(Recipient, Revision, Coins, UMythicWorldSimulationSettings::Get().Trading.CoinsPerUnit, Holder,
        Outbox->GetLastIssuedWorldSnapshotSequence(), Saves->GetCoveredDeliverySequence(*World));
}

bool UMythicLivingWorldSubsystem::Change(const FMythicWorldChangeRow &Row, const FMythicWorldCause &Cause) {
    check(IsInGameThread());
    const auto *World = SimulationWorld.Get();
    if (!World || !IsSystemActive() || !Row.IsValid() || !Row.Get().Apply(*this, Cause)) return false;
    const int32 Kept = UMythicWorldSimulationSettings::Get().ChangesKept;
    if (Kept <= 0) return true;
    if (RecentChanges.Num() >= Kept) RecentChanges.RemoveAt(0, RecentChanges.Num() - Kept + 1);
    RecentChanges.Add({UMythicClockSubsystem::Now(*World), Cause, Row});
    return true;
}

void UMythicLivingWorldSubsystem::ChangeAll(TConstArrayView<FMythicWorldChangeRow> Rows, const FMythicWorldCause &Cause) {
    for (const auto &Row : Rows) Change(Row, Cause);
}

bool UMythicLivingWorldSubsystem::MoveStores(FMythicFactionId Side, EMythicResourceType Resource, float Units) {
    if (Units == 0.f || !FMath::IsFinite(Units) || !PlayerResourceDeltas || !FactionDB->HasEconomy(Side)) return false;
    PlayerResourceDeltas->Enqueue(Side, Resource, Units);
    return true;
}

FMythicResourceStock UMythicLivingWorldSubsystem::GetStores(FMythicFactionId Side) const {
    FMythicResourceStock Stores;
    if (!PlayerResourceDeltas || !FactionDB) return Stores;
    const UMythicFactionDatabase::FReadScope Factions(*FactionDB);
    const auto *Row = Factions.Find(Side);
    if (!Row || !Row->bHasEconomy) return Stores;
    for (const auto Resource : MythicResources::All) {
        Stores.GetResourceMutable(Resource) = Row->Reserves.GetResource(Resource) + static_cast<float>(PlayerResourceDeltas->GetPending(Side, Resource));
    }
    return Stores;
}

bool UMythicLivingWorldSubsystem::PushInfluence(FMythicFactionId Side, const FMythicCellCoord &Cell, float Influence, int32 Reach) {
    if (!Side.IsValid() || Influence == 0.f || !TerritoryGrid->IsValidCoord(Cell)) return false;
    CausalFabric->QueueInfluence(Side, Cell, Influence, Reach);
    return true;
}

void UMythicLivingWorldSubsystem::PushFavor(FMythicFactionId Side, FMythicFactionId Other, float Points) {
    CausalFabric->QueueFavor(Side, Other, Points);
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

    if (PersistentNPCRegistry->FindIdentityRecord(EntityId)->Habitat.IsValidId()) {
        return EMythicEntityRetirementResult::Dormant;
    }
    if (auto* Justice = UWorld::GetSubsystem<UMythicJusticeSubsystem>(GetWorld())) Justice->Depart(EntityId);
    if (!PersistentNPCRegistry->ReleaseUnreferencedEntityIdentity(EntityId)) return EMythicEntityRetirementResult::RejectedInvalid;
    SocialGraph->RemoveAllEdges(EntityId);
    Minds->Remove(EntityId);
    Reputation->Remove(EntityId);
    DropDetached();
    return EMythicEntityRetirementResult::Retired;
}

bool UMythicLivingWorldSubsystem::RegisterResident(const FMythicEntityId &EntityId, FMythicResidentRecord Resident,
    const FMythicEntityId &Parent) {
    const FMythicPersistentEntityIdentityRecord *Identity = PersistentNPCRegistry
        ? PersistentNPCRegistry->FindIdentityRecord(EntityId) : nullptr;
    if (!Identity) {
        return false;
    }

    if (PersistentNPCRegistry->FindResident(EntityId)
        || (Resident.Faction.IsValid() && !FMythicResidentPack::Roll(GetRoleCatalog(), Identity->NameSeed, Resident))) return false;
    return SettleResident(EntityId, Resident, Parent);
}

bool UMythicLivingWorldSubsystem::SettleResident(const FMythicEntityId &EntityId, const FMythicResidentRecord &Resident,
    const FMythicEntityId &Parent) {
    if (!PersistentNPCRegistry->AddResident(EntityId, Resident)) return false;
    if (Resident.Faction.IsValid() && CausalFabric->GetBoundWorld()) {
        CausalFabric->QueueResidents(Resident.Faction, 1, !Parent.IsValid(), EntityId);
    }
    MythicBirthTies::Tie(*this, EntityId, UMythicClockSubsystem::Now(*GetWorld()), Parent);
    return true;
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
    if (Settlement != INDEX_NONE && SettlementRegistry->SettlementAt(From) != Settlement) {
        // Somebody who moved here from another town walks until they arrive, whatever the hour.
        Out = UMythicTravelerSpawnerProcessor::StepToward(From, Resident.HomeCell);
        return true;
    }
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
    if (SettlementRegistry->SettlementAt(Destination) != Settlement) {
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
    Sites = NewObject<UMythicWorldSites>(this);
    Areas = NewObject<UMythicAreas>(this);
    Switches = NewObject<UMythicSwitches>(this);
    Switches->Initialize(*this);
    WorldActions = NewObject<UMythicWorldActions>(this);
    WorldActions->Initialize(*this);
    Farms = NewObject<UMythicFarms>(this);
    Farms->Initialize(*this);
    Storage = NewObject<UMythicWorldStorage>(this);
    Storage->Initialize(*this);
    PlacedProps = NewObject<UMythicPlacedProps>(this);
    PlacedProps->Initialize(*this);
    WorldItems = NewObject<UMythicWorldItems>(this);
    WorldItems->Initialize(*this);
    Corpses = NewObject<UMythicCorpses>(this);
    Corpses->Initialize(*this);
    Graves = NewObject<UMythicGraves>(this);
    Graves->Initialize(*this);
    Spoor = NewObject<UMythicSpoor>(this);
    Spoor->Initialize(*this);
    Signs = NewObject<UMythicSigns>(this);
    Signs->Initialize(*this);
    People = NewObject<UMythicPeople>(this);
    People->Initialize(*this);
    Vendors = NewObject<UMythicWorldVendors>(this);
    Vendors->Initialize(*this);
    DomesticPopulation = NewObject<UMythicDomesticPopulation>(this);
    DomesticPopulation->Initialize(*this);

    SocialGraph = NewObject<UMythicSocialGraph>(this);
    const auto *Knowledge = GetDefault<UMythicKnowledgeSettings>();
    SocialGraph->Initialize(Knowledge->SocialMaxEdgesPerEntity, Knowledge->SocialPruneStrengthThreshold, Knowledge->SocialEdgeDecayRate);
    Minds = NewObject<UMythicNpcMinds>(this);
    Minds->Initialize(*this);
    TownLife = NewObject<UMythicTownLife>(this);
    TownLife->Initialize(*this);
    Reputation = NewObject<UMythicReputation>(this);
    Reputation->Initialize(*this);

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
    const auto *Flags = SimulationWorld->GetSubsystem<UMythicWorldStateSubsystem>();
    return SimThread->Wake(Steps, SampleSettlementSanitation(), Flags ? Flags->GetWorldFlags() : FGameplayTagContainer()) ? Steps : 0;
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
    TArray<FMythicWorldSimThread::FSanitation> Samples;
    if (!World || !TerritoryGrid || !SettlementRegistry) return Samples;
    const auto Influences = UMythicInfluenceSubsystem::Read(*World);
    if (!Influences->Find(TAG_Influence_Filth)) return Samples;

    // Only the game thread reads influences. The worker applies each town's cost on every accepted step.
    const UMythicSettlementRegistry::FReadScope Towns(*SettlementRegistry);
    for (const int32 Id : SettlementRegistry->GetActiveIds()) {
        const auto *Town = SettlementRegistry->GetSettlementData(Id);
        if (!Town) continue;
        const float Penalty = Influences->TotalOnMap(TAG_Influence_Filth, TerritoryGrid->CellToWorld(Town->CenterCell));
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

    if (VitalSchedule) VitalSchedule.ToSharedRef()->CancelBodies();
    Combat.Reset();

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
        if (DomesticPopulation) DomesticPopulation->ReleaseSites();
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

    SocialGraph->Reset();
    Minds->Reset();
    TownLife->Reset();
    Reputation->Reset();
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
            && Visit(EId::Conditions, &Conditions, Conditions)
            && Visit(EId::Storage, Living.Storage.Get(), Containers)
            && Visit(EId::PlacedProps, Living.PlacedProps.Get(), Props)
            && Visit(EId::WorldItems, Living.WorldItems.Get(), LooseItems)
            && Visit(EId::Corpses, Living.Corpses.Get(), Bodies)
            && Visit(EId::Graves, Living.Graves.Get(), Graves)
            && Visit(EId::Areas, Living.Areas.Get(), Areas)
            && Visit(EId::Switches, Living.Switches.Get(), Switches)
            && Visit(EId::Farms, Living.Farms.Get(), Farms)
            && Visit(EId::Ties, Living.SocialGraph.Get(), Ties)
            && Visit(EId::Minds, Living.Minds.Get(), Minds)
            && Visit(EId::Towns, Living.TownLife.Get(), Towns)
            && Visit(EId::Reputation, Living.Reputation.Get(), Standings)
            && Visit(EId::Quests, World->GetSubsystem<UMythicEmergentQuestSubsystem>(), Quests);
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
        for (auto &Row : Conditions.Rows) {
            if (!FMythicConditionCheckpoint::Prepare(Row, Statuses, Epoch.WorldTime)) {
                UE_LOG(LogMythLivingWorld, Error, TEXT("The saved health record of %s is not valid"), *Row.Subject.ToDebugString());
                return false;
            }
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
            const auto *Job = Roles.FindAssignment(Row->Origin.Assignment);
            const bool bPractice = Job && Job->bPracticeTarget;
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
                const auto *ASC = Player->GetCombatComponent();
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
                // Weather resolves asset paths. The party and the factions serialize localized text.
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
                } else if constexpr (std::is_same_v<T, UMythicPartySubsystem>) {
                    if (!Owner->InstallCheckpoint(MoveTemp(Pending))) return false;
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
    UMythicWorldStorage::FCheckpoint Containers;
    UMythicPlacedProps::FCheckpoint Props;
    UMythicWorldItems::FCheckpoint LooseItems;
    UMythicCorpses::FCheckpoint Bodies;
    UMythicGraves::FCheckpoint Graves;
    UMythicAreas::FCheckpoint Areas;
    UMythicSwitches::FCheckpoint Switches;
    UMythicFarms::FCheckpoint Farms;
    UMythicSocialGraph::FCheckpoint Ties;
    UMythicNpcMinds::FCheckpoint Minds;
    UMythicTownLife::FCheckpoint Towns;
    UMythicReputation::FCheckpoint Standings;
    UMythicEmergentQuestSubsystem::FCheckpoint Quests;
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
    if (SimThread) SimThread->FinishDispatchedWork();
    if (SimThread && SimThread->FlushPopulationCommands()) {
        OnSimCommitted(false, SimulationRun);
    }
    FSaveFrame Frame(*this);
    if (!GatherConditions(Frame.Conditions, Failure)) return nullptr;
    // Between frames the clock keeps moving. Loading refuses a world with a record newer than its own time.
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
