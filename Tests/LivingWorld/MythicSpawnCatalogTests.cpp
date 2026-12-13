#if WITH_DEV_AUTOMATION_TESTS

#include "Mass/Tags/MythicMassTags.h"
#include "Engine/World.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicDeveloperSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSpawnCatalogTest, "Mythic.Content.Identity.SpawnCatalog",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSpawnCatalogTest::RunTest(const FString&) {
    using namespace MythicPedFactory;
    const auto* Developer = GetDefault<UMythicDeveloperSettings>();
    const auto* Settings = Developer->LivingWorldSettings.LoadSynchronous();
    auto* Kinds = Settings ? Settings->CreatureSpeciesTable.LoadSynchronous() : nullptr;
    auto* Presentations = Developer->CreaturePresentationTable.LoadSynchronous();
    const auto Catalog = CompileSpawnCatalog(Kinds, Presentations, EAudit::LoadAssets);
    AddInfo(Catalog.Report());
    for (const auto& Error : Catalog.Errors) AddError(Error);
    if (!Catalog.Errors.IsEmpty() || !Kinds || !Presentations) return false;
    TestEqual(TEXT("All authored kinds have one runtime id"), Catalog.SpeciesIds.Num(), Catalog.SpeciesRows);
    TestEqual(TEXT("Every directed kind pair resolves"), Catalog.KindRelations.ResolvedPairs(), FMath::Square(Catalog.KindRelations.NumKinds()));
    TestEqual(TEXT("Every authored rule wins a match"), Catalog.KindRelations.UsedRules(), Catalog.RelationRules);
    TestEqual(TEXT("One presentation per embodied kind"), Catalog.PresentationRows, Catalog.Embodied);
    if (!TestTrue(TEXT("The shipped tables include both ecology and presentation"), !Catalog.Wild.IsEmpty()
        && !Catalog.Domestic.IsEmpty() && Catalog.PresentationRows > 0 && Catalog.Providers > 0)) return false;

    const auto* Factions = Settings->FactionSettings.LoadSynchronous();
    const auto Roles = LoadRoles(Factions, EAudit::LoadAssets);
    AddInfo(Roles.Report());
    for (const auto& Error : Roles.Errors) AddError(Error);
    if (!Roles.Errors.IsEmpty() || !Factions) return false;
    TestEqual(TEXT("Every registered key has an asset"), Roles.RoleKeys, Roles.Definitions);
    TestEqual(TEXT("Every authored role reaches a live selector"), Roles.Definitions, Roles.Rows.Num());
    TestTrue(TEXT("Actual possessions resolve through Itemization"), Roles.Possessions >= Roles.ItemAssets.Num()
        && !Roles.ItemAssets.IsEmpty());
    auto* BrokenFactions = DuplicateObject<UMythicFactionDatabaseSettings>(Factions, GetTransientPackage());
    BrokenFactions->InitialFactions.RemoveAll([&](const auto& Faction) {
        return Faction.FactionTag == Roles.EnemyFaction;
    });
    TestFalse(TEXT("An authored enemy with a missing host fails validation"),
        LoadRoles(BrokenFactions, EAudit::References).Errors.IsEmpty());

    // Break links only on transient copies. Each fault must fail the same compiler used at startup.
    auto* Changed = DuplicateObject<UDataTable>(Presentations, GetTransientPackage());
    const auto Key = Changed->GetRowNames()[0];
    auto* Row = Changed->FindRow<FMythicCreaturePresentationRow>(Key, TEXT("Spawn catalog audit"));
    if (!Row) return false;
    Row->SpeciesId = 0;
    const auto Dangling = CompileSpawnCatalog(Kinds, Changed, EAudit::References);
    TestFalse(TEXT("An unknown presentation key is rejected"), Dangling.Errors.IsEmpty());
    Changed->RemoveRow(Key);
    const auto Missing = CompileSpawnCatalog(Kinds, Changed, EAudit::References);
    TestFalse(TEXT("Removing the broken row still leaves a missing reverse link"), Missing.Errors.IsEmpty());

    auto* Unreachable = DuplicateObject<UDataTable>(Kinds, GetTransientPackage());
    const auto Wild = Catalog.Wild.CreateConstIterator().Value()[0]->SpeciesId;
    Unreachable->ForeachRow<FMythicCreatureSpeciesRow>(TEXT("Spawn reachability"),
        [&](FName Name, const FMythicCreatureSpeciesRow& Kind) {
            if (Kind.SpeciesId == Wild) {
                Unreachable->FindRow<FMythicCreatureSpeciesRow>(Name, TEXT("Spawn reachability"))->SpawnWeight = 0.f;
            }
        });
    TestFalse(TEXT("A definition without a live source fails reachability"),
        CompileSpawnCatalog(Unreachable, Presentations, EAudit::References).Errors.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSpawnIdentityTest, "Mythic.LivingWorld.Identity.SpawnParity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSpawnIdentityTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto* Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Living || !Living->IsSystemActive() || !Mass) return false;
    auto* Registry = Living->GetPersistentNPCRegistry();
    const auto* Grid = Living->GetTerritoryGrid();
    const auto* Kinds = Living->GetSettings()->CreatureSpeciesTable.Get();
    if (!Registry || !Grid || !Kinds) return false;
    const FMythicCellCoord Cell = Grid->WorldToCell(FVector::ZeroVector);
    const FVector Location = Grid->CellToWorld(Cell);
    const auto& Catalog = Living->GetRoleCatalog();
    FMythicPedSpawnRequest RoleRequest;
    RoleRequest.Purpose = EMythicPedPurpose::HostileCamp;
    RoleRequest.Cell = Cell;
    RoleRequest.Location = Location;
    RoleRequest.Seed = static_cast<int32>(GetTypeHash(Catalog.EnemyFaction));
    RoleRequest.SettlementEconomy = EMythicSettlementEconomy::Generic;
    MythicPedFactory::FRoleBatch Batch;
    FMythicHumanoidPedData Camp;
    const int32 BeforeRequest = Registry->GetIdentityCount();
    if (!TestTrue(TEXT("A camp resolves the authored host"), MythicPedFactory::Resolve(*Living, RoleRequest, Batch))) return false;
    TestEqual(TEXT("Preparing a draw issues no record"), Registry->GetIdentityCount(), BeforeRequest);
    if (!TestTrue(TEXT("Authority issues the camp identity"), MythicPedFactory::PrepareSpawn(*Living, RoleRequest, Batch, Camp))) return false;
    const auto* CampRole = Catalog.Find(Camp.Identity.RoleTag);
    TestTrue(TEXT("Camp identity has an enemy role with a living host"),
        CampRole && CampRole->Anchor == EMythicSpawnPointPurpose::Enemy && Camp.Identity.Faction.IsValid());
    RoleRequest.SettlementEconomy.Reset();
    for (auto Purpose : {EMythicPedPurpose::Ambush, EMythicPedPurpose::Ambient}) {
        RoleRequest.Purpose = Purpose;
        if (Purpose == EMythicPedPurpose::Ambient) RoleRequest.Role = Camp.Identity.RoleTag;
        FMythicHumanoidPedData Other;
        if (!MythicPedFactory::Resolve(*Living, RoleRequest, Batch)
            || !MythicPedFactory::PrepareSpawn(*Living, RoleRequest, Batch, Other)) return false;
        TestTrue(TEXT("One authored hostile identity policy for camps, ambushes and explicit ambient requests"),
            Camp.Identity.EntityId != Other.Identity.EntityId && Camp.Identity.RoleTag == Other.Identity.RoleTag
            && Camp.Identity.Faction == Other.Identity.Faction && Camp.Identity.NameSeed == Other.Identity.NameSeed
            && Camp.Identity.VisualArchetype == Other.Identity.VisualArchetype
            && Camp.Identity.DemographicFlags == Other.Identity.DemographicFlags);
    }
    const int32 BeforeInvalid = Registry->GetIdentityCount();
    RoleRequest.Role = Catalog.EnemyFaction;
    TestFalse(TEXT("An unrelated registered tag cannot become a role"), MythicPedFactory::Resolve(*Living, RoleRequest, Batch));
    TestFalse(TEXT("A rejected request cannot reuse the previous batch"),
        MythicPedFactory::PrepareSpawn(*Living, RoleRequest, Batch, Camp));
    TestEqual(TEXT("Invalid requests cannot leave orphan records"), Registry->GetIdentityCount(), BeforeInvalid);

    TArray<FMythicCreaturePedData> Natural;
    TMap<uint8, int32> ByKind;
    int32 ExpectedDebug = 0;
    Kinds->ForeachRow<FMythicCreatureSpeciesRow>(TEXT("Real ecology and ambient spawns"),
        [&](FName Name, const FMythicCreatureSpeciesRow& Kind) {
            FMythicPedSpawnRequest Request;
            Request.Purpose = EMythicPedPurpose::Ecology;
            Request.Cell = Cell;
            Request.Location = Location;
            Request.Species = Kind.SpeciesTag;
            Request.Seed = static_cast<int32>(GetTypeHash(Name));
            if (Kind.Habitat == EMythicCreatureHabitat::Domestic) Request.LivestockRadius = FMythicAuthoredSpawnAnchor{}.LivestockRadius;
            const int32 Before = Registry->GetIdentityCount();
            FMythicCreaturePedData Ped;
            if (!TestTrue(TEXT("Ecology resolves every configured kind"), MythicPedFactory::Resolve(*Living, Request, Ped))) return;
            TestTrue(TEXT("The resolver stores the selected kind in the Mass identity"), Ped.Identity.KindTag == Kind.SpeciesTag);
            TestEqual(TEXT("Resolution cannot issue identities"), Registry->GetIdentityCount(), Before);
            if (!TestTrue(TEXT("Authority commits the requested identity"), MythicPedFactory::PrepareSpawn(*Living, Request, Ped))) return;
            ByKind.Add(Kind.SpeciesId, Natural.Add(Ped));
            Request.Purpose = EMythicPedPurpose::Ambient;
            const auto Result = MythicPedFactory::QueueAmbientPeds(*World, Request);
            const bool bEmbodied = !Kind.EmbodimentClass.IsNull();
            TestEqual(*Name.ToString(), Result.Queued, static_cast<int32>(bEmbodied));
            ExpectedDebug += bEmbodied;
            TestEqual(TEXT("An unavailable ambient body leaves no orphan record"),
                Registry->GetIdentityCount(), Before + 1 + static_cast<int32>(bEmbodied));
        });
    auto& Manager = Mass->GetMutableEntityManager();
    MythicPedFactory::CreateCreatureEntities(Manager, Natural);
    FMassEntityQuery Query(Manager.AsShared());
    Query.AddTagRequirement<FMythicCreatureTag>(EMassFragmentPresence::All);
    Query.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Query.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly);
    FMassExecutionContext Context(Manager);
    int32 Verified = 0;
    Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Profiles = Chunk.GetFragmentView<FMythicCreatureFragment>();
        const bool bDebug = Chunk.DoesArchetypeHaveTag<FMythicDebugPedTag>();
        for (int32 Index = 0; Index < Identities.Num(); ++Index) {
            const auto& Identity = Identities[Index];
            const auto& Profile = Profiles[Index];
            const auto* ExpectedIndex = ByKind.Find(Profile.SpeciesId);
            if (!ExpectedIndex) continue;
            const auto& Expected = Natural[*ExpectedIndex];
            if (!bDebug && Identity.EntityId != Expected.Identity.EntityId) continue;
            const auto* Record = Registry->FindIdentityRecord(Identity.EntityId);
            TestTrue(TEXT("A single registry record owns the same seed and ecology provenance"),
                Record && Record->Provenance == EMythicEntityIdentityProvenance::CreatureEcology && Record->NameSeed == Expected.Identity.NameSeed);
            TestTrue(TEXT("Both paths agree on cell, profile, variation and habitat"),
                Identity.Cell == Cell && Identity.VisualArchetype == Expected.Identity.VisualArchetype
                && Identity.KindTag == Expected.Identity.KindTag
                && Profile.DenCell == Cell && Profile.BaseAggression == Expected.Creature.BaseAggression
                && Profile.TerritorialRadius == Expected.Creature.TerritorialRadius
                && Profile.LivestockRadius == Expected.Creature.LivestockRadius);
            if (bDebug) TestTrue(TEXT("A debug projection has its own identity at the requested anchor"),
                Identity.EntityId != Expected.Identity.EntityId && Identity.bHasSpawnOverride && Identity.SpawnOverridePos.Equals(Location));
            ++Verified;
        }
    });
    TestEqual(TEXT("Every source reaches Mass"), Verified, Natural.Num() + ExpectedDebug);
    TestEqual(TEXT("Every authored kind participates"), Natural.Num(), Kinds->GetRowMap().Num());
    return true;
}

#endif
