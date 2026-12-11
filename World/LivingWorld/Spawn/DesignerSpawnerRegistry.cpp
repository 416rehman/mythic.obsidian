#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "World/LivingWorld/LivingWorldTypes.h"

namespace {
constexpr int32 DesignerSpawnerRegistryVersion = 2;
constexpr int32 MaxSerializedSpawnerStates = 1'000'000;
constexpr int32 MaxLiveNPCsPerSpawner = 65'536;
}

bool UMythicDesignerSpawnerRegistry::RecordSpawn(FName DesignerId, const FMythicEntityId& Id, const FTransform& Placement) {
    if (DesignerId.IsNone() || Id.GetDomain() != EMythicEntityDomain::LivingWorld || !Placement.IsValid() || Owners.Contains(Id)) return false;
    auto& State = States.FindOrAdd(DesignerId);
    const int32 Index = State.Alive.Add({Id, Placement});
    ++State.SpawnsEver;
    Owners.Emplace(Id, TPair<FName, int32>(DesignerId, Index));
    return true;
}

void UMythicDesignerSpawnerRegistry::RecordPlacement(FName DesignerId, const FMythicEntityId& Id, const FTransform& Placement) {
    const auto* Owner = Owners.Find(Id);
    if (Owner && Owner->Key == DesignerId && Placement.IsValid()) States.FindChecked(DesignerId).Alive[Owner->Value].Placement = Placement;
}

void UMythicDesignerSpawnerRegistry::RemoveLive(FName DesignerId, const FMythicEntityId& Id) {
    const auto* Owner = Owners.Find(Id);
    if (!Owner || Owner->Key != DesignerId) return;
    const int32 Index = Owner->Value;
    Owners.Remove(Id);
    auto& Rows = States.FindChecked(DesignerId).Alive;
    Rows.RemoveAtSwap(Index);
    if (Rows.IsValidIndex(Index)) Owners.FindChecked(Rows[Index].EntityId).Value = Index;
}

void UMythicDesignerSpawnerRegistry::Serialize(FArchive& Ar) {
    int32 Version = DesignerSpawnerRegistryVersion;
    Ar << Version;
    int32 Count = States.Num();
    Ar << Count;
    if (Version < 1 || Version > DesignerSpawnerRegistryVersion || Count < 0 || Count > MaxSerializedSpawnerStates) {
        Ar.SetError();
        return;
    }
    auto SerializeState = [&](FMythicDesignerSpawnerState& State) {
        uint8 Perma = State.bPermaDead ? 1 : 0;
        Ar << State.SpawnsEver << Perma << State.LastDeathTime;
        State.bPermaDead = !!Perma;
        if (State.SpawnsEver < 0 || Perma > 1 || !FMath::IsFinite(State.LastDeathTime)) { Ar.SetError(); return; }
        if (Version == 1) return;
        int32 Num = State.Alive.Num();
        Ar << Num;
        if (Num < 0 || Num > State.SpawnsEver || Num > MaxLiveNPCsPerSpawner) { Ar.SetError(); return; }
        if (Ar.IsLoading()) State.Alive.SetNum(Num);
        for (auto& Row : State.Alive) {
            FGuid Guid = Row.EntityId.GetAuthorityGuid();
            Ar << Guid << Row.Placement;
            if (!Guid.IsValid() || !Row.Placement.IsValid()) { Ar.SetError(); return; }
            if (Ar.IsLoading()) Row.EntityId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, Guid);
        }
    };
    if (Ar.IsSaving()) {
        for (auto& Pair : States) {
            FString Name = Pair.Key.ToString();
            Ar << Name;
            SerializeState(Pair.Value);
            if (Ar.IsError()) return;
        }
    } else if (Ar.IsLoading()) {
        TMap<FName, FMythicDesignerSpawnerState> Loaded;
        decltype(Owners) LoadedOwners;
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
        States = MoveTemp(Loaded);
        Owners = MoveTemp(LoadedOwners);
    }
}
