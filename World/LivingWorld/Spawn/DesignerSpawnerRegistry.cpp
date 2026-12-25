#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Mass/MythicMassSignals.h"
#include "Mass/MythicNpcAgent.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Spawn/MythicSpawnPointComponent.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Sites/MythicSiteComponent.h"
#include "World/Sites/MythicWorldSites.h"

namespace {
constexpr int32 MaxSerializedSpawnerStates = 1'000'000;
constexpr int32 MaxLiveNPCsPerSpawner = 65'536;

void BindPlacement(FMassEntityManager& Manager, const FMythicDesignerLiveNPC& Row) {
    Manager.AddFragmentToEntity(Row.Entity, FMythicPlacementFragment::StaticStruct());
    auto& Post = Manager.GetFragmentDataChecked<FMythicPlacementFragment>(Row.Entity);
    Post.Facing = Row.Placement.Rotator().Yaw;
    Post.bStationary = Row.bStationary;
}
}

void UMythicDesignerSpawnerRegistry::Initialize(UMythicLivingWorldSubsystem& Living) {
    WorldOwner = &Living;
    auto* Signals = Living.GetWorld()->GetSubsystem<UMassSignalSubsystem>();
    Signals->GetSignalDelegateByName(MythicMass::Died()).AddUObject(this, &ThisClass::OnDeath);
}

UMythicDesignerSpawnerRegistry* UMythicDesignerSpawnerRegistry::Find(const UWorld* World) {
    const auto* Living = World && World->GetNetMode() != NM_Client ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    return Living ? Living->GetDesignerSpawnerRegistry() : nullptr;
}

void UMythicDesignerSpawnerRegistry::Start() {
    FWorldDelegates::LevelAddedToWorld.AddUObject(this, &ThisClass::AddLevel);
    FWorldDelegates::PreLevelRemovedFromWorld.AddUObject(this, &ThisClass::RemoveLevel);
    auto* World = GetWorld();
    for (auto* Level : World->GetLevels()) AddLevel(Level, World);
}

void UMythicDesignerSpawnerRegistry::Stop() {
    FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
    FWorldDelegates::PreLevelRemovedFromWorld.RemoveAll(this);
    UMythicClockSubsystem::CancelHandle(GetWorld(), Cadence);
    Points.Reset();
}

void UMythicDesignerSpawnerRegistry::AddLevel(ULevel* Level, UWorld* World) {
    if (World != GetWorld() || !Level) return;
    UMythicSiteCell::VisitSpots<UMythicSpawnPointComponent>(*Level, [this](const auto& Settings, const FMythicSiteSpot& Spot) {
        AddPoint(UMythicWorldSites::MakeId(Spot.Id), Settings, Spot.Pose);
    });
}

void UMythicDesignerSpawnerRegistry::RemoveLevel(ULevel* Level, UWorld* World) {
    if (World != GetWorld() || !Level) return;
    UMythicSiteCell::VisitSpots<UMythicSpawnPointComponent>(*Level, [this](const auto&, const FMythicSiteSpot& Spot) {
        RemovePoint(UMythicWorldSites::MakeId(Spot.Id));
    });
}

void UMythicDesignerSpawnerRegistry::AddPoint(const FMythicEntityId& Id, const UMythicSpawnPointComponent& Settings, const FTransform& Pose) {
    if (!Id.IsValid()) return;
    Points.Add(Id, {&Settings, Pose});
    if (Cadence) return;
    Cadence = UMythicClockSubsystem::RegisterWorldCadence(GetWorld(), GetDefault<UMythicClockSettings>()->DesignerSpawnerCadenceId, {},
        FSimpleDelegate::CreateUObject(this, &ThisClass::FillPoints));
}

void UMythicDesignerSpawnerRegistry::RemovePoint(const FMythicEntityId& Id) {
    Points.Remove(Id);
    if (Points.IsEmpty()) UMythicClockSubsystem::CancelHandle(GetWorld(), Cadence);
}

void UMythicDesignerSpawnerRegistry::FillPoints() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicDesignerSpawnerRegistry_FillPoints);
    if (!WorldOwner->IsSystemActive()) return;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    for (const auto& [Id, Point] : Points) {
        const auto* Settings = Point.Settings.Get();
        if (!Settings) continue;
        if (const auto* State = States.Find(Id); State && (State->SpawnsEver >= Settings->GetLives()
            || State->Alive.Num() >= Settings->MaxConcurrent
            || (State->LastDeathTime > 0. && Now - State->LastDeathTime < Settings->RespawnCooldownSeconds))) continue;
        if (Settings->AreConditionsMet(*WorldOwner, Point.Pose.GetLocation())) Fill(Id, *Settings, Point.Pose);
    }
}

void UMythicDesignerSpawnerRegistry::Fill(const FMythicEntityId& Id, const UMythicSpawnPointComponent& Settings, const FTransform& Pose) {
    const auto* State = States.Find(Id);
    FMythicPlacementParams Search;
    Search.IdentitySeed = HashCombineFast(GetTypeHash(Id), State ? State->SpawnsEver : 0);
    Search.CellCenterXY = Pose.GetLocation();
    WorldOwner->GetRoleKind()->Body.SetDimensions(Search);
    FTransform Feet = Pose;
    if (Settings.bExactPlace) {
        Search.bRequireOutdoorSpace = false;
        Search.bRequireConcealment = false;
        if (MythicPlacement::CheckSpawn(GetWorld(), Search, Pose.GetLocation()) != EMythicSpawnPlacementResult::Ready) return;
    } else if (!MythicPlacement::FindValidSpawn(GetWorld(), Search, Feet)) {
        return;
    }
    Feet.AddToTranslation(-FVector::UpVector * (Search.CapsuleHalfHeight + UMythicIdentitySettings::Get().GroundClearance));
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Designer;
    Request.Assignment = Settings.Assignment;
    if (!Settings.Assignment.IsValid()) {
        Request.Role = Settings.ResidentRole;
        Request.Faction = Settings.Faction;
    }
    Request.Location = Feet.GetLocation();
    Request.Cell = WorldOwner->GetTerritoryGrid()->WorldToCell(Request.Location);
    if (Settings.bOnePerson) Request.AuthoredGuid = Id.GetAuthorityGuid();
    Spawn(Id, Request, Feet, Settings.bStationary);
}

bool UMythicDesignerSpawnerRegistry::Spawn(const FMythicEntityId& Source, const FMythicNpcSpawnRequest& Request,
    const FTransform& Feet, bool bStationary) {
    if (!WorldOwner || !Source.IsValid() || !Feet.IsValid() || Request.Purpose != EMythicNpcPurpose::Designer) return false;
    auto* Mass = WorldOwner->GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || Mass->GetEntityManager().RequiresDeferredCommands()) return false;
    auto& Manager = Mass->GetMutableEntityManager();
    MythicNpcSpawner::FSpawnPlan Roles;
    FMythicNpcSpawn NpcRow;
    if (!MythicNpcSpawner::Resolve(*WorldOwner, Request, Roles)
        || !MythicNpcSpawner::PrepareSpawn(*WorldOwner, Request, Roles, NpcRow)) return false;

    const auto Id = NpcRow.Identity.GetEntityId();
    const auto Members = MythicNpcSpawner::CreateNpcs(Manager, MakeArrayView(&NpcRow, 1));
    if (Members.IsEmpty() || !WorldOwner->RegisterResident(Id, NpcRow.MakeResident())) {
        if (!Members.IsEmpty()) Manager.DestroyEntity(Members[0]);
        WorldOwner->TryRetireEntityIdentity(Id);
        return false;
    }
    auto& State = States.FindOrAdd(Source);
    const int32 Index = State.Alive.Add({Id, Feet, Members[0], bStationary || Roles.bPracticeTarget});
    Owners.Emplace(Id, TPair<FMythicEntityId, int32>(Source, Index));
    ++State.SpawnsEver;
    BindPlacement(Manager, State.Alive[Index]);
    return true;
}

FMythicEntityId UMythicDesignerSpawnerRegistry::BindPost(const FMythicEntityId& Site, FGameplayTag Type,
    const FTransform& Feet, FPostChanged Changed) {
    if (!WorldOwner || !Site.IsValid() || !Type.IsValid() || !Feet.IsValid()) return {};
    const auto* State = Find(Site);
    if (!State) {
        FMythicNpcSpawnRequest Request;
        Request.Purpose = EMythicNpcPurpose::Designer;
        Request.Assignment = Type;
        Request.Location = Feet.GetLocation();
        Request.Cell = WorldOwner->GetTerritoryGrid()->WorldToCell(Request.Location);
        Request.AuthoredGuid = Site.GetAuthorityGuid();
        if (!Spawn(Site, Request, Feet, true)) return {};
        State = Find(Site);
    }
    if (!State || State->Alive.Num() != 1) return {};
    const auto& Row = State->Alive[0];
    const auto* Records = WorldOwner->GetPersistentNPCRegistry();
    const auto* Record = Records ? Records->FindIdentityRecord(Row.EntityId) : nullptr;
    if (!Row.bStationary || !Record || Record->Origin.Assignment != Type || Row.EntityId.GetAuthorityGuid() != Site.GetAuthorityGuid()
        || Posts.Contains(Row.EntityId)) return {};
    Posts.Add(Row.EntityId, MoveTemp(Changed));
    return Row.EntityId;
}

FMassEntityHandle UMythicDesignerSpawnerRegistry::FindEntity(const FMythicEntityId& Id) const {
    const auto* Owner = Owners.Find(Id);
    return Owner ? States.FindChecked(Owner->Key).Alive[Owner->Value].Entity : FMassEntityHandle{};
}

FMythicPostDuty UMythicDesignerSpawnerRegistry::ReadDuty(const FMythicEntityId& Id) const {
    const auto Entity = FindEntity(Id);
    if (!Entity.IsSet()) return {};
    const auto& Manager = WorldOwner->GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    if (!Manager.IsEntityActive(Entity) || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) return {};
    const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    const auto& Schedule = Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Entity);
    return {Identity.GetFaction(), Identity.GetRoleTag(),
        Schedule.Phase == EMythicSchedulePhase::Work && Identity.Cell == Schedule.WorkCell};
}

void UMythicDesignerSpawnerRegistry::NotifyDuty(const FMythicEntityId& Id) {
    if (auto* Changed = Posts.Find(Id)) Changed->ExecuteIfBound(ReadDuty(Id));
}

bool UMythicDesignerSpawnerRegistry::Restore() {
    if (Owners.IsEmpty()) return true;
    auto* Mass = WorldOwner->GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    auto* Records = WorldOwner->GetPersistentNPCRegistry();
    const auto* Grid = WorldOwner->GetTerritoryGrid();
    if (!Records || !Grid || !Mass || Mass->GetEntityManager().RequiresDeferredCommands()) return false;
    auto& Manager = Mass->GetMutableEntityManager();
    TArray<FMythicNpcSpawn> NpcRows;
    TArray<FMythicDesignerLiveNPC*> Rows;
    NpcRows.Reserve(Owners.Num());
    Rows.Reserve(Owners.Num());
    for (auto& Pair : States) {
        for (auto& Row : Pair.Value.Alive) {
            const auto* Identity = Records->FindIdentityRecord(Row.EntityId);
            const auto* Resident = Records->FindResident(Row.EntityId);
            if (!Identity || !Identity->IsPlaced() || Identity->IsPermaDead() || !Resident) return false;
            const auto Cell = Grid->WorldToCell(Row.Placement.GetLocation());
            if (!Grid->IsValidCoord(Cell)) return false;
            auto& NpcRow = NpcRows.AddDefaulted_GetRef();
            NpcRow.Identity = MythicNpcSpawner::ProjectResident(*Identity, *Resident, Cell, Identity->Origin.Kind);
            NpcRow.Identity.SpawnOverridePos = Row.Placement.GetLocation();
            NpcRow.Identity.bHasSpawnOverride = true;
            NpcRow.Schedule.HomeCell = Resident->HomeCell;
            NpcRow.Schedule.WorkCell = Resident->WorkCell;
            Rows.Add(&Row);
        }
    }
    const auto Members = MythicNpcSpawner::CreateNpcs(Manager, NpcRows);
    if (Members.Num() != Rows.Num()) return false;
    for (int32 i = 0; i < Members.Num(); ++i) {
        Rows[i]->Entity = Members[i];
        BindPlacement(Manager, *Rows[i]);
    }
    return true;
}

void UMythicDesignerSpawnerRegistry::OnDeath(FName, TConstArrayView<FMassEntityHandle> Entities) {
    if (Owners.IsEmpty()) return;
    const auto& Manager = WorldOwner->GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    for (const auto Entity : Entities) {
        if (!Manager.IsEntityActive(Entity)) continue;
        const auto* Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
        if (Identity) RemoveLive(Identity->GetEntityId());
    }
}

void UMythicDesignerSpawnerRegistry::RemoveLive(const FMythicEntityId& Id) {
    const auto* Owner = Owners.Find(Id);
    if (!Owner) return;
    auto& State = States.FindChecked(Owner->Key);
    State.LastDeathTime = UMythicClockSubsystem::Now(*WorldOwner->GetWorld());
    const int32 Index = Owner->Value;
    Owners.Remove(Id);
    auto& Rows = State.Alive;
    Rows.RemoveAtSwap(Index);
    if (Rows.IsValidIndex(Index)) Owners.FindChecked(Rows[Index].EntityId).Value = Index;
    FPostChanged Changed;
    if (Posts.RemoveAndCopyValue(Id, Changed)) Changed.ExecuteIfBound(FMythicPostDuty{});
}

void UMythicDesignerSpawnerRegistry::Serialize(FArchive& Ar) {
    FCheckpoint Pending;
    if (Ar.IsSaving() && !CaptureCheckpoint(Pending)) {
        Ar.SetError();
        return;
    }
    SerializeCheckpoint(Ar, Pending);
    if (Ar.IsLoading() && !Ar.IsError()) InstallCheckpoint(MoveTemp(Pending));
}

bool UMythicDesignerSpawnerRegistry::CaptureCheckpoint(FCheckpoint &Pending) {
    Pending.BySpawner = States;
    if (Owners.IsEmpty()) return true;
    const auto& Manager = WorldOwner->GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    const auto* Grid = WorldOwner->GetTerritoryGrid();
    for (auto& Pair : Pending.BySpawner) {
        for (auto& Row : Pair.Value.Alive) {
            if (!Manager.IsEntityActive(Row.Entity)) return false;
            const auto& Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Row.Entity);
            if (Id.GetEntityId() != Row.EntityId) return false;
            if (const auto* Pose = Manager.GetFragmentDataPtr<FTransformFragment>(Row.Entity)) {
                Row.Placement = Pose->GetTransform();
            } else {
                const auto& Post = Manager.GetFragmentDataChecked<FMythicPlacementFragment>(Row.Entity);
                Row.Placement = FTransform(FRotator(0., Post.Facing, 0.), Id.GetSimulatedPosition(*Grid));
            }
            Row.Entity.Reset();
        }
    }
    return true;
}

void UMythicDesignerSpawnerRegistry::SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending) {
    int32 Version = SaveVersion;
    Ar << Version;
    int32 Count = Pending.BySpawner.Num();
    Ar << Count;
    if (Version != SaveVersion || Count < 0 || Count > MaxSerializedSpawnerStates) {
        Ar.SetError();
        return;
    }
    auto SerializeState = [&](FMythicDesignerSpawnerState& State) {
        Ar << State.SpawnsEver << State.LastDeathTime;
        if (State.SpawnsEver < 0 || !FMath::IsFinite(State.LastDeathTime)) { Ar.SetError(); return; }
        int32 Num = State.Alive.Num();
        Ar << Num;
        if (Num < 0 || Num > State.SpawnsEver || Num > MaxLiveNPCsPerSpawner) { Ar.SetError(); return; }
        if (Ar.IsLoading()) State.Alive.SetNum(Num);
        for (auto& Row : State.Alive) {
            FGuid Guid = Row.EntityId.GetAuthorityGuid();
            Ar << Guid << Row.Placement << Row.bStationary;
            if (!Guid.IsValid() || !Row.Placement.IsValid()) { Ar.SetError(); return; }
            if (Ar.IsLoading()) Row.EntityId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, Guid);
        }
    };
    if (Ar.IsSaving()) {
        for (auto& Pair : Pending.BySpawner) {
            FMythicEntityId Id = Pair.Key;
            Id.SerializeAuthority(Ar);
            SerializeState(Pair.Value);
            if (Ar.IsError()) return;
        }
    } else if (Ar.IsLoading()) {
        auto &Loaded = Pending.BySpawner;
        auto &LoadedOwners = Pending.ByEntity;
        for (int32 i = 0; i < Count; ++i) {
            FMythicEntityId Id;
            Id.SerializeAuthority(Ar);
            if (!Id.IsValid() || Loaded.Contains(Id)) { Ar.SetError(); return; }
            auto& State = Loaded.Add(Id);
            SerializeState(State);
            if (Ar.IsError()) return;
            for (int32 j = 0; j < State.Alive.Num(); ++j) {
                const auto& Row = State.Alive[j];
                if (LoadedOwners.Contains(Row.EntityId)) { Ar.SetError(); return; }
                LoadedOwners.Emplace(Row.EntityId, TPair<FMythicEntityId, int32>(Id, j));
            }
        }
    }
}

void UMythicDesignerSpawnerRegistry::InstallCheckpoint(FCheckpoint &&Pending) {
    States = MoveTemp(Pending.BySpawner);
    Posts.Reset();
    Owners = MoveTemp(Pending.ByEntity);
}
