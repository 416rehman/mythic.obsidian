#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"

#include "Engine/World.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "Mass/MythicNpcTemplates.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Algo/BinarySearch.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Roles/ArchetypeTypes.h"
#include "AI/NPCs/NPCDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace MythicPedFactory {
struct FIdentityWriter {
    static FMythicIdentityData& Edit(FMythicIdentityFragment& Row) { return Row.Data; }
};

bool CreateGeneratedIdentity(UMythicPersistentNPCRegistry& Registry, EMythicEntityIdentityProvenance Provenance,
    FMythicIdentityFragment& Row, bool bCivilianDemographics, TOptional<uint32> SeedOverride) {
    auto& Data = FIdentityWriter::Edit(Row);
    if (Data.EntityId.IsValid()) return false;
    Data.NameSeed = SeedOverride.IsSet() ? SeedOverride.GetValue()
        : FMythicNPCGenerator::GenerateNameHash(Data.Faction.Index, Row.Cell, Registry.AllocateNameSeedSerial());
    Data.EntityId = Registry.AllocateEntityIdentity(Data.NameSeed, Provenance);
    if (!Data.EntityId.IsValid()) return false;
    Data.VisualArchetype = FMythicNPCGenerator::GenerateVisualArchetype(Data.NameSeed);
    if (!Data.KindTag.IsValid() || Data.KindTag == GetRoles().Kind) {
        Data.DemographicFlags = FMythicNPCGenerator::GenerateDemographicFlags(Data.NameSeed, bCivilianDemographics);
    }
    return true;
}

FMythicIdentityFragment LinkPlayer(const FMythicEntityId& Id, FGameplayTag Kind) {
    FMythicIdentityFragment Row;
    auto& Data = FIdentityWriter::Edit(Row);
    Data.EntityId = Id;
    Data.KindTag = Kind;
    return Row;
}

FMythicIdentityFragment ProjectNpc(const FMythicPersistentEntityIdentityRecord& Record, FMythicCellCoord Cell,
    FGameplayTag Kind, FGameplayTag Role, FMythicFactionId Faction, FMythicFactionId TrueFaction) {
    FMythicIdentityFragment Row;
    auto& Data = FIdentityWriter::Edit(Row);
    Row.Cell = Cell;
    Data.EntityId = Record.EntityId;
    Data.NameSeed = Record.NameSeed;
    Data.KindTag = Record.Origin.IsSet() ? Record.Origin.Kind : Kind;
    Data.RoleTag = Role;
    Data.Faction = Faction;
    Data.TrueFaction = TrueFaction;
    Data.VisualArchetype = FMythicNPCGenerator::GenerateVisualArchetype(Record.NameSeed);
    return Row;
}

FMythicIdentityFragment ProjectResident(const FMythicPersistentEntityIdentityRecord& Record,
    const FMythicResidentRecord& Resident, FMythicCellCoord Cell, FGameplayTag Kind) {
    auto Row = ProjectNpc(Record, Cell, Kind, Resident.RoleTag, Resident.Faction);
    auto& Data = FIdentityWriter::Edit(Row);
    Data.VisualArchetype = Resident.VisualArchetype;
    Data.DemographicFlags = Resident.DemographicFlags;
    return Row;
}
}

#if WITH_DEV_AUTOMATION_TESTS
namespace MythicTestIdentity {
FMythicIdentityData& Edit(FMythicIdentityFragment& Row) {
    return MythicPedFactory::FIdentityWriter::Edit(Row);
}
}
#endif

namespace {
constexpr int32 MaxDebugPedsInWorld = 64;
constexpr float MinimumDebugPedSpacing = 250.0f;
constexpr float DebugPedGap = 60.0f;

bool ResolvePedCell(const UMythicTerritoryGrid &Grid, const FVector &Location, FMythicCellCoord &OutCell) {
    OutCell = Grid.WorldToCell(Location);
    if (!Grid.IsValidCoord(OutCell)) {
        return false;
    }
    const FVector Offset = Location - Grid.CellToWorld(OutCell);
    const double HalfCell = Grid.GetCellSize() * 0.5;
    return FMath::Abs(Offset.X) <= HalfCell && FMath::Abs(Offset.Y) <= HalfCell;
}

TOptional<uint32> SeedForPed(TOptional<int32> Seed, int32 Index) {
    if (!Seed.IsSet()) {
        return {};
    }
    const uint32 Base = static_cast<uint32>(Seed.GetValue());
    return Index == 0 ? Base : FMythicNPCGenerator::HashStep(HashCombine(Base, static_cast<uint32>(Index)));
}

template<typename TPed>
void RetireUnspawned(FMassEntityManager& Manager, TConstArrayView<TPed> Peds) {
    if (Peds.IsEmpty() || !IsInGameThread()) return;
    if (auto* Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(Manager.GetWorld())) {
        for (const auto& Ped : Peds) Living->TryRetireEntityIdentity(Ped.Identity.GetEntityId());
    }
}
}

void FMythicHumanoidPedData::Initialize(FMassEntityManager& Manager, FMassEntityHandle Entity) const {
    Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity) = Identity;
    Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Entity) = Schedule;
}

FMythicResidentRecord FMythicHumanoidPedData::MakeResident() const {
    FMythicResidentRecord Resident;
    Resident.Faction = Identity.GetFaction();
    Resident.RoleTag = Identity.GetRoleTag();
    Resident.LastCell = Identity.Cell;
    Resident.HomeCell = Schedule.HomeCell;
    Resident.WorkCell = Schedule.WorkCell;
    Resident.Name = FMythicNPCGenerator::ReconstructNameFromHash(Identity.GetNameSeed(), Resident.Faction.Index).ToString();
    Resident.VisualArchetype = Identity.GetVisualArchetype();
    Resident.DemographicFlags = Identity.GetDemographicFlags();
    return Resident;
}

TArray<FMassEntityHandle> MythicPedFactory::CreateHumanoidEntities(FMassEntityManager& Manager, TConstArrayView<FMythicHumanoidPedData> Peds,
    EMythicPedProjection Projection) {
    const auto Template = Projection == EMythicPedProjection::Debug ? EMythicNpcTemplate::DebugScheduled
        : Projection == EMythicPedProjection::Encounter ? EMythicNpcTemplate::EncounterScheduled : EMythicNpcTemplate::Scheduled;
    auto Created = CreateEntities(Manager, Template, Peds.Num(), [&](TConstArrayView<FMassEntityHandle> Entities) {
        for (int32 Index = 0; Index < Entities.Num(); ++Index) {
            Peds[Index].Initialize(Manager, Entities[Index]);
        }
    });
    // Population projects saved residents. They still own their records without a Mass row.
    if (Created.IsEmpty() && Projection != EMythicPedProjection::Population) RetireUnspawned(Manager, Peds);
    return Created;
}

TArray<FMassEntityHandle> MythicPedFactory::CreateCreatureEntities(FMassEntityManager& Manager, TConstArrayView<FMythicCreaturePedData> Peds,
    EMythicPedProjection Projection) {
    const auto Template = Projection == EMythicPedProjection::Debug ? EMythicNpcTemplate::DebugEcology
        : Projection == EMythicPedProjection::Encounter ? EMythicNpcTemplate::EncounterEcology : EMythicNpcTemplate::Ecology;
    auto Created = CreateEntities(Manager, Template, Peds.Num(), [&](TConstArrayView<FMassEntityHandle> Entities) {
        for (int32 Index = 0; Index < Entities.Num(); ++Index) {
            Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entities[Index]) = Peds[Index].Identity;
            Manager.GetFragmentDataChecked<FMythicCreatureFragment>(Entities[Index]) = Peds[Index].Creature;
        }
    });
    if (Created.IsEmpty()) RetireUnspawned(Manager, Peds);
    return Created;
}

const FMythicNpcOrigin* MythicPedFactory::ResolveOrigin(UMythicLivingWorldSubsystem& Living, const FMythicIdentityFragment& Identity) {
    auto* Registry = Living.GetPersistentNPCRegistry();
    const auto* Record = Registry ? Registry->FindIdentityRecord(Identity.GetEntityId()) : nullptr;
    if (!Record || Record->IsPermaDead()) return nullptr;
    if (Record->Origin.IsSet()) {
        // Allegiance and employment can change between two promotions, but the kind cannot.
        return !Identity.GetKindTag().IsValid() || Identity.GetKindTag() == Record->Origin.Kind ? &Record->Origin : nullptr;
    }
    const auto* Grid = Living.GetTerritoryGrid();
    const FGameplayTag KindTag = Identity.GetKindTag().IsValid() ? Identity.GetKindTag() : Living.GetRoleCatalog().Kind;
    const auto* Kind = Living.FindKind(KindTag);
    if (!Grid || !Grid->IsValidCoord(Identity.Cell) || !Kind) return nullptr;
    const auto* Role = Living.GetRoleCatalog().Find(Identity.GetRoleTag());
    if (Identity.GetRoleTag().IsValid() && (!Role || KindTag != Living.GetRoleCatalog().Kind)) return nullptr;
    const int32 Region = MythicCombat::ResolveCombatLevelAt(Living.GetWorld(), Grid->CellToWorld(Identity.Cell));
    FMythicNpcOrigin Origin;
    Origin.Kind = KindTag;
    Origin.Role = Identity.GetRoleTag();
    Origin.Faction = Identity.GetFaction();
    Origin.CombatLevel = Kind->Levels.Resolve(Role ? Role->Levels.Resolve(Region) : Region);
    return Registry->SetOrigin(Identity.GetEntityId(), Origin) ? &Record->Origin : nullptr;
}

namespace {
bool CommitOrigin(UMythicLivingWorldSubsystem& Living, FMythicIdentityFragment& Identity) {
    if (MythicPedFactory::ResolveOrigin(Living, Identity)) return true;
    Living.TryRetireEntityIdentity(Identity.GetEntityId());
    Identity = {};
    return false;
}
}

bool MythicPedFactory::Resolve(const UMythicLivingWorldSubsystem& Living, const FMythicPedSpawnRequest& Request,
    FMythicCreaturePedData& Out) {
    Out = {};
    const bool bMount = Request.Purpose == EMythicPedPurpose::Mount;
    if (Request.Count != 1 || (!bMount && Request.AuthoredGuid.IsValid()) || Request.NamedType.IsValid() || Request.Role.IsValid() || Request.Faction.IsValid()
        || Request.SourceFaction.IsValid() || !Request.Species.IsValid()
        || (!bMount && Request.Purpose != EMythicPedPurpose::Ambient && Request.Purpose != EMythicPedPurpose::Ecology
            && Request.Purpose != EMythicPedPurpose::Pen && Request.Purpose != EMythicPedPurpose::Encounter && Request.Purpose != EMythicPedPurpose::Dispatch)) return false;
    const auto* Grid = Living.GetTerritoryGrid();
    const auto* Kind = Living.FindCreatureSpecies(Request.Species);
    if (!Kind || !Grid || !Grid->IsValidCoord(Request.Cell)) return false;

    if (bMount) {
        const auto* Definition = Living.FindKind(Request.Species);
        if (!Definition || !Definition->Riding.IsRideable() || Definition->Riding.RoamRadius != Request.LivestockRadius) return false;
    }
    const bool bDomestic = bMount || Kind->Habitat == EMythicCreatureHabitat::Domestic;
    if (Request.Purpose == EMythicPedPurpose::Pen && !bDomestic) return false;
    const bool bFixed = bDomestic || Request.Purpose == EMythicPedPurpose::Ambient || Request.Purpose == EMythicPedPurpose::Dispatch;
    if (bFixed && Request.Location.ContainsNaN()) return false;
    if (!FMath::IsFinite(Request.LivestockRadius) || Request.LivestockRadius < 0.f
        || bDomestic != (Request.LivestockRadius > 0.f)) return false;

    Out.Identity.Cell = Request.Cell;
    Out.Identity.bHasSpawnOverride = bFixed;
    if (bFixed) Out.Identity.SpawnOverridePos = Request.Location;
    FIdentityWriter::Edit(Out.Identity).KindTag = Kind->SpeciesTag;
    Out.Creature.SpeciesId = Kind->SpeciesId;
    Out.Creature.PackId = Request.PackId;
    Out.Creature.DenCell = Request.Cell;
    if (bDomestic) {
        Out.Creature.LivestockRadius = Request.LivestockRadius;
        Out.Creature.bPlayerOwned = bMount || Request.Purpose == EMythicPedPurpose::Pen;
    } else {
        Out.Creature.BaseAggression = Out.Creature.CurrentAggression = Kind->BaseAggression;
        Out.Creature.TerritorialRadius = Kind->DefaultTerritorialRadius;
    }
    return true;
}

bool MythicPedFactory::PrepareSpawn(UMythicLivingWorldSubsystem& Living, const FMythicPedSpawnRequest& Request,
    FMythicCreaturePedData& Out) {
    // A bad request must never consume a name serial or leave an unbound authority identity.
    auto* Registry = Living.GetPersistentNPCRegistry();
    if (!Registry || !Living.IsSystemActive() || !Resolve(Living, Request, Out)) return false;
    if (Request.AuthoredGuid.IsValid()) {
        const auto Id = Registry->GetOrCreateAuthoredIdentity(Request.AuthoredGuid);
        const auto* Record = Registry->FindIdentityRecord(Id);
        if (!Record || Record->IsPermaDead() || Record->Origin.IsSet()) return false;
        Out.Identity = ProjectNpc(*Record, Request.Cell, Request.Species, {}, {});
        Out.Identity.SpawnOverridePos = Request.Location;
        Out.Identity.bHasSpawnOverride = true;
        return CommitOrigin(Living, Out.Identity);
    }
    const bool bEncounter = Request.Purpose == EMythicPedPurpose::Dispatch || Request.Purpose == EMythicPedPurpose::Encounter;
    const auto Source = Out.Creature.bPlayerOwned ? EMythicEntityIdentityProvenance::Domestic :
        bEncounter ? EMythicEntityIdentityProvenance::Encounter : EMythicEntityIdentityProvenance::CreatureEcology;
    return CreateGeneratedIdentity(*Registry, Source, Out.Identity, false, SeedForPed(Request.Seed, 0))
        && CommitOrigin(Living, Out.Identity);
}

bool MythicPedFactory::PrepareSpawn(UMythicLivingWorldSubsystem& Living, const FMythicHabitatAdmission& Admission,
    double Now, FMythicCreaturePedData& Out) {
    auto* Registry = Living.GetPersistentNPCRegistry();
    const auto& Slot = Admission.Slot;
    const auto* Kind = Living.FindCreatureSpecies(Slot.Kind);
    if (!Registry || !Living.IsSystemActive() || !Kind
        || Slot.bAtAnchor != (Kind->Habitat == EMythicCreatureHabitat::Domestic)) return false;

    FMythicPedSpawnRequest Request;
    Request.Purpose = EMythicPedPurpose::Ecology;
    Request.Cell = Slot.Cell;
    Request.Species = Slot.Kind;
    Request.PackId = Admission.PackId;
    Request.Location = Slot.Anchor;
    Request.LivestockRadius = Admission.RoamRadius;
    const double Delay = Kind->RecoveryDays * GetDefault<UMythicClockSettings>()->DayLengthSeconds;
    uint32 Seed = Admission.Seed;
    if (const auto* Member = Registry->FindHabitatMember(Slot)) {
        const auto* Record = Registry->FindIdentityRecord(Member->Id);
        if (!Record || Record->Origin.Kind != Slot.Kind) return false;
        if (!Record->IsPermaDead()) {
            if (!Resolve(Living, Request, Out)) return false;
            Out.Identity = ProjectNpc(*Record, Slot.Cell, Slot.Kind, {}, {});
            Out.Identity.bHasSpawnOverride = Slot.bAtAnchor;
            Out.Identity.SpawnOverridePos = Slot.Anchor;
            return true;
        }
        if (!Member->CanReplace(Now, Delay)) return false;
        Seed = FMythicNPCGenerator::HashStep(Record->NameSeed);
    }

    Request.Seed = static_cast<int32>(Seed);
    if (!PrepareSpawn(Living, Request, Out)) return false;
    if (Registry->AssignHabitat(Slot, Out.Identity.GetEntityId(), Now, Delay)) return true;
    Living.TryRetireEntityIdentity(Out.Identity.GetEntityId());
    Out = {};
    return false;
}

FMythicPedSpawnResult MythicPedFactory::QueueAmbientPeds(UWorld &World, const FMythicPedSpawnRequest &Request) {
    const auto Reject = [&Request](FString Error) { return FMythicPedSpawnResult{Request.Count, 0, MoveTemp(Error)}; };
    if (!IsInGameThread() || !World.IsGameWorld() || World.IsNetMode(NM_Client) || World.bIsTearingDown) {
        return Reject(TEXT("Ped requests require the authoritative game world."));
    }
    if (Request.Purpose != EMythicPedPurpose::Ambient || Request.SourceFaction.IsValid()
        || Request.Count < 1 || Request.Count > MaxPedsPerRequest || Request.Location.ContainsNaN()) {
        return Reject(FString::Printf(TEXT("Provide a valid location and a count from 1 to %d."), MaxPedsPerRequest));
    }
    if (Request.Species.IsValid() && (Request.Role.IsValid() || Request.Faction.IsValid())) {
        return Reject(TEXT("Creature species cannot be combined with a humanoid role or faction."));
    }

    UMythicLivingWorldSubsystem *LivingWorld = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!LivingWorld || !LivingWorld->IsSystemActive()) {
        return Reject(TEXT("LivingWorld has not initialized."));
    }
    const UMythicTerritoryGrid *Grid = LivingWorld->GetTerritoryGrid();
    const UMythicFactionDatabase *FactionDB = LivingWorld->GetFactionDatabase();
    UMythicPersistentNPCRegistry *Registry = LivingWorld->GetPersistentNPCRegistry();
    UMassEntitySubsystem *Mass = World.GetSubsystem<UMassEntitySubsystem>();
    FMythicCellCoord RequestCell;
    if (!Grid || !FactionDB || !Registry || !Mass
        || !ResolvePedCell(*Grid, Request.Location, RequestCell)) {
        return Reject(TEXT("The request needs an initialized LivingWorld territory cell."));
    }
    FMassEntityManager &Manager = Mass->GetMutableEntityManager();
    if (Manager.RequiresDeferredCommands()) {
        return Reject(TEXT("Mass is processing. Submit the request between simulation ticks."));
    }
    FMassEntityQuery DebugPeds(Manager.AsShared());
    DebugPeds.AddTagRequirement<FMythicDebugPedTag>(EMassFragmentPresence::All);
    if (DebugPeds.GetNumMatchingEntities() > MaxDebugPedsInWorld - Request.Count) {
        return Reject(FString::Printf(TEXT("The world debug ped budget is %d active logical peds."), MaxDebugPedsInWorld));
    }

    const FMythicCreatureSpeciesRow *Species = nullptr;
    const auto *Kind = Request.Species.IsValid() ? LivingWorld->FindKind(Request.Species) : LivingWorld->GetRoleKind();
    if (!Kind) return Reject(TEXT("The requested NPC kind is unavailable."));
    if (Request.Species.IsValid()) {
        Species = LivingWorld->FindCreatureSpecies(Request.Species);
        if (!Species) return Reject(TEXT("Choose an ecology kind or request a role."));
    }

    FRoleBatch Draw;
    if (!Species) {
        FMythicPedSpawnRequest Anchor = Request;
        Anchor.Cell = RequestCell;
        if (!Resolve(*LivingWorld, Anchor, Draw)) {
            return Reject(TEXT("No eligible authored role and faction at this location."));
        }
    }
    const double Spacing = FMath::Max(MinimumDebugPedSpacing, 2.0f * Kind->Body.Radius * Kind->Body.Scale + DebugPedGap);
    const int32 Columns = FMath::CeilToInt(FMath::Sqrt(static_cast<float>(Request.Count)));
    const int32 Rows = FMath::DivideAndRoundUp(Request.Count, Columns);
    const uint16 PackId = Species && Species->bIsPackAnimal && Request.Count > 1 ? LivingWorld->AllocateCreaturePackId() : 0;
    TArray<FMythicHumanoidPedData, TInlineAllocator<MaxPedsPerRequest>> Humanoids;
    TArray<FMythicCreaturePedData, TInlineAllocator<MaxPedsPerRequest>> Creatures;
    for (int32 Index = 0; Index < Request.Count; ++Index) {
        const FVector Location = Request.Location + FVector(
            (Index % Columns - (Columns - 1) * 0.5) * Spacing, (Index / Columns - (Rows - 1) * 0.5) * Spacing, 0.0);
        FMythicCellCoord Cell;
        if (!ResolvePedCell(*Grid, Location, Cell)) {
            continue;
        }
        const TOptional<uint32> Seed = SeedForPed(Request.Seed, Index);
        if (Species) {
            FMythicPedSpawnRequest Single = Request;
            Single.Count = 1;
            Single.Location = Location;
            Single.Cell = Cell;
            Single.PackId = PackId;
            if (Seed.IsSet()) Single.Seed = static_cast<int32>(Seed.GetValue());
            if (Species->Habitat == EMythicCreatureHabitat::Domestic) {
                Single.LivestockRadius = FMythicAuthoredSpawnAnchor{}.LivestockRadius;
            }
            FMythicCreaturePedData Ped;
            if (PrepareSpawn(*LivingWorld, Single, Ped)) Creatures.Add(MoveTemp(Ped));
        } else {
            FMythicPedSpawnRequest Single = Request;
            Single.Location = Location;
            Single.Cell = Cell;
            Single.Count = 1;
            if (Seed.IsSet()) Single.Seed = static_cast<int32>(Seed.GetValue());
            if ((Draw.Cell != Cell || Draw.Candidates.IsEmpty()) && !Resolve(*LivingWorld, Single, Draw)) continue;
            FMythicHumanoidPedData Ped;
            if (PrepareSpawn(*LivingWorld, Single, Draw, Ped)) Humanoids.Add(MoveTemp(Ped));
        }
    }
    const int32 Queued = CreateHumanoidEntities(Manager, MakeArrayView(Humanoids), EMythicPedProjection::Debug).Num()
        + CreateCreatureEntities(Manager, MakeArrayView(Creatures), EMythicPedProjection::Debug).Num();
    return {Request.Count, Queued, Queued == Request.Count ? FString{} : FString(TEXT("Some requested anchors or identities were unavailable."))};
}

EMythicSettlementEconomy MythicPedFactory::ResolveEconomy(
    EMythicSettlementEconomy Authored,
    const FMythicResourceStock &FactionBaseProduction) {
    if (Authored != EMythicSettlementEconomy::Generic) {
        return Authored;
    }

    const float Food = FactionBaseProduction.Food;
    const float Materials = FactionBaseProduction.Materials;
    const float Arms = FactionBaseProduction.Arms;
    const float Wealth = FactionBaseProduction.Wealth;

    const float MaxVal = FMath::Max(FMath::Max(Food, Materials), FMath::Max(Arms, Wealth));
    if (MaxVal <= UE_KINDA_SMALL_NUMBER) {
        return EMythicSettlementEconomy::Generic;
    }

    if (Arms >= MaxVal) {
        return EMythicSettlementEconomy::Military;
    }
    if (Food >= MaxVal) {
        return EMythicSettlementEconomy::Farming;
    }
    if (Materials >= MaxVal) {
        return EMythicSettlementEconomy::Mining;
    }
    return EMythicSettlementEconomy::Trade;
}

bool MythicPedFactory::FRoleBatch::Build(const FRoleCatalog& Roles, const FMythicArchetypeContext& Ctx,
    EMythicSpawnPointPurpose Anchor, FGameplayTag Requested) {
    Owner = nullptr;
    Candidates.Reset(Roles.Rows.Num());

    const int32 EcoIdx = static_cast<int32>(Ctx.Economy);
    const int32 BiomeIdx = static_cast<int32>(Ctx.Biome);

    auto EffectiveWeight = [&Ctx, EcoIdx, BiomeIdx](const FMythicArchetypeRow &Row) -> float {
        if (!Row.RequiredFactionTags.IsEmpty() && !Row.RequiredFactionTags.HasTagExact(Ctx.FactionTag)) return 0.f;
        if (Ctx.bWildernessContext && (Row.bRequiresSettlement || !Row.bAllowedAlone)) {
            return 0.0f;
        }

        float W = FMath::Max(0.0f, Row.BaseWeight);
        if (W <= 0.0f) {
            return 0.0f;
        }

        W *= FMath::Lerp(1.0f, FMath::Max(0.0f, Row.WealthFavor), Ctx.WealthNorm);
        W *= FMath::Lerp(1.0f, FMath::Max(0.0f, Row.WealthDisfavor), 1.0f - Ctx.WealthNorm);

        {
            const float MF = FMath::Max(0.0f, Row.MilitaryFavor);
            W *= (MF > 1.0f) ? FMath::Lerp(1.0f / MF, MF, Ctx.Military)
                             : FMath::Lerp(1.0f, MF, Ctx.Military);
        }

        if (Row.EconomyWeights.IsValidIndex(EcoIdx)) {
            W *= FMath::Max(0.0f, Row.EconomyWeights[EcoIdx]);
        }
        if (Row.BiomeWeights.IsValidIndex(BiomeIdx)) {
            W *= FMath::Max(0.0f, Row.BiomeWeights[BiomeIdx]);
        }

        W *= FMath::Lerp(FMath::Max(0.0f, Row.NightWeight), FMath::Max(0.0f, Row.DayWeight),
                         FMath::Clamp(Ctx.DayFactor, 0.0f, 1.0f));

        return FMath::Max(0.0f, W);
    };

    float Total = 0.f;
    for (const auto& Role : Roles.Rows) {
        const auto& Row = Role.Archetype;
        if (Requested.IsValid() && Row.RoleTag != Requested) continue;
        if (Anchor == EMythicSpawnPointPurpose::Any
            ? Role.IsHostile() : Role.Anchor != Anchor) continue;
        const float Weight = EffectiveWeight(Row);
        if (Weight <= 0.f) continue;
        Total += Weight;
        if (!FMath::IsFinite(Total)) {
            Candidates.Reset();
            return false;
        }
        Candidates.Add({Total, Row.RoleTag});
    }
    return !Candidates.IsEmpty();
}

FGameplayTag MythicPedFactory::FRoleBatch::Select(uint32 NameHash) const {
    if (Candidates.IsEmpty()) return {};
    if (Candidates.Num() == 1) return Candidates[0].Role;
    const uint32 Seed = HashCombine(NameHash, 0x41726368u);
    const float Roll = (static_cast<float>(Seed & 0xFFFFFFu) / 16777216.0f) * Candidates.Last().End;
    const int32 Index = Algo::UpperBoundBy(Candidates, Roll, &FCandidate::End);
    return Candidates[FMath::Min(Index, Candidates.Num() - 1)].Role;
}

bool MythicPedFactory::Resolve(UMythicLivingWorldSubsystem& Living, const FMythicPedSpawnRequest& Request,
    FRoleBatch& Out) {
    Out.Owner = nullptr;
    Out.Candidates.Reset();
    const auto* Grid = Living.GetTerritoryGrid();
    const auto* Factions = Living.GetFactionDatabase();
    UWorld* World = Living.GetWorld();
    const auto* Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    if (!Living.IsSystemActive() || !Grid || !Factions || !Clock || !Grid->IsValidCoord(Request.Cell)
        || Request.Purpose == EMythicPedPurpose::Ecology || Request.Species.IsValid() || Request.Count <= 0) return false;

    const auto& Roles = Living.GetRoleCatalog();
    const bool bPlaced = Request.Purpose == EMythicPedPurpose::Designer;
    const auto* Named = Request.NamedType.IsValid() ? Roles.FindNamed(Request.NamedType) : nullptr;
    if (Request.NamedType.IsValid() && (!bPlaced || !Named || Request.Role.IsValid() || Request.Faction.IsValid())) return false;
    const auto Role = Named ? Named->Role : Request.Role;
    const auto Faction = Named ? Named->Faction : Request.Faction;
    const auto* Explicit = Roles.Find(Role);
    if (Role.IsValid() && !Explicit) return false;
    Out.bPracticeTarget = Named && Named->bPracticeTarget;
    const bool bFromTown = Request.Purpose == EMythicPedPurpose::Group || Request.Purpose == EMythicPedPurpose::Traveler;
    const bool bFromTerritory = Request.Purpose == EMythicPedPurpose::Patrol || Request.Purpose == EMythicPedPurpose::Passerby;
    if (bFromTown || bFromTerritory) {
        if (!Explicit || Request.Faction.IsValid() || !Request.SourceFaction.IsValid()
            || Request.SettlementEconomy.IsSet() != bFromTown) return false;
    } else if (Request.SourceFaction.IsValid()) {
        return false;
    }
    const bool bAmbient = Request.Purpose == EMythicPedPurpose::Ambient;
    const bool bAssigned = bPlaced || Request.Purpose == EMythicPedPurpose::Dispatch;
    if ((bAssigned && (!Explicit || (!Faction.IsValid() && !Out.bPracticeTarget))) || (!bPlaced && Request.AuthoredGuid.IsValid())) return false;
    FMythicSettlementData Settlement;
    const bool bInTown = Request.SettlementEconomy.IsSet() || ((bAmbient || bAssigned) && Living.CopySettlementAtCell(Request.Cell, Settlement));
    const bool bHostile = Request.Purpose == EMythicPedPurpose::HostileCamp || Request.Purpose == EMythicPedPurpose::Ambush
        || ((bAmbient || bAssigned) && (Explicit ? Explicit->IsHostile() : Settlement.bIsHostileCamp));
    const auto Anchor = bHostile ? EMythicSpawnPointPurpose::Enemy : Request.Purpose == EMythicPedPurpose::Encounter
        ? EMythicSpawnPointPurpose::Guard : EMythicSpawnPointPurpose::Any;

    const UMythicFactionDatabase::FReadScope Published(*Factions);
    const auto Wanted = bHostile ? Roles.EnemyFaction : Faction;
    if (bHostile && Faction.IsValid() && Faction != Wanted) return false;
    if (Out.bPracticeTarget) Out.Faction = {};
    else if (Request.SourceFaction.IsValid()) Out.Faction = Request.SourceFaction;
    else if (Wanted.IsValid()) Out.Faction = Factions->FindFactionId(Wanted);
    else Out.Faction = bInTown ? Settlement.GoverningFaction : Grid->GetDominantFaction(Request.Cell);
    const auto* Source = Published.Find(Out.Faction);
    if (!Source) {
        if ((!bAmbient && !Out.bPracticeTarget) || Wanted.IsValid()) return false;
    } else if (!Source->bAlive || (Wanted.IsValid() && Source->FactionTag != Wanted)
        || (Request.SourceFaction.IsValid() && Source->Status != EMythicFactionStatus::Active)) return false;

    Out.Purpose = Request.Purpose;
    Out.Cell = Request.Cell;
    Out.bCivilianPopulation = !bHostile && (!Source || Source->bHasCivilianPopulation);
    FMythicArchetypeContext Context;
    Context.Biome = Grid->GetBiomeAtCell(Request.Cell);
    Context.DayFactor = Clock->GetDayFactor();
    Context.bWildernessContext = !bInTown;
    Context.Economy = Request.SettlementEconomy.Get(Settlement.Economy);
    if (Source) {
        Context.FactionTag = Source->FactionTag;
        Context.WealthNorm = FMath::Clamp(Source->Reserves.Wealth / FMath::Max(1.f, UMythicWorldSimulationSettings::Get().Economy.MaxReserve), 0.f, 1.f);
        Context.Military = FMath::Clamp(Source->MilitaryStrength, 0.f, 1.f);
        Context.Economy = ResolveEconomy(Context.Economy, Source->BaseProduction);
    }
    if (bAssigned) {
        const auto& Required = Explicit->Archetype.RequiredFactionTags;
        if (!Required.IsEmpty() && !Required.HasTagExact(Faction)) return false;
        Out.Candidates.Add({1.f, Role});
    } else if (!Out.Build(Roles, Context, Anchor, Request.Role)) return false;
    Out.RequestedRole = Request.Role;
    Out.NamedType = Request.NamedType;
    Out.RequestedFaction = Request.Faction;
    Out.RequestedSourceFaction = Request.SourceFaction;
    Out.SettlementEconomy = Request.SettlementEconomy;
    Out.Owner = &Roles;
    return true;
}

bool MythicPedFactory::PrepareSpawn(UMythicLivingWorldSubsystem& Living, const FMythicPedSpawnRequest& Request,
    const FRoleBatch& Batch, FMythicHumanoidPedData& Out) {
    Out = {};
    auto* Registry = Living.GetPersistentNPCRegistry();
    if (!Registry || !Living.IsSystemActive() || Batch.Owner != &Living.GetRoleCatalog() || Batch.Candidates.IsEmpty()
        || Request.Purpose != Batch.Purpose || Request.Role != Batch.RequestedRole || Request.Faction != Batch.RequestedFaction
        || Request.NamedType != Batch.NamedType || Request.SourceFaction != Batch.RequestedSourceFaction
        || Request.SettlementEconomy != Batch.SettlementEconomy || Request.Count != 1
        || Request.Cell != Batch.Cell || Request.Species.IsValid() || Request.Location.ContainsNaN()) return false;

    EMythicEntityIdentityProvenance Provenance;
    switch (Batch.Purpose) {
    case EMythicPedPurpose::Resident:
    case EMythicPedPurpose::HostileCamp:
        Provenance = EMythicEntityIdentityProvenance::SettlementPopulation;
        break;
    case EMythicPedPurpose::Designer:
    case EMythicPedPurpose::Ambient:
        Provenance = Batch.Purpose == EMythicPedPurpose::Designer ? EMythicEntityIdentityProvenance::DesignerSpawner
            : EMythicEntityIdentityProvenance::Runtime;
        Out.Identity.SpawnOverridePos = Request.Location;
        Out.Identity.bHasSpawnOverride = true;
        break;
    case EMythicPedPurpose::Dispatch:
        Out.Identity.SpawnOverridePos = Request.Location;
        Out.Identity.bHasSpawnOverride = true;
        [[fallthrough]];
    case EMythicPedPurpose::Encounter:
    case EMythicPedPurpose::Ambush:
        Provenance = EMythicEntityIdentityProvenance::Encounter;
        break;
    case EMythicPedPurpose::Group:
        Provenance = EMythicEntityIdentityProvenance::DynamicGroup;
        Out.Schedule.Phase = EMythicSchedulePhase::Social;
        break;
    case EMythicPedPurpose::Patrol:
        Provenance = EMythicEntityIdentityProvenance::TerritoryPatrol;
        Out.Schedule.Phase = EMythicSchedulePhase::Idle;
        break;
    case EMythicPedPurpose::Passerby:
        Provenance = EMythicEntityIdentityProvenance::TerritoryTraveler;
        Out.Schedule.Phase = EMythicSchedulePhase::Travel;
        break;
    case EMythicPedPurpose::Traveler:
        Provenance = EMythicEntityIdentityProvenance::RouteTraveler;
        Out.Schedule.Phase = EMythicSchedulePhase::Work;
        break;
    default:
        return false;
    }

    Out.Identity.Cell = Batch.Cell;
    auto& Data = FIdentityWriter::Edit(Out.Identity);
    if (Request.AuthoredGuid.IsValid()) {
        if (Batch.Purpose != EMythicPedPurpose::Designer) return false;
        const auto Id = Registry->GetOrCreateAuthoredIdentity(Request.AuthoredGuid);
        const auto* Record = Registry->FindIdentityRecord(Id);
        if (!Record || Record->IsPermaDead() || Registry->FindResident(Id)) return false;
        Out.Identity = ProjectNpc(*Record, Batch.Cell, Batch.Owner->Kind, Batch.Select(Record->NameSeed), Batch.Faction);
        Out.Identity.bHasSpawnOverride = true;
        Out.Identity.SpawnOverridePos = Request.Location;
        Data.DemographicFlags = FMythicNPCGenerator::GenerateDemographicFlags(Data.NameSeed, Batch.bCivilianPopulation);
    } else {
        Data.Faction = Batch.Faction;
        if (!CreateGeneratedIdentity(*Registry, Provenance, Out.Identity,
            Batch.bCivilianPopulation, SeedForPed(Request.Seed, 0))) return false;
        Data.KindTag = Batch.Owner->Kind;
        Data.RoleTag = Batch.Select(Data.NameSeed);
    }
    Out.Schedule.HomeCell = Out.Schedule.WorkCell = Batch.Cell;
    return CommitOrigin(Living, Out.Identity);
}
