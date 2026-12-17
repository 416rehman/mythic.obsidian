#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

namespace MythicPersistentIdentityRegistryTests {
void WriteEntityId(FArchive &Ar, const FMythicEntityId &EntityId) {
    uint8 Domain = static_cast<uint8>(EntityId.GetDomain());
    FGuid Guid = EntityId.GetAuthorityGuid();
    Ar << Domain;
    Ar << Guid.A;
    Ar << Guid.B;
    Ar << Guid.C;
    Ar << Guid.D;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicHabitatHistoryTest, "Mythic.LivingWorld.Identity.HabitatLoss",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHabitatHistoryTest::RunTest(const FString &) {
    const auto Catalog = MythicNpcSpawner::LoadKinds(MythicNpcSpawner::EAudit::References);
    if (!TestFalse(TEXT("The catalog supplies settlement stock"), Catalog.Domestic.IsEmpty())) return false;
    FMythicHabitatSlot Slot;
    Slot.Cell = {4, 6};
    Slot.Kind = Catalog.Domestic[0]->SpeciesTag;
    Slot.bAtAnchor = true;
    Slot.Anchor = FVector(125., 1000., 50.);
    auto *Registry = NewObject<UMythicPersistentNPCRegistry>();
    const auto Create = [&]() {
        const auto Id = Registry->AllocateEntityIdentity(137u, EMythicEntityIdentityProvenance::CreatureEcology);
        FMythicNpcOrigin Origin;
        Origin.Kind = Slot.Kind;
        Origin.CombatLevel = 1;
        TestTrue(TEXT("Bound a generated identity"), Registry->SetOrigin(Id, Origin));
        return Id;
    };
    const auto First = Create();
    const auto Next = Create();
    const auto Other = Create();
    TestTrue(TEXT("First occupant claims home"), Registry->AssignHabitat(Slot, First, 0., 15.));
    TestFalse(TEXT("A second viewer cannot replace a live occupant"), Registry->AssignHabitat(Slot, Next, 90., 15.));
    auto Neighbour = Slot;
    Neighbour.Anchor.X += 1.;
    TestFalse(TEXT("One member cannot occupy two homes"), Registry->AssignHabitat(Neighbour, First, 0., 15.));
    TestTrue(TEXT("Nearby anchors remain independent"), Registry->AssignHabitat(Neighbour, Other, 0., 15.));
    TestTrue(TEXT("A roaming member dies away from home"), Registry->RegisterDeath(First, {}, {}, {11, 14}, 90.));
    TestFalse(TEXT("Repeating a death cannot restart recovery"), Registry->RegisterDeath(First, {}, {}, {11, 14}, 100.));

    TArray<uint8> Direct;
    FMemoryWriter Writer(Direct);
    Registry->Serialize(Writer);
    UMythicPersistentNPCRegistry::FCheckpoint Snapshot;
    if (!TestTrue(TEXT("Both save paths accept the roster"), !Writer.IsError() && Registry->CaptureCheckpoint(Snapshot))) return false;
    TestTrue(TEXT("The neighbour dies while the save is in flight"), Registry->RegisterDeath(Other, {}, {}, Slot.Cell, 101.));

    TArray<uint8> Bytes;
    FMemoryWriter Packed(Bytes);
    UMythicPersistentNPCRegistry::SerializeCheckpoint(Packed, Snapshot);
    if (!TestTrue(TEXT("The checkpoint holds the roster at capture"), !Packed.IsError() && Bytes == Direct)) return false;

    auto *Restored = NewObject<UMythicPersistentNPCRegistry>();
    FMemoryReader Reader(Bytes);
    Restored->Serialize(Reader);
    if (!TestTrue(TEXT("Homes load"), !Reader.IsError() && Reader.AtEnd())) return false;
    Registry->InstallCheckpoint(*Restored);
    const auto *Member = Registry->FindHabitatMember(Slot);
    if (!TestTrue(TEXT("Loss follows the original home across restore"), Member && Member->Id == First && Member->LostAt == 90.)) return false;
    TestFalse(TEXT("Loss is still felt just before the deadline"), Registry->AssignHabitat(Slot, Next, 104.99, 15.));
    TestTrue(TEXT("A new identity can settle at the deadline"), Registry->AssignHabitat(Slot, Next, 105., 15.));
    TestTrue(TEXT("The original identity stays dead"), Registry->IsPermaDead(First));
    TestTrue(TEXT("The successor can die independently"), Registry->RegisterDeath(Next, {}, {}, Slot.Cell, 111.));
    const auto *Successor = Registry->FindHabitatMember(Slot);
    TestTrue(TEXT("The new loss belongs to the successor"), Successor && Successor->Id == Next && Successor->LostAt == 111.);
    const auto *Survivor = Registry->FindHabitatMember(Neighbour);
    return TestTrue(TEXT("The later death did not leak into the save"), Survivor && Survivor->Id == Other
        && Survivor->LostAt < 0. && !Registry->IsPermaDead(Other));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPersistentIdentityAllocationUniquenessTest,
    "Mythic.LivingWorld.Identity.AllocationUniqueness",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPersistentIdentityAllocationUniquenessTest::RunTest(
    const FString &Parameters) {
    UMythicPersistentNPCRegistry *Registry =
        NewObject<UMythicPersistentNPCRegistry>();
    TSet<FMythicEntityId> Seen;

    constexpr int32 AllocationCount = 256;
    constexpr uint32 CollidingNameSeed = 0xBADC0DEu;
    for (int32 Index = 0; Index < AllocationCount; ++Index) {
        const FMythicEntityId EntityId = Registry->AllocateEntityIdentity(
            CollidingNameSeed,
            EMythicEntityIdentityProvenance::SettlementPopulation);
        TestTrue(TEXT("allocation returns a valid typed ID"), EntityId.IsValid());
        TestFalse(TEXT("canonical GUID never aliases an earlier allocation"),
                  Seen.Contains(EntityId));
        Seen.Add(EntityId);
    }

    TestEqual(TEXT("every allocation has one registry record"),
              Registry->GetIdentityCount(), AllocationCount);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPersistentIdentitySerializationRoundTripTest,
    "Mythic.LivingWorld.Identity.SerializationRoundTrip",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPersistentIdentitySerializationRoundTripTest::RunTest(
    const FString &Parameters) {
    UMythicPersistentNPCRegistry *Source =
        NewObject<UMythicPersistentNPCRegistry>();
    const FMythicEntityId EntityId = Source->AllocateEntityIdentity(
        77u, EMythicEntityIdentityProvenance::Encounter);
    FMythicFactionId Faction;
    Faction.Index = 3;
    TestTrue(TEXT("death tombstone accepted for registered identity"),
             Source->RegisterDeath(EntityId, Faction, FGameplayTag(),
                                   FMythicCellCoord(9, 4), 42.5));
    TestTrue(TEXT("durable learned knowledge marks offline-safe retention"),
             Source->MarkRetainedByLearnedDossier(EntityId));
    Source->AllocateNameSeedSerial();

    TArray<uint8> Bytes;
    {
        FMemoryWriter Writer(Bytes);
        Source->Serialize(Writer);
        TestFalse(TEXT("save archive remains valid"), Writer.IsError());
    }

    UMythicPersistentNPCRegistry *Loaded =
        NewObject<UMythicPersistentNPCRegistry>();
    {
        FMemoryReader Reader(Bytes);
        Loaded->Serialize(Reader);
        TestFalse(TEXT("load archive remains valid"), Reader.IsError());
    }

    const FMythicPersistentEntityIdentityRecord *Record =
        Loaded->FindIdentityRecord(EntityId);
    TestNotNull(TEXT("canonical identity survives the round trip"), Record);
    if (Record) {
        TestEqual(TEXT("name seed survives independently"), Record->NameSeed, 77u);
        TestEqual(TEXT("provenance survives independently"), Record->Provenance,
                  EMythicEntityIdentityProvenance::Encounter);
    }
    TestTrue(TEXT("permanent-death tombstone survives"),
             Loaded->IsPermaDead(EntityId));
    TestTrue(TEXT("durable learned-dossier retention survives"),
             Loaded->IsRetainedByLearnedDossier(EntityId));
    TestEqual(TEXT("generation serial resumes after the saved value"),
              Loaded->AllocateNameSeedSerial(), 1);

    const FMythicEntityId PostLoadEntityId =
        Loaded->AllocateEntityIdentity(
            88u, EMythicEntityIdentityProvenance::Runtime);
    TestTrue(TEXT("a post-load allocation remains valid"),
             PostLoadEntityId.IsValid());
    TestTrue(TEXT("a post-load allocation cannot alias the restored ID"),
             PostLoadEntityId != EntityId);
    const FMythicPersistentEntityIdentityRecord *PostLoadRecord =
        Loaded->FindIdentityRecord(PostLoadEntityId);
    TestNotNull(TEXT("the post-load allocation is registered"),
                PostLoadRecord);
    if (PostLoadRecord) {
        TestEqual(TEXT("allocation sequence resumes after the saved record"),
                  PostLoadRecord->AllocationSequence, uint64{2});
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPersistentResidentRoundTripTest,
    "Mythic.LivingWorld.Identity.ResidentRoster",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPersistentResidentRoundTripTest::RunTest(const FString &Parameters) {
    UMythicPersistentNPCRegistry *Registry = NewObject<UMythicPersistentNPCRegistry>();
    const FGuid DefinitionId = FGuid::NewGuid();
    const FMythicEntityId AuthoredId = Registry->GetOrCreateAuthoredIdentity(DefinitionId);
    TestTrue(TEXT("An authored definition resolves to one canonical person"),
             AuthoredId.IsValid() && Registry->GetOrCreateAuthoredIdentity(DefinitionId) == AuthoredId);

    FMythicResidentRecord Resident;
    Resident.Faction.Index = 0;
    Resident.RoleTag = MythicTestIdentity::GuardRole();
    Resident.HomeCell = FMythicCellCoord(9, 4);
    Resident.WorkCell = FMythicCellCoord(10, 4);
    Resident.LastCell = Resident.WorkCell;
    Resident.Name = TEXT("Quintoric");
    Resident.DemographicFlags = 17;
    const FMythicEntityId ResidentId = Registry->AllocateEntityIdentity(
        91u, EMythicEntityIdentityProvenance::SettlementPopulation);
    TestTrue(TEXT("First roster admission succeeds"), Registry->AddResident(ResidentId, Resident));
    TestFalse(TEXT("A person can only occupy one roster entry"), Registry->AddResident(ResidentId, Resident));
    TestEqual(TEXT("The living resident is indexed by home"), Registry->FindResidentsAtHome(Resident.HomeCell).Num(), 1);

    TestTrue(TEXT("Death commits once"), Registry->RegisterDeath(
        ResidentId, Resident.Faction, Resident.RoleTag, Resident.LastCell, 60.0));
    TestEqual(TEXT("Death vacates the home without deleting the person"), Registry->FindResidentsAtHome(Resident.HomeCell).Num(), 0);

    TArray<uint8> Bytes;
    {
        FMemoryWriter Writer(Bytes);
        FObjectAndNameAsStringProxyArchive Archive(Writer, false);
        Registry->Serialize(Archive);
        TestFalse(TEXT("Roster save succeeds"), Archive.IsError());
    }
    UMythicPersistentNPCRegistry *Restored = NewObject<UMythicPersistentNPCRegistry>();
    {
        FMemoryReader Reader(Bytes);
        FObjectAndNameAsStringProxyArchive Archive(Reader, false);
        Restored->Serialize(Archive);
        TestFalse(TEXT("Roster restore succeeds"), Archive.IsError());
    }
    TestTrue(TEXT("Authored identity survives save and reload"), Restored->GetOrCreateAuthoredIdentity(DefinitionId) == AuthoredId);
    TestTrue(TEXT("Death remains permanent"), Restored->IsPermaDead(ResidentId));
    TestEqual(TEXT("Deceased records do not count as residents"), Restored->GetResidentCount(), 0);
    if (const FMythicResidentRecord *SavedResident = Restored->FindResident(ResidentId)) {
        TestFalse(TEXT("death and reload alone cannot claim possessions"), SavedResident->bPossessionsClaimed);
        TestEqual(TEXT("The same role and name survived"), SavedResident->RoleTag, Resident.RoleTag);
        TestEqual(TEXT("The same role and name survived"), SavedResident->Name, Resident.Name);
        TestTrue(TEXT("Schedule anchors survived"), SavedResident->WorkCell == Resident.WorkCell);
    } else {
        AddError(TEXT("Resident was missing after reload"));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPersistentIdentityInvalidAndCollisionTest,
    "Mythic.LivingWorld.Identity.InvalidAndCollisionRejection",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPersistentIdentityInvalidAndCollisionTest::RunTest(
    const FString &Parameters) {
    UMythicPersistentNPCRegistry *Registry =
        NewObject<UMythicPersistentNPCRegistry>();
    AddExpectedError(TEXT("Identity allocation rejected invalid provenance"),
                     EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("invalid provenance cannot allocate an identity"),
              Registry->AllocateEntityIdentity(
                  12u, EMythicEntityIdentityProvenance::Invalid).IsValid());
    AddExpectedError(
        TEXT("Permanent death rejected an invalid or unregistered canonical entity ID"),
        EAutomationExpectedErrorFlags::Contains, 2);
    TestFalse(TEXT("unregistered IDs cannot create death tombstones"),
              Registry->RegisterDeath(
                  FMythicEntityId::FromAuthorityGuid(
                      EMythicEntityDomain::LivingWorld, FGuid::NewGuid()),
                  FMythicFactionId(), FGameplayTag(), FMythicCellCoord(),
                  0.0));
    TestFalse(TEXT("foreign-domain IDs cannot enter the LivingWorld registry"),
              Registry->RegisterDeath(
                  FMythicEntityId::FromAuthorityGuid(
                      EMythicEntityDomain::PlayerCharacter,
                      FGuid::NewGuid()),
                  FMythicFactionId(), FGameplayTag(), FMythicCellCoord(),
                  0.0));

    const FMythicEntityId DuplicateId = FMythicEntityId::FromAuthorityGuid(
        EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    TArray<uint8> MalformedBytes;
    int64 RowsStart = INDEX_NONE;
    {
        FMemoryWriter Writer(MalformedBytes);
        int32 Version = UMythicPersistentNPCRegistry::SaveVersion;
        uint32 NextNameSeedSerial = 0;
        uint64 NextIdentitySequence = 3;
        int32 IdentityCount = 2;
        Writer << Version;
        Writer << NextNameSeedSerial;
        Writer << NextIdentitySequence;
        Writer << IdentityCount;
        RowsStart = Writer.Tell();
        for (uint64 Sequence = 1; Sequence <= 2; ++Sequence) {
            MythicPersistentIdentityRegistryTests::WriteEntityId(
                Writer, DuplicateId);
            uint32 NameSeed = static_cast<uint32>(Sequence);
            uint8 Provenance = static_cast<uint8>(
                EMythicEntityIdentityProvenance::Runtime);
            Writer << NameSeed;
            Writer << Provenance;
            Writer << Sequence;
            uint8 Retention = 0;
            Writer << Retention;
        }
    }

    {
        FMemoryReader Reader(MalformedBytes);
        Registry->Serialize(Reader);
        TestTrue(TEXT("duplicate canonical IDs poison the load archive"),
                 Reader.IsError());
    }
    TestEqual(TEXT("failed collision load leaves no partial records"),
              Registry->GetIdentityCount(), 0);

    MalformedBytes.Pop();
    FMemoryReader Truncated(MalformedBytes);
    Registry->Serialize(Truncated);
    TestTrue(TEXT("a short final record rejects the declared span before reading any identity"),
             Truncated.IsError() && Truncated.Tell() == RowsStart && Registry->GetIdentityCount() == 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPersistentIdentityDurableReferenceRetirementTest,
    "Mythic.LivingWorld.Identity.DurableReferenceRetirement",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPersistentIdentityDurableReferenceRetirementTest::RunTest(
    const FString &Parameters) {
    UMythicPersistentNPCRegistry *Registry =
        NewObject<UMythicPersistentNPCRegistry>();
    const FMythicEntityId FirstLeader = Registry->AllocateEntityIdentity(
        101u, EMythicEntityIdentityProvenance::SettlementPopulation);
    const FMythicEntityId Successor = Registry->AllocateEntityIdentity(
        202u, EMythicEntityIdentityProvenance::SettlementPopulation);

    UMythicFactionDatabaseSettings *Settings =
        NewObject<UMythicFactionDatabaseSettings>();
    Settings->MaxFactions = 2;
    Settings->InitialFactions.AddDefaulted();
    UMythicFactionDatabase *FactionDatabase =
        NewObject<UMythicFactionDatabase>();
    FactionDatabase->Initialize(Settings);
    FMythicFactionId Faction;
    Faction.Index = 0;

    FactionDatabase->ReportLeaderCandidate(Faction, FirstLeader, 0.5f);
    FactionDatabase->CommitWrites();
    TestTrue(TEXT("the active leader is a durable identity reference"),
             FactionDatabase->ReferencesEntityIdentity(FirstLeader));
    TestFalse(TEXT("durably referenced entities cannot be logically destroyed"),
              UMythicLivingWorldSubsystem::AuthorizesLogicalEntityDestruction(
                  EMythicEntityRetirementResult::RetainedByDurableReference));

    FactionDatabase->ReportLeaderCandidate(Faction, Successor, 0.75f);
    FactionDatabase->CommitWrites();
    TestFalse(TEXT("succession releases the previous leadership reference"),
              FactionDatabase->ReferencesEntityIdentity(FirstLeader));
    TestTrue(TEXT("succession transfers durable ownership to the new leader"),
             FactionDatabase->ReferencesEntityIdentity(Successor));

    const FMythicEntityId WrongDomainCandidate =
        FMythicEntityId::FromAuthorityGuid(
            EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    FactionDatabase->ReportLeaderCandidate(Faction, WrongDomainCandidate, 1.0f);
    FactionDatabase->CommitWrites();
    TestFalse(TEXT("non-LivingWorld IDs cannot become faction leaders"),
              FactionDatabase->ReferencesEntityIdentity(
                  WrongDomainCandidate));
    TestTrue(TEXT("a rejected foreign-domain candidate cannot displace the leader"),
             FactionDatabase->ReferencesEntityIdentity(Successor));

    TSet<FMythicEntityId> RestorableLogicalPeople;
    RestorableLogicalPeople.Add(Successor);
    TestEqual(TEXT("restore preserves a leader whose logical entity is reconstructible"),
              FactionDatabase->ClearUnrestorableLeaderReferences(
                  RestorableLogicalPeople),
              0);

    TSet<FMythicEntityId> NoRestorableLogicalPeople;
    TestEqual(TEXT("restore clears a leader that has no reconstructible logical entity"),
              FactionDatabase->ClearUnrestorableLeaderReferences(
                  NoRestorableLogicalPeople),
              1);
    FactionDatabase->CommitWrites();
    TestFalse(TEXT("clearing an unrestorable leader releases its durable reference"),
              FactionDatabase->ReferencesEntityIdentity(Successor));

    TestTrue(TEXT("learned dossiers establish offline-safe sticky ownership"),
             Registry->MarkRetainedByLearnedDossier(FirstLeader));
    TestTrue(TEXT("sticky dossier ownership remains queryable without a connected player"),
             Registry->IsRetainedByLearnedDossier(FirstLeader));
    TestTrue(TEXT("tombstones retain records but authorize logical cleanup"),
             UMythicLivingWorldSubsystem::AuthorizesLogicalEntityDestruction(
                 EMythicEntityRetirementResult::Tombstoned));
    return true;
}

#endif
