#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"

#include "Engine/World.h"
#include "MassEntitySubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Algo/BinarySearch.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Roles/ArchetypeTypes.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace MythicNpcSpawner {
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
    Data.Assignment = Record.Origin.Assignment;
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

void FollowResident(FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicResidentRecord& Resident) {
    FIdentityWriter::Edit(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity)).Faction = Resident.Faction;
    if (auto* Schedule = Manager.GetFragmentDataPtr<FMythicScheduleFragment>(Entity)) {
        Schedule->HomeCell = Resident.HomeCell;
        Schedule->WorkCell = Resident.WorkCell;
        Schedule->TravelArrivalTime = 0.;
    }
    if (auto* Significance = Manager.GetFragmentDataPtr<FMythicSignificanceFragment>(Entity)) Significance->bDirty = true;
}
}

#if WITH_DEV_AUTOMATION_TESTS
namespace MythicTestIdentity {
FMythicIdentityData& Edit(FMythicIdentityFragment& Row) {
    return MythicNpcSpawner::FIdentityWriter::Edit(Row);
}
}
#endif

namespace {
bool ResolveSpawnCell(const UMythicTerritoryGrid &Grid, const FVector &Location, FMythicCellCoord &OutCell) {
    OutCell = Grid.WorldToCell(Location);
    if (!Grid.IsValidCoord(OutCell)) {
        return false;
    }
    const FVector Offset = Location - Grid.CellToWorld(OutCell);
    const double HalfCell = Grid.GetCellSize() * 0.5;
    return FMath::Abs(Offset.X) <= HalfCell && FMath::Abs(Offset.Y) <= HalfCell;
}

TOptional<uint32> SeedForNpc(TOptional<int32> Seed, int32 Index) {
    if (!Seed.IsSet()) {
        return {};
    }
    const uint32 Base = static_cast<uint32>(Seed.GetValue());
    return Index == 0 ? Base : FMythicNPCGenerator::HashStep(HashCombine(Base, static_cast<uint32>(Index)));
}

void RetireUnspawned(FMassEntityManager& Manager, TConstArrayView<FMythicNpcSpawn> NpcRows) {
    if (NpcRows.IsEmpty() || !IsInGameThread()) return;
    if (auto* Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(Manager.GetWorld())) {
        for (const auto& NpcRow : NpcRows) Living->TryRetireEntityIdentity(NpcRow.Identity.GetEntityId());
    }
}
}

EMythicNpcParts FMythicNpcSpawn::Parts() const {
    auto Parts = EMythicNpcParts::None;
    if (Identity.GetRoleTag().IsValid()) Parts |= EMythicNpcParts::Schedule;
    if (Habitat.KindId.IsValid()) Parts |= EMythicNpcParts::Habitat;
    return Parts;
}

void FMythicNpcSpawn::Initialize(FMassEntityManager& Manager, FMassEntityHandle Entity) const {
    Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity) = Identity;
    if (Identity.GetRoleTag().IsValid()) Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Entity) = Schedule;
    if (Habitat.KindId.IsValid()) Manager.GetFragmentDataChecked<FMythicHabitatFragment>(Entity) = Habitat;
}

FMythicResidentRecord FMythicNpcSpawn::MakeResident() const {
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

TArray<FMassEntityHandle> MythicNpcSpawner::CreateNpcs(FMassEntityManager& Manager, TConstArrayView<FMythicNpcSpawn> Rows,
    EMythicNpcParts Extra) {
    if (Rows.IsEmpty()) return {};
    TArray<FMassEntityHandle> Result;
    for (int32 Start = 0; Start < Rows.Num();) {
        const auto Parts = Rows[Start].Parts();
        int32 End = Start + 1;
        while (End < Rows.Num() && Rows[End].Parts() == Parts) ++End;
        const auto Run = Rows.Slice(Start, End - Start);
        auto Created = CreateEntities(Manager, EMythicNpcTemplate::Npc, Run.Num(), [&](TConstArrayView<FMassEntityHandle> Entities) {
            for (int32 Index = 0; Index < Entities.Num(); ++Index) Run[Index].Initialize(Manager, Entities[Index]);
        }, Parts | Extra);
        if (Created.IsEmpty()) {
            if (!Result.IsEmpty()) Manager.BatchDestroyEntities(Result);
            RetireUnspawned(Manager, Rows);
            return {};
        }
        if (Start == 0 && End == Rows.Num()) return Created;
        Result.Append(MoveTemp(Created));
        Start = End;
    }
    return Result;
}

const FMythicNpcOrigin* MythicNpcSpawner::ResolveOrigin(UMythicLivingWorldSubsystem& Living, const FMythicIdentityFragment& Identity) {
    auto* Registry = Living.GetPersistentNPCRegistry();
    const auto* Record = Registry ? Registry->FindIdentityRecord(Identity.GetEntityId()) : nullptr;
    if (!Record || Record->IsPermaDead()) return nullptr;
    if (Record->Origin.IsSet()) {
        // Allegiance can change. The assignment identifies the original post.
        if (Identity.GetAssignment() != Record->Origin.Assignment) return nullptr;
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
    Origin.Assignment = Identity.GetAssignment();
    Origin.Faction = Identity.GetFaction();
    Origin.CombatLevel = Kind->Levels.Resolve(Role ? Role->Levels.Resolve(Region) : Region);
    return Registry->SetOrigin(Identity.GetEntityId(), Origin) ? &Record->Origin : nullptr;
}

namespace {
bool CommitOrigin(UMythicLivingWorldSubsystem& Living, FMythicIdentityFragment& Identity) {
    if (MythicNpcSpawner::ResolveOrigin(Living, Identity)) return true;
    Living.TryRetireEntityIdentity(Identity.GetEntityId());
    Identity = {};
    return false;
}

bool ResolveHabitat(const UMythicLivingWorldSubsystem& Living, const FMythicNpcSpawnRequest& Request,
    MythicNpcSpawner::FSpawnPlan& Out) {
    const bool bMount = Request.Purpose == EMythicNpcPurpose::Mount;
    if ((!bMount && Request.AuthoredGuid.IsValid()) || Request.Assignment.IsValid() || Request.Role.IsValid()
        || Request.Faction.IsValid() || Request.SourceFaction.IsValid() || Request.SettlementEconomy.IsSet()
        || (!bMount && Request.Purpose != EMythicNpcPurpose::Ambient && Request.Purpose != EMythicNpcPurpose::Ecology
            && Request.Purpose != EMythicNpcPurpose::Pen && Request.Purpose != EMythicNpcPurpose::Encounter && Request.Purpose != EMythicNpcPurpose::Dispatch)) return false;
    const auto* Grid = Living.GetTerritoryGrid();
    const auto Id = Living.GetKindRelations().Find(Request.Kind);
    const auto* Definition = Living.FindKind(Id);
    if (!Definition || Definition->Profile.Habitat == EMythicNpcHabitat::Scheduled || !Grid || !Grid->IsValidCoord(Request.Cell)) return false;
    const auto& Kind = Definition->Profile;

    if (bMount && (!Definition->Riding.IsRideable() || Definition->Riding.RoamRadius != Request.LivestockRadius)) return false;
    const bool bDomestic = bMount || Kind.Habitat == EMythicNpcHabitat::Domestic;
    if (Request.Purpose == EMythicNpcPurpose::Pen && !bDomestic) return false;
    if (!FMath::IsFinite(Request.LivestockRadius) || Request.LivestockRadius < 0.f
        || bDomestic != (Request.LivestockRadius > 0.f)) return false;

    Out.Habitat.KindId = Id;
    Out.Habitat.DenCell = Request.Cell;
    if (bDomestic) {
        Out.Habitat.LivestockRadius = Request.LivestockRadius;
        Out.Habitat.bPlayerOwned = bMount || Request.Purpose == EMythicNpcPurpose::Pen;
    } else {
        Out.Habitat.BaseAggression = Out.Habitat.CurrentAggression = Kind.BaseAggression;
        Out.Habitat.TerritorialRadius = Kind.DefaultTerritorialRadius;
    }
    return true;
}
}

bool MythicNpcSpawner::RestoreHabitat(UMythicLivingWorldSubsystem& Living, const FMythicNpcSpawnRequest& Request,
    const FMythicPersistentEntityIdentityRecord& Record, FMythicNpcSpawn& Out) {
    FSpawnPlan Plan;
    if (Record.IsPermaDead() || Record.Origin.Kind != Request.Kind || !Resolve(Living, Request, Plan)
        || !Plan.Habitat.KindId.IsValid()) return false;
    Out = {};
    Out.Identity = ProjectNpc(Record, Plan.Cell, Plan.Kind, {}, {});
    Out.Identity.bHasSpawnOverride = Plan.Habitat.IsDomestic();
    Out.Identity.SpawnOverridePos = Request.Location;
    Out.Habitat = Plan.Habitat;
    Out.Habitat.PackId = Request.PackId;
    return true;
}

bool MythicNpcSpawner::PrepareSpawn(UMythicLivingWorldSubsystem& Living, const FMythicNpcSpawnRequest& Request,
    FMythicNpcSpawn& Out) {
    FSpawnPlan Plan;
    return Resolve(Living, Request, Plan) && PrepareSpawn(Living, Request, Plan, Out);
}

bool MythicNpcSpawner::PrepareSpawn(UMythicLivingWorldSubsystem& Living, const FMythicHabitatAdmission& Admission,
    double Now, FMythicNpcSpawn& Out) {
    auto* Registry = Living.GetPersistentNPCRegistry();
    const auto& Slot = Admission.Slot;
    const auto* Definition = Living.FindKind(Slot.Kind);
    if (!Registry || !Living.IsSystemActive() || !Definition) return false;
    const auto& Profile = Definition->Profile;
    if (Slot.bAtAnchor != (Profile.Habitat == EMythicNpcHabitat::Domestic)) return false;

    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Cell = Slot.Cell;
    Request.Kind = Slot.Kind;
    Request.PackId = Admission.PackId;
    Request.Location = Slot.Anchor;
    Request.LivestockRadius = Admission.RoamRadius;
    const double Delay = Profile.RecoveryDays * GetDefault<UMythicClockSettings>()->DayLengthSeconds;
    uint32 Seed = Admission.Seed;
    if (const auto* Member = Registry->FindHabitatMember(Slot)) {
        const auto* Record = Registry->FindIdentityRecord(Member->Id);
        if (!Record || Record->Origin.Kind != Slot.Kind) return false;
        if (!Record->IsPermaDead()) return RestoreHabitat(Living, Request, *Record, Out);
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

FMythicNpcSpawnResult MythicNpcSpawner::QueueAmbientNpcs(UWorld &World, const FMythicNpcSpawnRequest &Request) {
    const auto Reject = [&Request](FString Error) { return FMythicNpcSpawnResult{Request.Count, 0, MoveTemp(Error)}; };
    if (!IsInGameThread() || !World.IsGameWorld() || World.IsNetMode(NM_Client) || World.bIsTearingDown) {
        return Reject(TEXT("NPC placement requires the authoritative game world."));
    }
    if (Request.Purpose != EMythicNpcPurpose::Ambient || Request.SourceFaction.IsValid()
        || Request.Count < 1 || Request.Location.ContainsNaN()) {
        return Reject(TEXT("Provide a valid location and a positive NPC count."));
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
        || !ResolveSpawnCell(*Grid, Request.Location, RequestCell)) {
        return Reject(TEXT("The request needs an initialized LivingWorld territory cell."));
    }
    FMassEntityManager &Manager = Mass->GetMutableEntityManager();
    if (Manager.RequiresDeferredCommands()) {
        return Reject(TEXT("Mass is processing. Submit the request between simulation ticks."));
    }
    const auto* Kind = Request.Kind.IsValid() ? LivingWorld->FindKind(Request.Kind) : LivingWorld->GetRoleKind();
    if (!Kind) return Reject(TEXT("The requested NPC kind is unavailable."));
    // Leave a lane wide enough for another NPC of this kind between rows.
    const double Diameter = 2. * Kind->Body.Radius * Kind->Body.Scale;
    const double Spacing = Diameter + Diameter;
    const int32 Columns = FMath::CeilToInt(FMath::Sqrt(static_cast<double>(Request.Count)));
    const int32 Rows = 1 + (Request.Count - 1) / Columns;
    if (!(Spacing > 0.) || Columns * Spacing > Grid->GetWidth() * Grid->GetCellSize()
        || Rows * Spacing > Grid->GetHeight() * Grid->GetCellSize()) {
        return Reject(TEXT("This formation is larger than the territory for the requested kind."));
    }

    FMythicNpcSpawnRequest Single = Request;
    Single.Count = 1;
    Single.Cell = RequestCell;
    if (Kind->Profile.bFormsPacks && Request.Count > 1) Single.PackId = LivingWorld->AllocatePackId();
    if (Kind->Profile.Habitat == EMythicNpcHabitat::Domestic) Single.LivestockRadius = FMythicAuthoredSpawnAnchor{}.LivestockRadius;
    FSpawnPlan Draw;
    if (!Resolve(*LivingWorld, Single, Draw)) return Reject(TEXT("The requested kind, role or faction is unavailable here."));

    TArray<FMythicNpcSpawn> Members;
    for (int32 Index = 0; Index < Request.Count; ++Index) {
        const FVector Location = Request.Location + FVector(
            (Index % Columns - (Columns - 1) * 0.5) * Spacing, (Index / Columns - (Rows - 1) * 0.5) * Spacing, 0.0);
        FMythicCellCoord Cell;
        if (!ResolveSpawnCell(*Grid, Location, Cell)) {
            continue;
        }
        const TOptional<uint32> Seed = SeedForNpc(Request.Seed, Index);
        Single.Location = Location;
        Single.Cell = Cell;
        if (Seed.IsSet()) Single.Seed = static_cast<int32>(Seed.GetValue());
        if ((!Draw.Owner || Draw.Cell != Cell) && !Resolve(*LivingWorld, Single, Draw)) continue;
        FMythicNpcSpawn Member;
        if (PrepareSpawn(*LivingWorld, Single, Draw, Member)) Members.Add(MoveTemp(Member));
    }
    const int32 Queued = CreateNpcs(Manager, Members, EMythicNpcParts::Debug).Num();
    return {Request.Count, Queued, Queued == Request.Count ? FString{} : FString(TEXT("Some requested anchors or identities were unavailable."))};
}

EMythicSettlementEconomy MythicNpcSpawner::ResolveEconomy(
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

bool MythicNpcSpawner::FSpawnPlan::Build(const FRoleCatalog& Roles, const FMythicArchetypeContext& Ctx,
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

FGameplayTag MythicNpcSpawner::FSpawnPlan::Select(uint32 NameHash) const {
    if (Candidates.IsEmpty()) return {};
    if (Candidates.Num() == 1) return Candidates[0].Role;
    const uint32 Seed = HashCombine(NameHash, 0x41726368u);
    const float Roll = (static_cast<float>(Seed & 0xFFFFFFu) / 16777216.0f) * Candidates.Last().End;
    const int32 Index = Algo::UpperBoundBy(Candidates, Roll, &FCandidate::End);
    return Candidates[FMath::Min(Index, Candidates.Num() - 1)].Role;
}

bool MythicNpcSpawner::Resolve(UMythicLivingWorldSubsystem& Living, const FMythicNpcSpawnRequest& Request,
    FSpawnPlan& Out) {
    Out.Owner = nullptr;
    Out.Candidates.Reset();
    Out.Habitat = {};
    Out.Faction = {};
    Out.bPracticeTarget = false;
    Out.bCivilianPopulation = false;
    if (Request.Count != 1 || Request.Location.ContainsNaN()) return false;
    const auto& Roles = Living.GetRoleCatalog();
    Out.Kind = Request.Kind.IsValid() ? Request.Kind : Roles.Kind;
    Out.Purpose = Request.Purpose;
    Out.Cell = Request.Cell;
    Out.RequestedRole = Request.Role;
    Out.Assignment = Request.Assignment;
    Out.RequestedFaction = Request.Faction;
    Out.RequestedSourceFaction = Request.SourceFaction;
    Out.SettlementEconomy = Request.SettlementEconomy;
    if (Out.Kind != Roles.Kind) {
        if (!ResolveHabitat(Living, Request, Out)) return false;
        Out.Owner = &Roles;
        return true;
    }
    if (Request.Purpose == EMythicNpcPurpose::Mount || Request.Purpose == EMythicNpcPurpose::Pen
        || Request.Purpose == EMythicNpcPurpose::Ecology || Request.LivestockRadius != 0.f) return false;
    const auto* Grid = Living.GetTerritoryGrid();
    const auto* Factions = Living.GetFactionDatabase();
    UWorld* World = Living.GetWorld();
    const auto* Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    if (!Living.IsSystemActive() || !Grid || !Factions || !Clock || !Grid->IsValidCoord(Request.Cell)) return false;
    const bool bPlaced = Request.Purpose == EMythicNpcPurpose::Designer;
    const bool bAssigned = bPlaced || Request.Purpose == EMythicNpcPurpose::Dispatch;
    const auto* Job = Roles.FindAssignment(Request.Assignment);
    if (Request.Assignment.IsValid() && (!bAssigned || !Job || Request.Role.IsValid() || Request.Faction.IsValid()
        || (Job->bPracticeTarget && !bPlaced))) return false;
    const auto Role = Job ? Job->Role : Request.Role;
    const auto Faction = Job ? Job->Faction : Request.Faction;
    const auto* Explicit = Roles.Find(Role);
    if (Role.IsValid() && !Explicit) return false;
    Out.bPracticeTarget = Job && Job->bPracticeTarget;
    const bool bFromTown = Request.Purpose == EMythicNpcPurpose::Group || Request.Purpose == EMythicNpcPurpose::Traveler;
    const bool bFromTerritory = Request.Purpose == EMythicNpcPurpose::Patrol || Request.Purpose == EMythicNpcPurpose::Passerby;
    if (bFromTown || bFromTerritory) {
        if (!Explicit || Request.Faction.IsValid() || !Request.SourceFaction.IsValid()
            || Request.SettlementEconomy.IsSet() != bFromTown) return false;
    } else if (Request.SourceFaction.IsValid() && (Request.Purpose != EMythicNpcPurpose::Resident || Request.Faction.IsValid())) {
        return false;
    }
    const bool bAmbient = Request.Purpose == EMythicNpcPurpose::Ambient;
    if ((bAssigned && (!Explicit || (!Faction.IsValid() && !Out.bPracticeTarget))) || (!bPlaced && Request.AuthoredGuid.IsValid())) return false;
    FMythicSettlementData Settlement;
    const bool bInTown = Request.SettlementEconomy.IsSet() || ((bAmbient || bAssigned) && Living.CopySettlementAtCell(Request.Cell, Settlement));
    const bool bHostile = Request.Purpose == EMythicNpcPurpose::HostileCamp || Request.Purpose == EMythicNpcPurpose::Ambush
        || ((bAmbient || bAssigned) && (Explicit ? Explicit->IsHostile() : Settlement.bIsHostileCamp));
    const auto Anchor = bHostile ? EMythicSpawnPointPurpose::Enemy : Request.Purpose == EMythicNpcPurpose::Encounter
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
        || ((bFromTown || bFromTerritory) && Source->Status != EMythicFactionStatus::Active)) return false;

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
    Out.Owner = &Roles;
    return true;
}

bool MythicNpcSpawner::PrepareSpawn(UMythicLivingWorldSubsystem& Living, const FMythicNpcSpawnRequest& Request,
    const FSpawnPlan& Batch, FMythicNpcSpawn& Out) {
    Out = {};
    auto* Registry = Living.GetPersistentNPCRegistry();
    const auto& Roles = Living.GetRoleCatalog();
    if (!Registry || !Living.IsSystemActive() || Batch.Owner != &Roles || Request.Count != 1
        || Request.Purpose != Batch.Purpose || Request.Cell != Batch.Cell
        || Batch.Kind != (Request.Kind.IsValid() ? Request.Kind : Roles.Kind)
        || Request.LivestockRadius != Batch.Habitat.LivestockRadius
        || Request.Role != Batch.RequestedRole || Request.Faction != Batch.RequestedFaction
        || Request.Assignment != Batch.Assignment || Request.SourceFaction != Batch.RequestedSourceFaction
        || Request.SettlementEconomy != Batch.SettlementEconomy || Request.Location.ContainsNaN()) return false;

    if (Batch.Candidates.IsEmpty() && !Batch.Habitat.KindId.IsValid()) return false;
    Out.Habitat = Batch.Habitat;
    Out.Habitat.PackId = Request.PackId;

    EMythicEntityIdentityProvenance Provenance;
    switch (Batch.Purpose) {
    case EMythicNpcPurpose::Resident:
    case EMythicNpcPurpose::HostileCamp:
        Provenance = EMythicEntityIdentityProvenance::SettlementPopulation;
        break;
    case EMythicNpcPurpose::Designer:
        Provenance = EMythicEntityIdentityProvenance::DesignerSpawner;
        break;
    case EMythicNpcPurpose::Pen:
    case EMythicNpcPurpose::Mount:
        Provenance = EMythicEntityIdentityProvenance::Domestic;
        break;
    case EMythicNpcPurpose::Ecology:
    case EMythicNpcPurpose::Ambient:
        Provenance = Batch.Habitat.KindId.IsValid() ? EMythicEntityIdentityProvenance::NpcEcology
            : EMythicEntityIdentityProvenance::Runtime;
        break;
    case EMythicNpcPurpose::Dispatch:
    case EMythicNpcPurpose::Encounter:
    case EMythicNpcPurpose::Ambush:
        Provenance = EMythicEntityIdentityProvenance::Encounter;
        break;
    case EMythicNpcPurpose::Group:
        Provenance = EMythicEntityIdentityProvenance::DynamicGroup;
        Out.Schedule.Phase = EMythicSchedulePhase::Social;
        break;
    case EMythicNpcPurpose::Patrol:
        Provenance = EMythicEntityIdentityProvenance::TerritoryPatrol;
        Out.Schedule.Phase = EMythicSchedulePhase::Idle;
        break;
    case EMythicNpcPurpose::Passerby:
        Provenance = EMythicEntityIdentityProvenance::TerritoryTraveler;
        Out.Schedule.Phase = EMythicSchedulePhase::Travel;
        break;
    case EMythicNpcPurpose::Traveler:
        Provenance = EMythicEntityIdentityProvenance::RouteTraveler;
        Out.Schedule.Phase = EMythicSchedulePhase::Work;
        break;
    default:
        return false;
    }

    Out.Identity.Cell = Batch.Cell;
    auto& Data = FIdentityWriter::Edit(Out.Identity);
    if (Request.AuthoredGuid.IsValid()) {
        if (Batch.Purpose != EMythicNpcPurpose::Designer && Batch.Purpose != EMythicNpcPurpose::Mount) return false;
        const auto Id = Registry->GetOrCreateAuthoredIdentity(Request.AuthoredGuid);
        const auto* Record = Registry->FindIdentityRecord(Id);
        if (!Record || Record->IsPermaDead() || Registry->FindResident(Id)
            || (Record->Origin.IsSet() && (Batch.Purpose == EMythicNpcPurpose::Mount
                || Record->Origin.Assignment != Batch.Assignment || Record->Origin.Kind != Batch.Kind))) return false;
        Out.Identity = ProjectNpc(*Record, Batch.Cell, Batch.Kind, Batch.Select(Record->NameSeed), Batch.Faction);
        if (Data.RoleTag.IsValid()) {
            Data.DemographicFlags = FMythicNPCGenerator::GenerateDemographicFlags(Data.NameSeed, Batch.bCivilianPopulation);
        }
    } else {
        Data.KindTag = Batch.Kind;
        Data.Faction = Batch.Faction;
        if (!CreateGeneratedIdentity(*Registry, Provenance, Out.Identity,
            Batch.bCivilianPopulation, SeedForNpc(Request.Seed, 0))) return false;
        Data.RoleTag = Batch.Select(Data.NameSeed);
    }
    Data.Assignment = Batch.Assignment;
    if (Batch.Habitat.IsDomestic() || Batch.Purpose == EMythicNpcPurpose::Designer
        || Batch.Purpose == EMythicNpcPurpose::Ambient || Batch.Purpose == EMythicNpcPurpose::Dispatch) {
        Out.Identity.SpawnOverridePos = Request.Location;
        Out.Identity.bHasSpawnOverride = true;
    }
    if (Data.RoleTag.IsValid()) Out.Schedule.HomeCell = Out.Schedule.WorkCell = Batch.Cell;
    return CommitOrigin(Living, Out.Identity);
}
