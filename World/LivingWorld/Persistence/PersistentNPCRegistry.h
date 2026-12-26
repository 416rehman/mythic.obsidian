#pragma once

#include "CoreMinimal.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/NPCGeneration/MythicHabitat.h"
#include "PersistentNPCRegistry.generated.h"

class UMythicItemFactorySubsystem;
class UMythicLivingWorldSubsystem;

struct FMythicIssuedItem;
struct FMythicCreateItemRequest;
struct FMythicInventorySlotEntry;
enum class EMythicEntityIdentityRetention : uint8 {
    None = 0,
    LearnedDossier = 1 << 0,
    PermanentDeath = 1 << 1,
};
ENUM_CLASS_FLAGS(EMythicEntityIdentityRetention);

/** Authority allocation route that created a persistent LivingWorld entity identity. */
UENUM()
enum class EMythicEntityIdentityProvenance : uint8 {
    Invalid = 0,
    Encounter,
    NpcEcology,
    Domestic,
    SettlementPopulation,
    DynamicGroup,
    TerritoryPatrol,
    TerritoryTraveler,
    RouteTraveler,
    DesignerSpawner,
    AuthoredNPC,
    Runtime,
};

// Current territory, employment and allegiance can change. The first successful spawn fixes these facts.
struct MYTHIC_API FMythicNpcOrigin {
    FGameplayTag Kind;
    FGameplayTag Role;
    FMythicFactionId Faction;
    int32 CombatLevel = 0;
    FGameplayTag Assignment;

    bool IsSet() const { return CombatLevel > 0; }
};

/** Serialized authority record for one logical LivingWorld entity; NameSeed is generation data, never its key. */
USTRUCT()
struct MYTHIC_API FMythicPersistentEntityIdentityRecord {
    GENERATED_BODY()

    FMythicEntityId EntityId;

    uint32 NameSeed = 0;

    EMythicEntityIdentityProvenance Provenance = EMythicEntityIdentityProvenance::Invalid;

    FMythicNpcOrigin Origin;

    uint64 AllocationSequence = 0;
    FSetElementId Habitat;
    EMythicEntityIdentityRetention Retention = EMythicEntityIdentityRetention::None;

    bool IsPlaced() const {
        return Provenance == EMythicEntityIdentityProvenance::DesignerSpawner || Provenance == EMythicEntityIdentityProvenance::AuthoredNPC;
    }
    bool IsPermaDead() const { return EnumHasAnyFlags(Retention, EMythicEntityIdentityRetention::PermanentDeath); }
};

struct MYTHIC_API FMythicResidentPossession {
    FSoftObjectPath Definition;
    int32 Quantity = 1;
    TSharedPtr<FMythicIssuedItem> Issued;

    bool Issue(UMythicItemFactorySubsystem &Factory, const FMythicEntityId &Id, int32 Index);
    FMythicCreateItemRequest Request(const FMythicEntityId &Id, int32 Index) const;

    UMythicItemInstance *Materialize(UMythicItemFactorySubsystem &Factory, UObject &Outer,
                                    const FMythicEntityId &Id, int32 Index) const;
};

struct FMythicPossessionLine {
    // The authored roll is needed only until the first successful materialization.
    FMythicResidentPossession Authored;
    FSerializedItemData Item;

    bool Stage(UWorld &World, const FMythicEntityId &Id, int32 Index, TStrongObjectPtr<UMythicItemInstance> &Out);
};

struct FMythicPendingPossessions {
    FGuid Incident;
    FName Map;
    FVector Location = FVector::ZeroVector;
    TArray<FMythicPossessionLine> Lines;
    /** The last line, while it lies on the ground for players to take. */
    FMythicEntityId Drop;
    int32 OrderIndex = INDEX_NONE;
};

struct FMythicCarriedStack;
struct FMythicResidentGear;

struct MYTHIC_API FMythicResidentRecord {
    FMythicFactionId Faction;
    FGameplayTag RoleTag;
    FMythicCellCoord HomeCell;
    FMythicCellCoord WorkCell;
    FMythicCellCoord LastCell;
    FString Name;
    TArray<FMythicResidentPossession> Possessions;
    TArray<uint8> InventorySnapshot;
    TSharedPtr<FMythicResidentGear> Gear;
    /** What the belongings are, listed when somebody first asks. FMythicResidentPack keeps it in step. */
    TSharedPtr<TArray<FMythicCarriedStack>> Carried;
    uint8 VisualArchetype = 0;
    uint8 DemographicFlags = 0;
    bool bPossessionsClaimed = false;
};

/** Death details for persistent NPCs. The identity owns terminal status. */
USTRUCT()
struct MYTHIC_API FMythicPersistentDeathRecord {
    GENERATED_BODY()

    FMythicEntityId EntityId;

    FMythicFactionId Faction;

    FGameplayTag RoleTag;

    double DeathTime = 0.0;

    FMythicCellCoord DeathCell;

    /** Why somebody died whom nobody struck down, such as hunger. */
    FGameplayTag Cause;

    /** Nobody was near enough to see it. */
    bool bUnseen = false;
};

/**
 * Single authority allocator and serialized record store for LivingWorld logical entity identity.
 *
 * Canonical IDs never leave authority/private simulation state. Public presentation uses fresh opaque presentation
 * handles. Name seeds may collide and are used only to reconstruct deterministic names, appearances, and schedules.
 */
UCLASS()
class MYTHIC_API UMythicPersistentNPCRegistry : public UObject {
    GENERATED_BODY()

public:
    /** Bump with LivingWorldSaveVersion on any change to the serialized layout. */
    static constexpr int32 SaveVersion = 11;

    /** Allocates and records a fresh canonical LivingWorld identity; invalid provenance fails closed. */
    FMythicEntityId AllocateEntityIdentity(
        uint32 NameSeed,
        EMythicEntityIdentityProvenance Provenance);

    FMythicEntityId GetOrCreateAuthoredIdentity(const FGuid &DefinitionId);
    bool SetOrigin(const FMythicEntityId& EntityId, const FMythicNpcOrigin& Origin);
    bool AddResident(const FMythicEntityId &EntityId, const FMythicResidentRecord &Resident);
    const FMythicResidentRecord *FindResident(const FMythicEntityId &EntityId) const;
    const FMythicResidentRecord *FindNpcInventory(const FMythicEntityId &EntityId) const;
    bool CommitEquipment(const FMythicEntityId &Id, bool bRelease = false);
    bool FlushEquipment(const FMythicEntityId &Id, bool bRelease = false);
    TConstArrayView<FMythicEntityId> FindResidentsAtHome(const FMythicCellCoord &Cell) const;
    int32 GetResidentCount() const { return Residents.Num() - DeceasedResidentCount; }
    int32 GetResidentCount(FMythicFactionId Faction) const { return LivingByFaction.FindRef(Faction); }
    /** The new home of somebody alive. They walk there by themselves. */
    bool MoveResident(const FMythicEntityId &EntityId, const FMythicCellCoord &Home, const FMythicCellCoord &Work);
    bool SetResidentFaction(const FMythicEntityId &EntityId, FMythicFactionId Faction);
    /** The look of the new age shows when the body is next made. */
    void SetDemographics(const FMythicEntityId &EntityId, uint8 DemographicFlags);
    void UpdateResidentCell(const FMythicEntityId &EntityId, const FMythicCellCoord &Cell);
    bool HasPendingPossessions(const FMythicEntityId &Id, const FGuid &Incident) const;

    bool KeepsHistory(const FMythicPersistentEntityIdentityRecord &Identity) const;

    /** Returns the immutable authority record for EntityId, or null for invalid/unregistered IDs. */
    const FMythicPersistentEntityIdentityRecord *FindIdentityRecord(
        const FMythicEntityId &EntityId) const;

    /** Returns true only when the exact typed canonical identity is registered. */
    bool ContainsEntityIdentity(const FMythicEntityId &EntityId) const {
        return FindIdentityRecord(EntityId) != nullptr;
    }

    const FMythicHabitatMember *FindHabitatMember(const FMythicHabitatSlot &Slot) const {
        return Habitats.Find(Slot);
    }
    bool AssignHabitat(const FMythicHabitatSlot &Slot, const FMythicEntityId &Id, double Now, double Delay);

    /** Marks that at least one durable player dossier owns this identity, including while that player is offline. */
    bool MarkRetainedByLearnedDossier(const FMythicEntityId &EntityId);

    /** Returns true when offline-safe durable knowledge prevents this identity record from being retired. */
    bool IsRetainedByLearnedDossier(const FMythicEntityId &EntityId) const;

    /**
     * Adds one permanent-death tombstone. Invalid, foreign-domain, and unregistered IDs fail closed; duplicate deaths
     * are idempotent. Returns true only when a new tombstone was committed.
     */
    bool RegisterDeath(
        const FMythicEntityId &EntityId,
        const FMythicFactionId &Faction,
        const FGameplayTag &RoleTag,
        const FMythicCellCoord &Cell,
        double DeathTime, FGameplayTag Cause = {}, bool bUnseen = false);

    /** Returns true when the exact canonical entity has a permanent-death tombstone. */
    bool IsPermaDead(const FMythicEntityId &EntityId) const {
        const auto *Record = FindIdentityRecord(EntityId);
        return Record && Record->IsPermaDead();
    }

    /** Allocates a persisted deterministic-generation serial. It is not an entity identity. */
    int32 AllocateNameSeedSerial();

    /** Returns all immutable canonical identity records; consumers must use AllocationSequence when order matters. */
    const TArray<FMythicPersistentEntityIdentityRecord> &GetIdentityRecords() const {
        return IdentityRecords;
    }

    const TArray<FMythicPersistentDeathRecord> &GetDeathRecords() const { return PersistentDeaths; }

    /** Returns the number of canonical identities known by the authority registry. */
    int32 GetIdentityCount() const { return IdentityRecords.Num(); }

    /** Includes terminal identities whose detail has passed into World Record. */
    int32 GetDeathCount() const { return PermanentDeathCount; }

    virtual void Serialize(FArchive &Ar) override;
    struct FCheckpoint {
        uint32 NextName = 0;
        uint64 NextIdentity = 0;
        TArray<FMythicPersistentEntityIdentityRecord> Identities;
        TArray<uint8> Details;
    };
    bool CaptureCheckpoint(FCheckpoint &Pending);
    static void SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending);
    bool CanReplaceCheckpoint() const { return DeliveringPossessions.IsEmpty(); }
    void InstallCheckpoint(UMythicPersistentNPCRegistry &Pending);

private:
    void DiscardTemporaryNpcInventory(const FMythicEntityId &EntityId);
    static bool IsValidProvenance(EMythicEntityIdentityProvenance Provenance);
    bool RegisterIdentity(const FMythicEntityId &EntityId, uint32 NameSeed,
                          EMythicEntityIdentityProvenance Provenance);
    void ResetSerializedState();
    bool RebuildIdentityIndex();
    FMythicResidentRecord *FindMutableNpcInventory(const FMythicEntityId &EntityId);

    /** Removes an externally verified unreferenced record; only the LivingWorld retirement transaction may call it. */
    bool ReleaseUnreferencedEntityIdentity(const FMythicEntityId &EntityId);

    TArray<FMythicPersistentEntityIdentityRecord> IdentityRecords;
    TMap<FMythicEntityId, int32> IdentityRecordIndex;

    // Entries never move between slots. A successor replaces the value and leaves the old identity terminal.
    TMap<FMythicHabitatSlot, FMythicHabitatMember> Habitats;

    int32 PermanentDeathCount = 0;
    TArray<FMythicPersistentDeathRecord> PersistentDeaths;
    TMap<FMythicEntityId, FMythicResidentRecord> Residents;
    TMap<FMythicEntityId, FMythicResidentRecord> TemporaryNpcInventories;
    // The slots of an NPC that carries nothing. FMythicResidentPack fills it in, and the Living World keeps their definitions loaded.
    TSharedPtr<const TArray<FMythicInventorySlotEntry>> EmptyPack;

    // Inventory commits can broadcast callbacks that add other deaths. Keep the active receipt stable.
    TMap<FMythicEntityId, TUniquePtr<FMythicPendingPossessions>> PendingPossessions;
    TArray<FMythicEntityId> PossessionOrder;
    TSet<FMythicEntityId> DeliveringPossessions;
    int32 NextPossession = 0;

    FMythicPendingPossessions *FindPossessions(const FMythicEntityId &Id) const;
    FMythicPendingPossessions &AddPossessions(const FMythicEntityId &Id);
    void CompletePossessions(const FMythicEntityId &Id);
    bool SerializePossessions(FArchive &Ar);
    void SerializeDetails(FArchive &Ar);
    bool SerializeHabitats(FArchive &Ar);
    TMap<FMythicCellCoord, TArray<FMythicEntityId>> ResidentsByHome;
    int32 DeceasedResidentCount = 0;
    TMap<FMythicFactionId, int32> LivingByFaction;

    uint32 NextNameSeedSerial = 0;
    uint64 NextIdentityAllocationSequence = 1;

    friend class UMythicCorpses;
    friend class UMythicLivingWorldSubsystem;
    friend struct FMythicResidentGear;
    friend struct FMythicResidentPack;
};
