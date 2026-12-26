#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "Itemization/Inventory/MythicResidentGear.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/MythicNpcEquipment.h"
#include "Itemization/MythicLootSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Serialization/MemoryWriter.h"

#include "Settings/MythicPersistenceSettings.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

namespace {
// The archive omits struct padding. Reject short sections before reserving rows.
constexpr int64 SerializedIdentityRowBytes = sizeof(uint8) + sizeof(FGuid) + sizeof(uint32) + sizeof(uint8)
    + sizeof(uint64) + sizeof(uint8);
constexpr int32 MaxSerializedIdentityRecords = 1'000'000;

void SerializeResident(FArchive &Ar, FMythicResidentRecord &Resident) {
    const auto &Limits = UMythicPersistenceSettings::Get();
    Ar << Resident.Faction.Index;
    Ar << Resident.RoleTag;
    Ar << Resident.HomeCell.X << Resident.HomeCell.Y;
    Ar << Resident.WorkCell.X << Resident.WorkCell.Y;
    Ar << Resident.LastCell.X << Resident.LastCell.Y;
    Ar << Resident.Name;
    Ar << Resident.VisualArchetype;
    Ar << Resident.DemographicFlags;
    Ar << Resident.bPossessionsClaimed;
    int32 PossessionCount = Resident.Possessions.Num();
    Ar << PossessionCount;
    if (PossessionCount < 0 || PossessionCount > Limits.MaxResidentPossessions) {
        Ar.SetError();
        return;
    }
    if (Ar.IsLoading()) {
        Resident.Possessions.SetNum(PossessionCount);
    }
    for (FMythicResidentPossession &Possession : Resident.Possessions) {
        Possession.Definition.SerializePath(Ar);
        Ar << Possession.Quantity;
    }
    int32 NumBytes = Resident.InventorySnapshot.Num();
    Ar << NumBytes;
    if (NumBytes < 0 || NumBytes > Limits.MaxResidentInventoryBytes) {
        Ar.SetError();
        return;
    }
    if (Ar.IsLoading()) {
        Resident.InventorySnapshot.SetNumUninitialized(NumBytes);
    }
    if (NumBytes > 0) {
        Ar.Serialize(Resident.InventorySnapshot.GetData(), NumBytes);
    }
}
}

bool UMythicPersistentNPCRegistry::IsValidProvenance(
    const EMythicEntityIdentityProvenance Provenance) {
    return Provenance > EMythicEntityIdentityProvenance::Invalid
           && Provenance <= EMythicEntityIdentityProvenance::Runtime;
}

FMythicEntityId UMythicPersistentNPCRegistry::AllocateEntityIdentity(
    const uint32 NameSeed,
    const EMythicEntityIdentityProvenance Provenance) {
    check(IsInGameThread());

    if (!IsValidProvenance(Provenance)) {
        UE_LOG(LogMythLivingWorld, Error,
               TEXT("Identity allocation rejected invalid provenance %u."),
               static_cast<uint8>(Provenance));
        return FMythicEntityId();
    }

    const int32 MaxGuidAllocationAttempts = UMythicIdentitySettings::Get().MaxGuidAllocationAttempts;
    for (int32 Attempt = 0; Attempt < MaxGuidAllocationAttempts; ++Attempt) {
        const FMythicEntityId Candidate = FMythicEntityId::FromAuthorityGuid(
            EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
        if (!Candidate.IsValid() || IdentityRecordIndex.Contains(Candidate)) {
            continue;
        }

        return RegisterIdentity(Candidate, NameSeed, Provenance) ? Candidate : FMythicEntityId();
    }

    UE_LOG(LogMythLivingWorld, Error,
           TEXT("Failed to allocate a collision-free canonical identity after %d attempts."),
           MaxGuidAllocationAttempts);
    return FMythicEntityId();
}

bool UMythicPersistentNPCRegistry::RegisterIdentity(
    const FMythicEntityId &EntityId, uint32 NameSeed, EMythicEntityIdentityProvenance Provenance) {
    if (!EntityId.IsValid() || IdentityRecordIndex.Contains(EntityId)
        || IdentityRecords.Num() >= MaxSerializedIdentityRecords
        || NextIdentityAllocationSequence == 0 || NextIdentityAllocationSequence == MAX_uint64) {
        UE_LOG(LogMythLivingWorld, Error, TEXT("LivingWorld could not register entity %s."), *EntityId.ToDebugString());
        return false;
    }

    FMythicPersistentEntityIdentityRecord Record;
    Record.EntityId = EntityId;
    Record.NameSeed = NameSeed;
    Record.Provenance = Provenance;
    Record.AllocationSequence = NextIdentityAllocationSequence++;
    IdentityRecordIndex.Add(EntityId, IdentityRecords.Add(Record));
    return true;
}

FMythicEntityId UMythicPersistentNPCRegistry::GetOrCreateAuthoredIdentity(const FGuid &DefinitionId) {
    check(IsInGameThread());
    const FMythicEntityId Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, DefinitionId);
    if (!Id.IsValid()) {
        return FMythicEntityId();
    }
    if (const FMythicPersistentEntityIdentityRecord *Record = FindIdentityRecord(Id)) {
        return Record->Provenance == EMythicEntityIdentityProvenance::AuthoredNPC ? Id : FMythicEntityId();
    }
    return RegisterIdentity(Id, GetTypeHash(DefinitionId), EMythicEntityIdentityProvenance::AuthoredNPC)
        ? Id : FMythicEntityId();
}

bool UMythicPersistentNPCRegistry::SetOrigin(const FMythicEntityId& EntityId, const FMythicNpcOrigin& Origin) {
    check(IsInGameThread());
    const int32* Index = IdentityRecordIndex.Find(EntityId);
    if (!Index || !Origin.IsSet() || !Origin.Kind.IsValid()) return false;
    auto& Record = IdentityRecords[*Index];
    if (Record.IsPermaDead() || Record.Origin.IsSet()) return false;
    Record.Origin = Origin;
    return true;
}

bool UMythicPersistentNPCRegistry::AddResident(
    const FMythicEntityId &EntityId, const FMythicResidentRecord &Resident) {
    const auto &Limits = UMythicPersistenceSettings::Get();
    check(IsInGameThread());
    const FMythicPersistentEntityIdentityRecord *Identity = FindIdentityRecord(EntityId);
    if (!Identity || (Identity->Provenance != EMythicEntityIdentityProvenance::SettlementPopulation
        && Identity->Provenance != EMythicEntityIdentityProvenance::RouteTraveler && !Identity->IsPlaced())
        || Residents.Contains(EntityId) || (!Resident.Faction.IsValid() && !Identity->IsPlaced()) || !Resident.RoleTag.IsValid()
        || Resident.Possessions.Num() > Limits.MaxResidentPossessions) {
        return false;
    }
    Residents.Add(EntityId, Resident);
    if (Identity->IsPermaDead()) {
        ++DeceasedResidentCount;
    } else {
        ResidentsByHome.FindOrAdd(Resident.HomeCell).Add(EntityId);
        ++LivingByFaction.FindOrAdd(Resident.Faction);
    }
    return true;
}

bool UMythicPersistentNPCRegistry::MoveResident(const FMythicEntityId &EntityId, const FMythicCellCoord &Home, const FMythicCellCoord &Work) {
    check(IsInGameThread());
    auto *Resident = Residents.Find(EntityId);
    if (!Resident || IsPermaDead(EntityId)) return false;
    ResidentsByHome.FindChecked(Resident->HomeCell).RemoveSingle(EntityId);
    ResidentsByHome.FindOrAdd(Home).Add(EntityId);
    Resident->HomeCell = Home;
    Resident->WorkCell = Work;
    return true;
}

bool UMythicPersistentNPCRegistry::SetResidentFaction(const FMythicEntityId &EntityId, FMythicFactionId Faction) {
    check(IsInGameThread());
    auto *Resident = Residents.Find(EntityId);
    if (!Resident || !Faction.IsValid() || Resident->Faction == Faction || IsPermaDead(EntityId)) return false;
    --LivingByFaction.FindChecked(Resident->Faction);
    ++LivingByFaction.FindOrAdd(Faction);
    Resident->Faction = Faction;
    return true;
}

void UMythicPersistentNPCRegistry::SetDemographics(const FMythicEntityId &EntityId, uint8 DemographicFlags) {
    check(IsInGameThread());
    if (auto *Resident = Residents.Find(EntityId)) Resident->DemographicFlags = DemographicFlags;
}

const FMythicResidentRecord *UMythicPersistentNPCRegistry::FindResident(const FMythicEntityId &EntityId) const {
    return Residents.Find(EntityId);
}

const FMythicResidentRecord *UMythicPersistentNPCRegistry::FindNpcInventory(const FMythicEntityId &EntityId) const {
    const auto *Resident = FindResident(EntityId);
    return Resident ? Resident : TemporaryNpcInventories.Find(EntityId);
}

FMythicResidentRecord *UMythicPersistentNPCRegistry::FindMutableNpcInventory(const FMythicEntityId &EntityId) {
    auto *Resident = Residents.Find(EntityId);
    return Resident ? Resident : TemporaryNpcInventories.Find(EntityId);
}

void UMythicPersistentNPCRegistry::DiscardTemporaryNpcInventory(const FMythicEntityId &EntityId) {
    TemporaryNpcInventories.Remove(EntityId);
}

bool UMythicPersistentNPCRegistry::CommitEquipment(const FMythicEntityId &Id, bool bRelease) {
    auto *Resident = FindMutableNpcInventory(Id);
    if (!Resident || !Resident->Gear) return true;
    if (!Resident->Gear->Commit(*this, Id, *Resident)) return false;
    if (bRelease) Resident->Gear.Reset();
    return true;
}

bool UMythicPersistentNPCRegistry::FlushEquipment(const FMythicEntityId &Id, bool bRelease) {
    if (!CommitEquipment(Id, bRelease)) return false;
    auto *Record = FindMutableNpcInventory(Id);
    if (!Record || !Record->Possessions.ContainsByPredicate([](const auto &Item) { return Item.Issued.IsValid(); })) return true;
    auto *World = GetWorld();
    auto *Factory = World ? UGameInstance::GetSubsystem<UMythicItemFactorySubsystem>(World->GetGameInstance()) : nullptr;
    const auto *Profile = UMythicLootSettings::Get().NpcInventory.Get();
    if (!Factory || !Profile || !Record->InventorySnapshot.IsEmpty()) return false;
    TArray<FMythicInventorySlotEntry> Layout;
    FMythicInventorySlotEntry::VisitProfile(*Profile, [&](const auto &Slot) { Layout.Add(Slot); });
    TArray<FMythicInventoryRestoreSlot> Staged;
    FSerializedInventoryData Data;
    TArray<uint8> Snapshot;
    const auto Possessions = Record->Possessions;
    if (!FMythicNpcEquipment::Stage(*Factory, *this, Id, Possessions, Layout, Staged)
        || !Data.WriteResident(Layout, Id, Snapshot)
        || Snapshot.Num() > UMythicPersistenceSettings::Get().MaxResidentInventoryBytes) return false;
    Record = FindMutableNpcInventory(Id);
    if (!Record || Record->bPossessionsClaimed || !Record->InventorySnapshot.IsEmpty()) return false;
    Record->InventorySnapshot = MoveTemp(Snapshot);
    for (auto &Entry : Record->Possessions) Entry.Issued.Reset();
    return true;
}

TConstArrayView<FMythicEntityId> UMythicPersistentNPCRegistry::FindResidentsAtHome(const FMythicCellCoord &Cell) const {
    const TArray<FMythicEntityId> *Found = ResidentsByHome.Find(Cell);
    return Found ? TConstArrayView<FMythicEntityId>(*Found) : TConstArrayView<FMythicEntityId>();
}

void UMythicPersistentNPCRegistry::UpdateResidentCell(const FMythicEntityId &EntityId, const FMythicCellCoord &Cell) {
    check(IsInGameThread());
    if (FMythicResidentRecord *Resident = Residents.Find(EntityId)) {
        Resident->LastCell = Cell;
    }
}

FMythicPendingPossessions *UMythicPersistentNPCRegistry::FindPossessions(const FMythicEntityId &Id) const {
    const auto *Entry = PendingPossessions.Find(Id);
    return Entry ? Entry->Get() : nullptr;
}

bool UMythicPersistentNPCRegistry::HasPendingPossessions(const FMythicEntityId &Id, const FGuid &Incident) const {
    const auto *Pending = FindPossessions(Id);
    return Pending && Pending->Incident == Incident;
}

FMythicPendingPossessions &UMythicPersistentNPCRegistry::AddPossessions(const FMythicEntityId &Id) {
    auto &Entry = PendingPossessions.Add(Id, MakeUnique<FMythicPendingPossessions>());
    Entry->OrderIndex = PossessionOrder.Add(Id);
    return *Entry;
}

void UMythicPersistentNPCRegistry::CompletePossessions(const FMythicEntityId &Id) {
    if (auto *Pending = FindPossessions(Id)) {
        const int32 Index = Pending->OrderIndex;
        PossessionOrder.RemoveAtSwap(Index, 1, EAllowShrinking::No);
        if (PossessionOrder.IsValidIndex(Index)) FindPossessions(PossessionOrder[Index])->OrderIndex = Index;
        PendingPossessions.Remove(Id);
    }
    if (auto *Resident = Residents.Find(Id)) {
        Resident->Gear.Reset();
        Resident->Carried.Reset();
        Resident->InventorySnapshot.Empty();
        Resident->Possessions.Empty();
        Resident->bPossessionsClaimed = true;
    }
    DiscardTemporaryNpcInventory(Id);
}

const FMythicPersistentEntityIdentityRecord *
UMythicPersistentNPCRegistry::FindIdentityRecord(
    const FMythicEntityId &EntityId) const {
    if (!EntityId.IsValid()
        || EntityId.GetDomain() != EMythicEntityDomain::LivingWorld) {
        return nullptr;
    }

    const int32 *RecordIndex = IdentityRecordIndex.Find(EntityId);
    return RecordIndex && IdentityRecords.IsValidIndex(*RecordIndex)
               ? &IdentityRecords[*RecordIndex]
               : nullptr;
}

bool UMythicPersistentNPCRegistry::MarkRetainedByLearnedDossier(
    const FMythicEntityId &EntityId) {
    check(IsInGameThread());
    const int32 *FoundIndex = IdentityRecordIndex.Find(EntityId);
    if (!FoundIndex || !IdentityRecords.IsValidIndex(*FoundIndex)) {
        return false;
    }

    IdentityRecords[*FoundIndex].Retention |=
        EMythicEntityIdentityRetention::LearnedDossier;
    return true;
}

bool UMythicPersistentNPCRegistry::IsRetainedByLearnedDossier(
    const FMythicEntityId &EntityId) const {
    const FMythicPersistentEntityIdentityRecord *Record =
        FindIdentityRecord(EntityId);
    return Record
           && EnumHasAnyFlags(Record->Retention,
                              EMythicEntityIdentityRetention::LearnedDossier);
}

bool UMythicPersistentNPCRegistry::AssignHabitat(const FMythicHabitatSlot &Slot, const FMythicEntityId &Id,
                                                 double Now, double Delay) {
    check(IsInGameThread());
    const int32 *Index = IdentityRecordIndex.Find(Id);
    if (!Index || !FMath::IsFinite(Now) || Now < 0. || !FMath::IsFinite(Delay) || Delay <= 0.
        || Slot.Cell.X < 0 || Slot.Cell.Y < 0 || Slot.Anchor.ContainsNaN()
        || (!Slot.bAtAnchor && !Slot.Anchor.IsZero())) return false;
    auto &Record = IdentityRecords[*Index];
    if (Record.Provenance != EMythicEntityIdentityProvenance::NpcEcology || !Record.Origin.IsSet()
        || Record.Origin.Kind != Slot.Kind || Record.Habitat.IsValidId() || Record.IsPermaDead()) return false;

    if (auto *Previous = Habitats.Find(Slot)) {
        if (!Previous->CanReplace(Now, Delay)) return false;
        IdentityRecords[IdentityRecordIndex.FindChecked(Previous->Id)].Habitat = {};
        *Previous = {Id};
    } else {
        Habitats.Add(Slot, FMythicHabitatMember{Id});
    }
    Record.Habitat = Habitats.FindId(Slot);
    return true;
}

bool UMythicPersistentNPCRegistry::ReleaseUnreferencedEntityIdentity(
    const FMythicEntityId &EntityId) {
    check(IsInGameThread());
    const int32 *FoundIndex = IdentityRecordIndex.Find(EntityId);
    if (!FoundIndex || IdentityRecords[*FoundIndex].Retention != EMythicEntityIdentityRetention::None
        || IdentityRecords[*FoundIndex].Habitat.IsValidId() || Residents.Contains(EntityId)) {
        return false;
    }

    const int32 RemovedIndex = *FoundIndex;
    const int32 LastIndex = IdentityRecords.Num() - 1;
    DiscardTemporaryNpcInventory(EntityId);
    IdentityRecordIndex.Remove(EntityId);
    if (RemovedIndex != LastIndex) {
        const FMythicEntityId MovedEntityId = IdentityRecords[LastIndex].EntityId;
        IdentityRecords.RemoveAtSwap(RemovedIndex, 1, EAllowShrinking::No);
        IdentityRecordIndex.FindChecked(MovedEntityId) = RemovedIndex;
    }
    else {
        IdentityRecords.Pop(EAllowShrinking::No);
    }
    return true;
}

bool UMythicPersistentNPCRegistry::KeepsHistory(const FMythicPersistentEntityIdentityRecord &Identity) const {
    return Residents.Contains(Identity.EntityId) || Identity.Provenance == EMythicEntityIdentityProvenance::SettlementPopulation
        || Identity.Provenance == EMythicEntityIdentityProvenance::AuthoredNPC
        || Identity.Provenance == EMythicEntityIdentityProvenance::DesignerSpawner
        || EnumHasAnyFlags(Identity.Retention, EMythicEntityIdentityRetention::LearnedDossier);
}

bool UMythicPersistentNPCRegistry::RegisterDeath(
    const FMythicEntityId &EntityId,
    const FMythicFactionId &Faction,
    const FGameplayTag &RoleTag,
    const FMythicCellCoord &Cell,
    const double DeathTime, FGameplayTag Cause, bool bUnseen) {
    check(IsInGameThread());

    if (!FMath::IsFinite(DeathTime) || DeathTime < 0.) {
        return false;
    }
    const int32 *Index = IdentityRecordIndex.Find(EntityId);
    if (!Index) {
        UE_LOG(LogMythLivingWorld, Error,
               TEXT("Permanent death rejected an invalid or unregistered canonical entity ID."));
        return false;
    }
    auto &Identity = IdentityRecords[*Index];
    if (Identity.IsPermaDead()) {
        return false;
    }

    if (Identity.Habitat.IsValidId()) Habitats.Get(Identity.Habitat).Value.LostAt = DeathTime;
    Identity.Retention |= EMythicEntityIdentityRetention::PermanentDeath;
    ++PermanentDeathCount;
    if (const auto *Resident = Residents.Find(EntityId)) {
        ResidentsByHome.FindChecked(Resident->HomeCell).RemoveSingle(EntityId);
        --LivingByFaction.FindChecked(Resident->Faction);
        ++DeceasedResidentCount;
    }

    // Ambient history ages out with the World Record. Its identity stays terminal for late claims and restores.
    if (KeepsHistory(Identity)) {
        auto &Record = PersistentDeaths.AddDefaulted_GetRef();
        Record.EntityId = EntityId;
        Record.Faction = Faction;
        Record.RoleTag = RoleTag;
        Record.DeathTime = DeathTime;
        Record.DeathCell = Cell;
        Record.Cause = Cause;
        Record.bUnseen = bUnseen;
    }
    return true;
}

int32 UMythicPersistentNPCRegistry::AllocateNameSeedSerial() {
    check(IsInGameThread());
    const int32 Serial = static_cast<int32>(NextNameSeedSerial);
    ++NextNameSeedSerial;
    return Serial;
}

void UMythicPersistentNPCRegistry::ResetSerializedState() {
    TemporaryNpcInventories.Reset();
    PendingPossessions.Reset();
    PossessionOrder.Reset();
    NextPossession = 0;
    Habitats.Reset();
    IdentityRecords.Reset();
    IdentityRecordIndex.Reset();
    PermanentDeathCount = 0;
    PersistentDeaths.Reset();
    Residents.Reset();
    ResidentsByHome.Reset();
    LivingByFaction.Reset();
    DeceasedResidentCount = 0;
    NextNameSeedSerial = 0;
    NextIdentityAllocationSequence = 1;
}

bool UMythicPersistentNPCRegistry::RebuildIdentityIndex() {
    IdentityRecordIndex.Reset();
    IdentityRecordIndex.Reserve(IdentityRecords.Num());
    PermanentDeathCount = 0;

    TSet<uint64> AllocationSequences;
    AllocationSequences.Reserve(IdentityRecords.Num());
    uint64 MaxAllocationSequence = 0;
    for (int32 Index = 0; Index < IdentityRecords.Num(); ++Index) {
        const FMythicPersistentEntityIdentityRecord &Record = IdentityRecords[Index];
        if (!Record.EntityId.IsValid()
            || Record.EntityId.GetDomain() != EMythicEntityDomain::LivingWorld
            || !IsValidProvenance(Record.Provenance)
            || Record.AllocationSequence == 0
            || IdentityRecordIndex.Contains(Record.EntityId)
            || AllocationSequences.Contains(Record.AllocationSequence)) {
            return false;
        }

        IdentityRecordIndex.Add(Record.EntityId, Index);
        PermanentDeathCount += Record.IsPermaDead();
        AllocationSequences.Add(Record.AllocationSequence);
        MaxAllocationSequence = FMath::Max(MaxAllocationSequence,
                                            Record.AllocationSequence);
    }

    return NextIdentityAllocationSequence > MaxAllocationSequence
           && NextIdentityAllocationSequence != 0;
}

bool UMythicPersistentNPCRegistry::SerializePossessions(FArchive &Ar) {
    const auto &Limits = UMythicPersistenceSettings::Get();
    int32 Count = PossessionOrder.Num();
    Ar << Count;
    if (Ar.IsError() || Count < 0 || Count > PermanentDeathCount) return false;
    for (int32 Index = 0; Index < Count; ++Index) {
        FMythicEntityId Id;
        if (Ar.IsSaving()) Id = PossessionOrder[Index];
        Id.SerializeAuthority(Ar);
        if (!IsPermaDead(Id) || (Ar.IsLoading() && PendingPossessions.Contains(Id))) return false;
        auto &Pending = Ar.IsLoading() ? AddPossessions(Id) : *FindPossessions(Id);
        int32 NumLines = Pending.Lines.Num();
        Ar << Pending.Incident << Pending.Map << Pending.Location << NumLines;
        if (Ar.IsError() || !Pending.Incident.IsValid() || Pending.Map.IsNone() || Pending.Location.ContainsNaN()
            || NumLines <= 0 || NumLines > Limits.MaxInventorySlots) return false;
        if (Ar.IsLoading()) Pending.Lines.SetNum(NumLines);
        int64 Total = 0;
        for (int32 LineIndex = 0; LineIndex < Pending.Lines.Num(); ++LineIndex) {
            auto &Line = Pending.Lines[LineIndex];
            if (Ar.IsSaving() && Line.Authored.Issued) {
                auto *World = GetWorld();
                TStrongObjectPtr<UMythicItemInstance> Item;
                if (!World || !Line.Stage(*World, Id, LineIndex, Item)) return false;
            }
            auto &Bytes = Line.Item.ByteData;
            int32 Size = Bytes.Num();
            Line.Authored.Definition.SerializePath(Ar);
            Ar << Line.Authored.Quantity;
            Line.Item.ItemClass.SerializePath(Ar);
            Ar << Size;
            Total += Size;
            if (Ar.IsError() || Size < 0 || Size > Limits.MaxItemBytes
                || Total > Limits.MaxInventoryBytes || (Size > 0) != Line.Item.ItemClass.IsValid()
                || (!Size && (!Line.Authored.Definition.IsValid() || Line.Authored.Quantity <= 0))) return false;
            if (Ar.IsLoading()) Bytes.SetNumUninitialized(Size);
            if (Size) Ar.Serialize(Bytes.GetData(), Size);
            if (Ar.IsError()) return false;
        }
    }
    return true;
}

void UMythicPersistentNPCRegistry::InstallCheckpoint(UMythicPersistentNPCRegistry &Pending) {
    check(CanReplaceCheckpoint());
    TemporaryNpcInventories.Reset();
    Habitats = MoveTemp(Pending.Habitats);
    IdentityRecords = MoveTemp(Pending.IdentityRecords);
    IdentityRecordIndex = MoveTemp(Pending.IdentityRecordIndex);
    PermanentDeathCount = Pending.PermanentDeathCount;
    PersistentDeaths = MoveTemp(Pending.PersistentDeaths);
    Residents = MoveTemp(Pending.Residents);
    ResidentsByHome = MoveTemp(Pending.ResidentsByHome);
    DeceasedResidentCount = Pending.DeceasedResidentCount;
    LivingByFaction = MoveTemp(Pending.LivingByFaction);
    PendingPossessions = MoveTemp(Pending.PendingPossessions);
    PossessionOrder = MoveTemp(Pending.PossessionOrder);
    NextPossession = Pending.NextPossession;
    NextNameSeedSerial = Pending.NextNameSeedSerial;
    NextIdentityAllocationSequence = Pending.NextIdentityAllocationSequence;
}

namespace {
void SerializeIdentityTable(FArchive &Ar, uint32 &NextNameSeedSerial, uint64 &NextIdentityAllocationSequence,
                            TArray<FMythicPersistentEntityIdentityRecord> &IdentityRecords) {
    constexpr int32 Schema = UMythicPersistentNPCRegistry::SaveVersion;
    int32 Version = Schema;
    Ar << Version;
    if (Ar.IsError() || Version != Schema) {
        Ar.SetError();
        return;
    }

    Ar << NextNameSeedSerial;
    Ar << NextIdentityAllocationSequence;

    int32 IdentityCount = IdentityRecords.Num();
    Ar << IdentityCount;
    if (Ar.IsError() || IdentityCount < 0 || IdentityCount > MaxSerializedIdentityRecords) {
        Ar.SetError();
        return;
    }

    if (Ar.IsLoading()) {
        const int64 Offset = Ar.Tell();
        const int64 End = Ar.TotalSize();
        if (Offset < 0 || End < Offset || IdentityCount > (End - Offset) / SerializedIdentityRowBytes) {
            Ar.SetError();
            return;
        }
        IdentityRecords.Reset(IdentityCount);
        IdentityRecords.SetNum(IdentityCount);
    }
    for (FMythicPersistentEntityIdentityRecord &Record : IdentityRecords) {
        Record.EntityId.SerializeAuthority(Ar);
        Ar << Record.NameSeed;
        Ar << Record.Origin.CombatLevel;
        if (Record.Origin.IsSet()) {
            Ar << Record.Origin.Kind << Record.Origin.Role << Record.Origin.Faction.Index << Record.Origin.Assignment;
            const auto& Origin = Record.Origin;
            if (!Origin.Kind.IsValid()) Ar.SetError();
            if (Origin.Assignment.IsValid()) {
                const auto& Roles = MythicNpcSpawner::GetRoles();
                const auto* Job = Roles.FindAssignment(Origin.Assignment);
                if (!Job || Origin.Kind != Roles.Kind || Origin.Role != Job->Role) Ar.SetError();
            }
        } else if (Record.Origin.CombatLevel < 0) {
            Ar.SetError();
        }
        if (Ar.IsError()) return;

        uint8 Provenance = static_cast<uint8>(Record.Provenance);
        Ar << Provenance;
        if (Ar.IsLoading()) {
            Record.Provenance =
                static_cast<EMythicEntityIdentityProvenance>(Provenance);
        }

        Ar << Record.AllocationSequence;

        uint8 Retention = static_cast<uint8>(Record.Retention);
        Ar << Retention;
        if (Ar.IsLoading()) {
            constexpr uint8 AllowedRetention = static_cast<uint8>(
                EMythicEntityIdentityRetention::LearnedDossier | EMythicEntityIdentityRetention::PermanentDeath);
            if ((Retention & ~AllowedRetention) != 0) {
                Ar.SetError();
                return;
            }
            Record.Retention =
                static_cast<EMythicEntityIdentityRetention>(Retention);
        }
    }
}
}

bool UMythicPersistentNPCRegistry::CaptureCheckpoint(FCheckpoint &Pending) {
    if (!CanReplaceCheckpoint() || IdentityRecords.Num() > MaxSerializedIdentityRecords) return false;
    Pending.NextName = NextNameSeedSerial;
    Pending.NextIdentity = NextIdentityAllocationSequence;
    Pending.Identities = IdentityRecords;
    // Asset paths and active possessions still resolve against the game-thread inventory owner.
    FMemoryWriter Writer(Pending.Details);
    SerializeDetails(Writer);
    return !Writer.IsError();
}

void UMythicPersistentNPCRegistry::SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending) {
    check(Ar.IsSaving());
    SerializeIdentityTable(Ar, Pending.NextName, Pending.NextIdentity, Pending.Identities);
    if (!Ar.IsError()) Ar.Serialize(Pending.Details.GetData(), Pending.Details.Num());
}

void UMythicPersistentNPCRegistry::Serialize(FArchive &Ar) {
    if (!Ar.IsSaving() && !Ar.IsLoading()) {
        Super::Serialize(Ar);
        return;
    }
    if (!DeliveringPossessions.IsEmpty()) {
        Ar.SetError();
        return;
    }
    SerializeIdentityTable(Ar, NextNameSeedSerial, NextIdentityAllocationSequence, IdentityRecords);
    if (Ar.IsError()) {
        if (Ar.IsLoading()) ResetSerializedState();
        return;
    }
    if (Ar.IsLoading()) {
        TemporaryNpcInventories.Reset();
        PendingPossessions.Reset();
        PossessionOrder.Reset();
        NextPossession = 0;
        Residents.Reset();
        ResidentsByHome.Reset();
        LivingByFaction.Reset();
        DeceasedResidentCount = 0;
    }
    if (Ar.IsLoading() && !RebuildIdentityIndex()) {
        ResetSerializedState();
        Ar.SetError();
        return;
    }

    SerializeDetails(Ar);
}

bool UMythicPersistentNPCRegistry::SerializeHabitats(FArchive &Ar) {
    int32 Count = Habitats.Num();
    Ar << Count;
    if (Ar.IsError() || Count < 0 || Count > IdentityRecords.Num()) return false;

    const auto Transfer = [&Ar](FMythicHabitatSlot &Slot, int32 &Index, double &LostAt) {
        Ar << Index << Slot.Cell.X << Slot.Cell.Y << Slot.Member << Slot.bAtAnchor;
        if (Slot.bAtAnchor) Ar << Slot.Anchor;
        Ar << LostAt;
    };
    if (Ar.IsSaving()) {
        for (auto &[Slot, Member] : Habitats) {
            int32 Index = IdentityRecordIndex.FindChecked(Member.Id);
            Transfer(Slot, Index, Member.LostAt);
        }
        return !Ar.IsError();
    }

    Habitats.Reset();
    for (int32 Row = 0; Row < Count; ++Row) {
        FMythicHabitatSlot Slot;
        FMythicHabitatMember Member;
        int32 Index = INDEX_NONE;
        Transfer(Slot, Index, Member.LostAt);
        if (Ar.IsError() || !IdentityRecords.IsValidIndex(Index) || Slot.Cell.X < 0 || Slot.Cell.Y < 0
            || Slot.Anchor.ContainsNaN() || !FMath::IsFinite(Member.LostAt)) return false;
        auto &Record = IdentityRecords[Index];
        if (Record.Provenance != EMythicEntityIdentityProvenance::NpcEcology || !Record.Origin.IsSet()
            || Record.Habitat.IsValidId() || (Record.IsPermaDead() ? Member.LostAt < 0. : Member.LostAt != -1.)) return false;
        Slot.Kind = Record.Origin.Kind;
        if (Habitats.Contains(Slot)) return false;
        Member.Id = Record.EntityId;
        Habitats.Add(Slot, Member);
        Record.Habitat = Habitats.FindId(Slot);
    }
    return true;
}

void UMythicPersistentNPCRegistry::SerializeDetails(FArchive &Ar) {
    const int32 IdentityCount = IdentityRecords.Num();
    int32 DetailCount = PersistentDeaths.Num();
    Ar << DetailCount;
    if (Ar.IsError() || DetailCount < 0 || DetailCount > PermanentDeathCount) {
        if (Ar.IsLoading()) {
            ResetSerializedState();
        }
        Ar.SetError();
        return;
    }

    TBitArray<> Seen;
    if (Ar.IsLoading()) {
        PersistentDeaths.SetNum(DetailCount);
        if (DetailCount > 0) {
            Seen.Init(false, IdentityCount);
        }
    }
    for (auto &Record : PersistentDeaths) {
        // These indices refer to the identity table in this archive only. Runtime swap-removal cannot invalidate it.
        int32 Index = Ar.IsSaving() ? IdentityRecordIndex.FindChecked(Record.EntityId) : INDEX_NONE;
        Ar << Index;
        if (Ar.IsLoading()) {
            if (!IdentityRecords.IsValidIndex(Index) || !IdentityRecords[Index].IsPermaDead() || Seen[Index]) {
                ResetSerializedState();
                Ar.SetError();
                return;
            }
            Seen[Index] = true;
            Record.EntityId = IdentityRecords[Index].EntityId;
        }
        Ar << Record.Faction.Index;
        Ar << Record.RoleTag;
        Ar << Record.DeathTime;
        Ar << Record.DeathCell.X;
        Ar << Record.DeathCell.Y;
        Ar << Record.Cause;
        Ar << Record.bUnseen;
        if (Ar.IsLoading() && (Ar.IsError() || !FMath::IsFinite(Record.DeathTime))) {
            ResetSerializedState();
            Ar.SetError();
            return;
        }
    }

    if (!SerializeHabitats(Ar) || !SerializePossessions(Ar)) {
        if (Ar.IsLoading()) ResetSerializedState();
        Ar.SetError();
        return;
    }

    int32 ResidentCount = Residents.Num();
    Ar << ResidentCount;
    if (Ar.IsError() || ResidentCount < 0 || ResidentCount > IdentityCount) {
        if (Ar.IsLoading()) {
            ResetSerializedState();
        }
        Ar.SetError();
        return;
    }
    if (Ar.IsSaving()) {
        for (FMythicPersistentEntityIdentityRecord &Identity : IdentityRecords) {
            if (FMythicResidentRecord *Resident = Residents.Find(Identity.EntityId)) {
                if (!FlushEquipment(Identity.EntityId)) {
                    Ar.SetError();
                    return;
                }
                Identity.EntityId.SerializeAuthority(Ar);
                SerializeResident(Ar, *Resident);
            }
        }
        return;
    }

    Residents.Reserve(ResidentCount);
    for (int32 Index = 0; Index < ResidentCount; ++Index) {
        FMythicEntityId Id;
        FMythicResidentRecord Resident;
        Id.SerializeAuthority(Ar);
        SerializeResident(Ar, Resident);
        FSerializedInventoryData Inventory;
        if (Ar.IsError() || (!Resident.InventorySnapshot.IsEmpty() && !Inventory.ReadResident(Resident.InventorySnapshot, Id))
            || (PendingPossessions.Contains(Id)
            && (Resident.bPossessionsClaimed || !Resident.InventorySnapshot.IsEmpty() || !Resident.Possessions.IsEmpty()))
            || !AddResident(Id, Resident)) {
            ResetSerializedState();
            Ar.SetError();
            return;
        }
    }
}
