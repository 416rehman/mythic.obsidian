#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "Mass/MythicMassSignals.h"
#include "Mass/MythicNpcAgent.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
constexpr int32 MaxSerializedSpawnerStates = 1'000'000;
constexpr int32 MaxLiveNPCsPerSpawner = 65'536;

void BindPlacement(FMassEntityManager& Manager, const FMythicDesignerLiveNPC& Row) {
    Manager.AddFragmentToEntity(Row.Entity, FMythicPlacementFragment::StaticStruct());
    auto& Post = Manager.GetFragmentDataChecked<FMythicPlacementFragment>(Row.Entity);
    Post.Facing = Row.Placement.Rotator().Yaw;
    Post.bStationary = Row.bStationary;
    Post.NamedType = Row.NamedType;
}
}

void UMythicDesignerSpawnerRegistry::Initialize(UMythicLivingWorldSubsystem& Living) {
    WorldOwner = &Living;
    auto* Signals = Living.GetWorld()->GetSubsystem<UMassSignalSubsystem>();
    Signals->GetSignalDelegateByName(MythicMass::Died()).AddUObject(this, &ThisClass::OnDeath);
}

bool UMythicDesignerSpawnerRegistry::Spawn(FName Source, const FMythicPedSpawnRequest& Request,
    const FTransform& Feet, bool bStationary, bool bFinalLife) {
    if (!WorldOwner || Source.IsNone() || !Feet.IsValid() || Request.Purpose != EMythicPedPurpose::Designer) return false;
    auto* Mass = WorldOwner->GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || Mass->GetEntityManager().RequiresDeferredCommands()) return false;
    auto& Manager = Mass->GetMutableEntityManager();
    MythicPedFactory::FRoleBatch Roles;
    FMythicHumanoidPedData Ped;
    if (!MythicPedFactory::Resolve(*WorldOwner, Request, Roles)
        || !MythicPedFactory::PrepareSpawn(*WorldOwner, Request, Roles, Ped)) return false;

    const auto Id = Ped.Identity.GetEntityId();
    const auto Members = MythicPedFactory::CreateHumanoidEntities(Manager, MakeArrayView(&Ped, 1));
    if (Members.IsEmpty() || !WorldOwner->RegisterResident(Id, Ped.MakeResident())) {
        if (!Members.IsEmpty()) Manager.DestroyEntity(Members[0]);
        WorldOwner->TryRetireEntityIdentity(Id);
        return false;
    }
    auto& State = States.FindOrAdd(Source);
    const int32 Index = State.Alive.Add({Id, Feet, Members[0], bStationary || Roles.bPracticeTarget, Request.NamedType});
    Owners.Emplace(Id, TPair<FName, int32>(Source, Index));
    ++State.SpawnsEver;
    State.bFinalLife = bFinalLife;
    BindPlacement(Manager, State.Alive[Index]);
    return true;
}

bool UMythicDesignerSpawnerRegistry::Restore() {
    if (Owners.IsEmpty()) return true;
    auto* Mass = WorldOwner->GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    auto* Records = WorldOwner->GetPersistentNPCRegistry();
    const auto* Grid = WorldOwner->GetTerritoryGrid();
    if (!Records || !Grid || !Mass || Mass->GetEntityManager().RequiresDeferredCommands()) return false;
    auto& Manager = Mass->GetMutableEntityManager();
    TArray<FMythicHumanoidPedData> Peds;
    TArray<FMythicDesignerLiveNPC*> Rows;
    Peds.Reserve(Owners.Num());
    Rows.Reserve(Owners.Num());
    for (auto& Pair : States) {
        for (auto& Row : Pair.Value.Alive) {
            const auto* Identity = Records->FindIdentityRecord(Row.EntityId);
            const auto* Resident = Records->FindResident(Row.EntityId);
            if (!Identity || !Identity->IsPlaced() || Identity->IsPermaDead() || !Resident) return false;
            const auto Cell = Grid->WorldToCell(Row.Placement.GetLocation());
            if (!Grid->IsValidCoord(Cell)) return false;
            auto& Ped = Peds.AddDefaulted_GetRef();
            Ped.Identity = MythicPedFactory::ProjectResident(*Identity, *Resident, Cell, Identity->Origin.Kind);
            Ped.Identity.SpawnOverridePos = Row.Placement.GetLocation();
            Ped.Identity.bHasSpawnOverride = true;
            Ped.Schedule.HomeCell = Resident->HomeCell;
            Ped.Schedule.WorkCell = Resident->WorkCell;
            Rows.Add(&Row);
        }
    }
    const auto Members = MythicPedFactory::CreateHumanoidEntities(Manager, Peds);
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
    State.bPermaDead = State.bFinalLife;
    const int32 Index = Owner->Value;
    Owners.Remove(Id);
    auto& Rows = State.Alive;
    Rows.RemoveAtSwap(Index);
    if (Rows.IsValidIndex(Index)) Owners.FindChecked(Rows[Index].EntityId).Value = Index;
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
                Row.Placement = FTransform(FRotator(0., Post.Facing, 0.),
                    Id.bHasSpawnOverride ? Id.SpawnOverridePos : Grid->CellToWorld(Id.Cell));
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
        uint8 Perma = State.bPermaDead ? 1 : 0;
        Ar << State.SpawnsEver << Perma << State.LastDeathTime << State.bFinalLife;
        State.bPermaDead = !!Perma;
        if (State.SpawnsEver < 0 || Perma > 1 || !FMath::IsFinite(State.LastDeathTime)) { Ar.SetError(); return; }
        int32 Num = State.Alive.Num();
        Ar << Num;
        if (Num < 0 || Num > State.SpawnsEver || Num > MaxLiveNPCsPerSpawner) { Ar.SetError(); return; }
        if (Ar.IsLoading()) State.Alive.SetNum(Num);
        for (auto& Row : State.Alive) {
            FGuid Guid = Row.EntityId.GetAuthorityGuid();
            Ar << Guid << Row.Placement << Row.bStationary << Row.NamedType;
            if (!Guid.IsValid() || !Row.Placement.IsValid()) { Ar.SetError(); return; }
            if (Ar.IsLoading()) Row.EntityId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, Guid);
        }
    };
    if (Ar.IsSaving()) {
        for (auto& Pair : Pending.BySpawner) {
            FString Name = Pair.Key.ToString();
            Ar << Name;
            SerializeState(Pair.Value);
            if (Ar.IsError()) return;
        }
    } else if (Ar.IsLoading()) {
        auto &Loaded = Pending.BySpawner;
        auto &LoadedOwners = Pending.ByEntity;
        for (int32 i = 0; i < Count; ++i) {
            FString Name;
            Ar << Name;
            const FName Id(*Name);
            if (Id.IsNone() || Loaded.Contains(Id)) { Ar.SetError(); return; }
            auto& State = Loaded.Add(Id);
            SerializeState(State);
            if (Ar.IsError()) return;
            for (int32 j = 0; j < State.Alive.Num(); ++j) {
                const auto& Row = State.Alive[j];
                if (LoadedOwners.Contains(Row.EntityId)) { Ar.SetError(); return; }
                LoadedOwners.Emplace(Row.EntityId, TPair<FName, int32>(Id, j));
            }
        }
    }
}

void UMythicDesignerSpawnerRegistry::InstallCheckpoint(FCheckpoint &&Pending) {
    States = MoveTemp(Pending.BySpawner);
    Owners = MoveTemp(Pending.ByEntity);
}
