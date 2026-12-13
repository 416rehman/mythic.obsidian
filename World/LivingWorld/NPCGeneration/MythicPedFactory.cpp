#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"

#include "AI/NPCs/MythicNPCCharacter.h"
#include "Components/CapsuleComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Roles/ArchetypeTypes.h"
#include "World/LivingWorld/Roles/RoleTypes.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
constexpr int32 MaxDebugPedsInWorld = 64;
constexpr float MinimumDebugPedSpacing = 250.0f;
constexpr float DebugPedGap = 60.0f;

FMassArchetypeHandle GetPedArchetype(FMassEntityManager &Manager, const UScriptStruct *PedFragment,
    const UScriptStruct *PedTag, bool bDebug) {
    const UScriptStruct *Composition[] = {
        FMythicIdentityFragment::StaticStruct(), FMythicConditionFragment::StaticStruct(), PedFragment,
        FMythicSignificanceFragment::StaticStruct(), PedTag, FMythicDebugPedTag::StaticStruct()
    };
    return Manager.CreateArchetype(MakeArrayView(Composition, UE_ARRAY_COUNT(Composition) - (bDebug ? 0 : 1)));
}

bool ResolvePedCell(const UMythicTerritoryGrid &Grid, const FVector &Location, FMythicCellCoord &OutCell) {
    OutCell = Grid.WorldToCell(Location);
    if (!Grid.IsValidCoord(OutCell)) {
        return false;
    }
    const FVector Offset = Location - Grid.CellToWorld(OutCell);
    const double HalfCell = Grid.GetCellSize() * 0.5;
    return FMath::Abs(Offset.X) <= HalfCell && FMath::Abs(Offset.Y) <= HalfCell;
}

bool RoleAllowsFaction(const FMythicRoleDefinition *Role, const FGameplayTag &Faction) {
    return !Role || Role->RequiredFactionTags.IsEmpty() || Role->RequiredFactionTags.HasAny(FGameplayTagContainer(Faction));
}

TOptional<uint32> SeedForPed(TOptional<int32> Seed, int32 Index) {
    if (!Seed.IsSet()) {
        return {};
    }
    const uint32 Base = static_cast<uint32>(Seed.GetValue());
    return Index == 0 ? Base : FMythicNPCGenerator::HashStep(HashCombine(Base, static_cast<uint32>(Index)));
}
}

void MythicPedFactory::CreateHumanoidEntities(FMassEntityManager &Manager, TConstArrayView<FMythicHumanoidPedData> Peds, bool bDebug) {
    if (Peds.IsEmpty()) {
        return;
    }
    const FMassArchetypeHandle Archetype = GetPedArchetype(Manager, FMythicScheduleFragment::StaticStruct(),
        FMythicNPCTag::StaticStruct(), bDebug);
    TArray<FMassEntityHandle> Entities;
    const auto Creation = Manager.BatchCreateEntities(Archetype, Peds.Num(), Entities);
    for (int32 Index = 0; Index < Entities.Num(); ++Index) {
        Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entities[Index]) = Peds[Index].Identity;
        Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Entities[Index]) = Peds[Index].Schedule;
    }
}

void MythicPedFactory::CreateCreatureEntities(FMassEntityManager &Manager, TConstArrayView<FMythicCreaturePedData> Peds, bool bDebug) {
    if (Peds.IsEmpty()) {
        return;
    }
    const FMassArchetypeHandle Archetype = GetPedArchetype(Manager, FMythicCreatureFragment::StaticStruct(),
        FMythicCreatureTag::StaticStruct(), bDebug);
    TArray<FMassEntityHandle> Entities;
    const auto Creation = Manager.BatchCreateEntities(Archetype, Peds.Num(), Entities);
    for (int32 Index = 0; Index < Entities.Num(); ++Index) {
        Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entities[Index]) = Peds[Index].Identity;
        Manager.GetFragmentDataChecked<FMythicCreatureFragment>(Entities[Index]) = Peds[Index].Creature;
    }
}

bool MythicPedFactory::Resolve(const UMythicLivingWorldSubsystem& Living, const FMythicPedSpawnRequest& Request,
    FMythicCreaturePedData& Out) {
    Out = {};
    if (Request.Count != 1 || Request.Role.IsValid() || Request.Faction.IsValid() || !Request.Species.IsValid()) return false;
    const auto* Grid = Living.GetTerritoryGrid();
    const auto* Kind = Living.FindCreatureSpecies(Request.Species);
    if (!Kind || !Grid || !Grid->IsValidCoord(Request.Cell)) return false;

    const bool bDomestic = Kind->Habitat == EMythicCreatureHabitat::Domestic;
    const bool bFixed = bDomestic || Request.Purpose == EMythicPedPurpose::Ambient;
    if (bFixed && Request.Location.ContainsNaN()) return false;
    if (!FMath::IsFinite(Request.LivestockRadius) || Request.LivestockRadius < 0.f
        || bDomestic != (Request.LivestockRadius > 0.f)) return false;
    if (Request.Purpose == EMythicPedPurpose::Ambient && !Living.FindCreatureEmbodimentClass(Kind->SpeciesId)) return false;

    Out.Identity.Cell = Request.Cell;
    Out.Identity.bHasSpawnOverride = bFixed;
    if (bFixed) Out.Identity.SpawnOverridePos = Request.Location;
    Out.Creature.SpeciesId = Kind->SpeciesId;
    Out.Creature.PackId = Request.PackId;
    Out.Creature.DenCell = Request.Cell;
    if (bDomestic) {
        Out.Creature.LivestockRadius = Request.LivestockRadius;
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
    return FMythicNPCGenerator::CreateGeneratedIdentity(*Registry, EMythicEntityIdentityProvenance::CreatureEcology,
        Out.Identity, false, SeedForPed(Request.Seed, 0));
}

FGameplayTag MythicPedFactory::ResolveGeneratedRole(TConstArrayView<FMythicArchetypeRow> Catalog, const UMythicRoleDatabase *RoleDB,
    const FMythicArchetypeContext &Context, uint32 NameHash) {
    const FMythicArchetypeRow *Chosen = nullptr;
    const FGameplayTag Role = DeriveArchetype(Catalog, Context, NameHash, Chosen);
    return RoleAllowsFaction(RoleDB ? RoleDB->FindRole(Role) : nullptr, Context.FactionTag) ? Role : TAG_NPC_ROLE_CIVILIAN;
}

FMythicPedSpawnResult MythicPedFactory::QueueAmbientPeds(UWorld &World, const FMythicPedSpawnRequest &Request) {
    const auto Reject = [&Request](FString Error) { return FMythicPedSpawnResult{Request.Count, 0, MoveTemp(Error)}; };
    if (!IsInGameThread() || !World.IsGameWorld() || World.IsNetMode(NM_Client) || World.bIsTearingDown) {
        return Reject(TEXT("Ped requests require the authoritative game world."));
    }
    if (Request.Purpose != EMythicPedPurpose::Ambient || Request.Count < 1 || Request.Count > MaxPedsPerRequest || Request.Location.ContainsNaN()) {
        return Reject(FString::Printf(TEXT("Provide a valid location and a count from 1 to %d."), MaxPedsPerRequest));
    }
    if (Request.Species.IsValid() && (Request.Role.IsValid() || Request.Faction.IsValid())) {
        return Reject(TEXT("Creature species cannot be combined with a humanoid role or faction."));
    }

    UGameInstance *GI = World.GetGameInstance();
    UMythicLivingWorldSubsystem *LivingWorld = GI ? GI->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    if (!LivingWorld || !LivingWorld->IsSystemActive()) {
        return Reject(TEXT("LivingWorld has not initialized."));
    }
    const UMythicLivingWorldSettings *Settings = LivingWorld->GetSettings();
    const UMythicTerritoryGrid *Grid = LivingWorld->GetTerritoryGrid();
    const UMythicFactionDatabase *FactionDB = LivingWorld->GetFactionDatabase();
    UMythicPersistentNPCRegistry *Registry = LivingWorld->GetPersistentNPCRegistry();
    UMassEntitySubsystem *Mass = World.GetSubsystem<UMassEntitySubsystem>();
    FMythicCellCoord RequestCell;
    if (!Settings || !Grid || !FactionDB || !Registry || !Mass
        || !ResolvePedCell(*Grid, Request.Location, RequestCell)) {
        return Reject(TEXT("The request needs an initialized LivingWorld territory cell."));
    }
    FMassEntityManager &Manager = Mass->GetMutableEntityManager();
    if (Manager.IsProcessing()) {
        return Reject(TEXT("Mass is processing. Submit the request between simulation ticks."));
    }
    FMassEntityQuery DebugPeds(Manager.AsShared());
    DebugPeds.AddTagRequirement<FMythicDebugPedTag>(EMassFragmentPresence::All);
    if (DebugPeds.GetNumMatchingEntities() > MaxDebugPedsInWorld - Request.Count) {
        return Reject(FString::Printf(TEXT("The world debug ped budget is %d active logical peds."), MaxDebugPedsInWorld));
    }

    const FMythicCreatureSpeciesRow *Species = nullptr;
    const UClass *BodyClass = Settings->EmbodiedNPCClass.Get();
    if (Request.Species.IsValid()) {
        Species = LivingWorld->FindCreatureSpecies(Request.Species);
        BodyClass = Species ? LivingWorld->FindCreatureEmbodimentClass(Species->SpeciesId) : nullptr;
        if (!BodyClass) {
            return Reject(FString::Printf(TEXT("No ready creature body for %s."), *Request.Species.ToString()));
        }
    } else if (Settings->EmbodiedNPCClass.IsNull()) {
        return Reject(TEXT("The LivingWorld settings have no humanoid body class."));
    }

    FMythicFactionId Faction;
    FMythicFactionData FactionData;
    FMythicSettlementData Settlement;
    FMythicArchetypeContext ArchetypeContext;
    const UMythicRoleDatabase *RoleDB = nullptr;
    TConstArrayView<FMythicArchetypeRow> Catalog;
    if (!Species) {
        const bool bInSettlement = LivingWorld->CopySettlementAtCell(RequestCell, Settlement);
        if (Request.Faction.IsValid()) {
            if (!FactionDB->FindFactionByTag(Request.Faction, FactionData, &Faction)) {
                return Reject(FString::Printf(TEXT("No LivingWorld faction for %s."), *Request.Faction.ToString()));
            }
        } else {
            Faction = bInSettlement ? Settlement.GoverningFaction : Grid->GetDominantFaction(RequestCell);
            if (Faction.IsValid()) {
                FactionDB->GetFaction(Faction, FactionData);
            }
        }

        RoleDB = Settings->RoleDatabase.LoadSynchronous();
        Catalog = MythicArchetypeDefaults::GetCodeDefaultArchetypes();
        if (const UMythicArchetypeCatalog *Asset = Settings->ArchetypeCatalog.LoadSynchronous()) {
            Catalog = Asset->Archetypes;
        }
        if (Request.Role.IsValid()) {
            const auto *Role = RoleDB ? RoleDB->FindRole(Request.Role) : nullptr;
            if (!Role && !Catalog.ContainsByPredicate([&Request](const FMythicArchetypeRow &Row) { return Row.RoleTag == Request.Role; })) {
                return Reject(FString::Printf(TEXT("No authored NPC role for %s."), *Request.Role.ToString()));
            }
            if (!RoleAllowsFaction(Role, FactionData.FactionTag)) {
                return Reject(FString::Printf(TEXT("%s is unavailable for the resolved faction."), *Request.Role.ToString()));
            }
        }
        ArchetypeContext.WealthNorm = FMath::Clamp(FactionData.Reserves.Wealth / FMath::Max(1.0f, Settings->MaxReserve), 0.0f, 1.0f);
        ArchetypeContext.Military = FMath::Clamp(FactionData.MilitaryStrength, 0.0f, 1.0f);
        ArchetypeContext.Economy = ResolveEconomy(Settlement.Economy, FactionData.BaseProduction);
        const UMythicClockSubsystem *Clock = World.GetSubsystem<UMythicClockSubsystem>();
        if (!Clock) {
            return Reject(TEXT("The world clock is unavailable."));
        }
        ArchetypeContext.DayFactor = Clock->GetDayFactor();
        ArchetypeContext.FactionTag = FactionData.FactionTag;
        ArchetypeContext.bWildernessContext = !bInSettlement;
    }

    const auto *Body = BodyClass ? Cast<AMythicNPCCharacter>(BodyClass->GetDefaultObject(false)) : nullptr;
    const UCapsuleComponent *Capsule = Body ? Body->GetCapsuleComponent() : nullptr;
    const double Spacing = Capsule ? FMath::Max(MinimumDebugPedSpacing, 2.0f * Capsule->GetScaledCapsuleRadius() + DebugPedGap)
                                   : MinimumDebugPedSpacing;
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
            FMythicHumanoidPedData Ped;
            Ped.Identity.Faction = Faction;
            Ped.Identity.Cell = Cell;
            if (!FMythicNPCGenerator::CreateGeneratedIdentity(*Registry, EMythicEntityIdentityProvenance::Runtime,
                    Ped.Identity, FactionData.Population > 50 || !Faction.IsValid(), Seed)) {
                continue;
            }
            ArchetypeContext.Biome = Grid->GetBiomeAtCell(Cell);
            Ped.Identity.RoleTag = Request.Role.IsValid() ? Request.Role
                : ResolveGeneratedRole(Catalog, RoleDB, ArchetypeContext, Ped.Identity.NameSeed);
            Ped.Schedule.HomeCell = Cell;
            Ped.Schedule.WorkCell = Cell;
            Ped.Identity.SpawnOverridePos = Location;
            Ped.Identity.bHasSpawnOverride = true;
            Humanoids.Add(MoveTemp(Ped));
        }
    }
    CreateHumanoidEntities(Manager, MakeArrayView(Humanoids), true);
    CreateCreatureEntities(Manager, MakeArrayView(Creatures), true);
    const int32 Queued = Humanoids.Num() + Creatures.Num();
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

FGameplayTag MythicPedFactory::DeriveArchetype(
    TConstArrayView<FMythicArchetypeRow> Catalog,
    const FMythicArchetypeContext &Ctx,
    uint32 NameHash,
    const FMythicArchetypeRow *&OutChosen) {
    OutChosen = nullptr;

    const int32 EcoIdx = static_cast<int32>(Ctx.Economy);
    const int32 BiomeIdx = static_cast<int32>(Ctx.Biome);

    auto EffectiveWeight = [&Ctx, EcoIdx, BiomeIdx](const FMythicArchetypeRow &Row) -> float {
        if (!Row.RequiredFactionTags.IsEmpty()) {
            const FGameplayTagContainer FactionTagContainer(Ctx.FactionTag);
            if (!Row.RequiredFactionTags.HasAny(FactionTagContainer)) {
                return 0.0f;
            }
        }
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

    float Total = 0.0f;
    for (const FMythicArchetypeRow &Row : Catalog) {
        Total += EffectiveWeight(Row);
    }

    if (Total <= UE_KINDA_SMALL_NUMBER) {
        return TAG_NPC_ROLE_CIVILIAN;
    }

    const uint32 Seed = HashCombine(NameHash, 0x41726368u);
    const float Roll = (static_cast<float>(Seed & 0xFFFFFFu) / 16777216.0f) * Total;

    float Cumulative = 0.0f;
    const FMythicArchetypeRow *Last = nullptr;
    for (const FMythicArchetypeRow &Row : Catalog) {
        const float W = EffectiveWeight(Row);
        if (W <= 0.0f) {
            continue;
        }
        Last = &Row;
        Cumulative += W;
        if (Roll < Cumulative) {
            OutChosen = &Row;
            return Row.RoleTag.IsValid() ? Row.RoleTag : TAG_NPC_ROLE_CIVILIAN;
        }
    }

    if (Last) {
        OutChosen = Last;
        return Last->RoleTag.IsValid() ? Last->RoleTag : TAG_NPC_ROLE_CIVILIAN;
    }
    return TAG_NPC_ROLE_CIVILIAN;
}
