#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

namespace {
constexpr int32 MaxSerializedIdentityRecords = 1'000'000;
constexpr int32 MaxGuidAllocationAttempts = 32;
constexpr int32 MaxResidentPossessions = 16;
constexpr int32 MaxResidentInventoryBytes = 1024 * 1024;

void SerializeEntityId(FArchive &Ar, FMythicEntityId &EntityId) {
    uint8 Domain = static_cast<uint8>(EntityId.GetDomain());
    FGuid Guid = EntityId.GetAuthorityGuid();

    Ar << Domain;
    Ar << Guid.A;
    Ar << Guid.B;
    Ar << Guid.C;
    Ar << Guid.D;

    if (Ar.IsLoading()) {
        EntityId = FMythicEntityId::FromAuthorityGuid(
            static_cast<EMythicEntityDomain>(Domain), Guid);
    }
}

void SerializeResident(FArchive &Ar, FMythicResidentRecord &Resident) {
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
    if (PossessionCount < 0 || PossessionCount > MaxResidentPossessions) {
        Ar.SetError();
        return;
    }
    if (Ar.IsLoading()) {
        Resident.Possessions.SetNum(PossessionCount);
    }
    for (FMythicResidentPossession &Possession : Resident.Possessions) {
        Ar << Possession.Definition;
        Ar << Possession.Quantity;
    }
    int32 NumBytes = Resident.InventorySnapshot.Num();
    Ar << NumBytes;
    if (NumBytes < 0 || NumBytes > MaxResidentInventoryBytes) {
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

bool UMythicPersistentNPCRegistry::AddResident(
    const FMythicEntityId &EntityId, const FMythicResidentRecord &Resident) {
    check(IsInGameThread());
    const FMythicPersistentEntityIdentityRecord *Identity = FindIdentityRecord(EntityId);
    if (!Identity || (Identity->Provenance != EMythicEntityIdentityProvenance::SettlementPopulation
        && Identity->Provenance != EMythicEntityIdentityProvenance::RouteTraveler)
        || Residents.Contains(EntityId) || !Resident.Faction.IsValid() || !Resident.RoleTag.IsValid()
        || Resident.Possessions.Num() > MaxResidentPossessions) {
        return false;
    }
    Residents.Add(EntityId, Resident);
    if (Identity->IsPermaDead()) {
        ++DeceasedResidentCount;
    } else {
        ResidentsByHome.FindOrAdd(Resident.HomeCell).Add(EntityId);
    }
    return true;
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

bool UMythicPersistentNPCRegistry::StoreResidentInventory(const FMythicEntityId &EntityId, TArray<uint8> Snapshot) {
    FMythicResidentRecord *Resident = FindMutableNpcInventory(EntityId);
    if (!Resident || IsPermaDead(EntityId) || Snapshot.IsEmpty() || Snapshot.Num() > MaxResidentInventoryBytes) {
        return false;
    }
    Resident->InventorySnapshot = MoveTemp(Snapshot);
    return true;
}

TConstArrayView<FMythicEntityId> UMythicPersistentNPCRegistry::FindResidentsAtHome(const FMythicCellCoord &Cell) const {
    const TArray<FMythicEntityId> *Found = ResidentsByHome.Find(Cell);
    return Found ? TConstArrayView<FMythicEntityId>(*Found) : TConstArrayView<FMythicEntityId>();
}

void UMythicPersistentNPCRegistry::AppendResidentItemAssets(TArray<FSoftObjectPath> &OutPaths) const {
    for (const auto &Pair : Residents) {
        if (!Pair.Value.bPossessionsClaimed && !IsPermaDead(Pair.Key)) {
            for (const FMythicResidentPossession &Possession : Pair.Value.Possessions) {
                OutPaths.AddUnique(Possession.Definition);
            }
        }
    }
}

void UMythicPersistentNPCRegistry::UpdateResidentCell(const FMythicEntityId &EntityId, const FMythicCellCoord &Cell) {
    check(IsInGameThread());
    if (FMythicResidentRecord *Resident = Residents.Find(EntityId)) {
        Resident->LastCell = Cell;
    }
}

bool UMythicPersistentNPCRegistry::MarkResidentPossessionsClaimed(const FMythicEntityId &EntityId) {
    check(IsInGameThread());
    FMythicResidentRecord *Resident = FindMutableNpcInventory(EntityId);
    if (!Resident || Resident->bPossessionsClaimed || !IsPermaDead(EntityId)) {
        return false;
    }
    Resident->bPossessionsClaimed = true;
    Resident->InventorySnapshot.Reset();
    return true;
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

bool UMythicPersistentNPCRegistry::ReleaseUnreferencedEntityIdentity(
    const FMythicEntityId &EntityId) {
    check(IsInGameThread());
    const int32 *FoundIndex = IdentityRecordIndex.Find(EntityId);
    if (!FoundIndex || IdentityRecords[*FoundIndex].Retention != EMythicEntityIdentityRetention::None
        || Residents.Contains(EntityId)) {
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
    const double WorldTime,
    UMythicLivingWorldSubsystem *OwningLWS, bool bAffectsFaction) {
    check(IsInGameThread());

    if (OwningLWS ? OwningLWS->GetPersistentNPCRegistry() != this || !OwningLWS->IsSystemActive()
                  : !FMath::IsFinite(WorldTime)) {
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

    double DeathTime = WorldTime;
    if (OwningLWS) {
        FMythicWorldEvent DeathEvent;
        DeathEvent.Cell = Cell;
        DeathEvent.PrimaryFaction = Faction;
        DeathEvent.EventTag = TAG_WORLD_EVENT_DEATH_PERMANENT;
        DeathEvent.VictimEntityId = EntityId;
        DeathEvent.VictimNameSeed = Identity.NameSeed;
        DeathEvent.CategoryFlags = EMythicEventCategory::Death;

        const FMythicDeathImpact Death{RoleTag, bAffectsFaction};
        if (!OwningLWS->SubmitWorldEvent(DeathEvent, nullptr, &Death)) {
            return false;
        }
        DeathTime = DeathEvent.WorldTime;
    }

    Identity.Retention |= EMythicEntityIdentityRetention::PermanentDeath;
    ++PermanentDeathCount;
    if (const auto *Resident = Residents.Find(EntityId)) {
        ResidentsByHome.FindChecked(Resident->HomeCell).RemoveSingle(EntityId);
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
    IdentityRecords.Reset();
    IdentityRecordIndex.Reset();
    PermanentDeathCount = 0;
    PersistentDeaths.Reset();
    Residents.Reset();
    ResidentsByHome.Reset();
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

void UMythicPersistentNPCRegistry::Serialize(FArchive &Ar) {
    int32 Version = SaveVersion;
    Ar << Version;
    if (Ar.IsLoading() && Version != SaveVersion) {
        ResetSerializedState();
        Ar.SetError();
        return;
    }

    Ar << NextNameSeedSerial;
    Ar << NextIdentityAllocationSequence;

    int32 IdentityCount = IdentityRecords.Num();
    Ar << IdentityCount;
    if (Ar.IsError() || IdentityCount < 0 || IdentityCount > MaxSerializedIdentityRecords) {
        if (Ar.IsLoading()) {
            ResetSerializedState();
        }
        Ar.SetError();
        return;
    }

    if (Ar.IsLoading()) {
        IdentityRecords.SetNum(IdentityCount);
        TemporaryNpcInventories.Reset();
        Residents.Reset();
        ResidentsByHome.Reset();
        DeceasedResidentCount = 0;
    }
    for (FMythicPersistentEntityIdentityRecord &Record : IdentityRecords) {
        SerializeEntityId(Ar, Record.EntityId);
        Ar << Record.NameSeed;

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
                ResetSerializedState();
                Ar.SetError();
                return;
            }
            Record.Retention =
                static_cast<EMythicEntityIdentityRetention>(Retention);
        }
    }

    if (Ar.IsLoading() && !RebuildIdentityIndex()) {
        ResetSerializedState();
        Ar.SetError();
        return;
    }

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
        if (Ar.IsLoading() && (Ar.IsError() || !FMath::IsFinite(Record.DeathTime))) {
            ResetSerializedState();
            Ar.SetError();
            return;
        }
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
                SerializeEntityId(Ar, Identity.EntityId);
                SerializeResident(Ar, *Resident);
            }
        }
        return;
    }

    Residents.Reserve(ResidentCount);
    for (int32 Index = 0; Index < ResidentCount; ++Index) {
        FMythicEntityId Id;
        FMythicResidentRecord Resident;
        SerializeEntityId(Ar, Id);
        SerializeResident(Ar, Resident);
        if (Ar.IsError() || !AddResident(Id, Resident)) {
            ResetSerializedState();
            Ar.SetError();
            return;
        }
    }
}
