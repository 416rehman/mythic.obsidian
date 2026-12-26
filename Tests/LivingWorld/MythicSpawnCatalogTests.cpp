#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Reverse.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Mass/Tags/MythicMassTags.h"
#include "AssetRegistry/AssetRegistryState.h"
#include "Engine/World.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicCombatSettings.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcCatalog.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
bool CheckCookedIdentity(FAutomationTestBase& Test, const FString& Filename) {
    FAssetRegistryState State;
    FAssetRegistryLoadOptions Options;
    Options.bLoadDependencies = false;
    Options.bLoadPackageData = false;
    if (!FAssetRegistryState::LoadFromDisk(*Filename, Options, State)) {
        Test.AddError(FString::Printf(TEXT("Cannot load cooked registry %s."), *Filename));
        return false;
    }

    auto& Manager = UAssetManager::Get();
    TMap<FSoftObjectPath, FPrimaryAssetId> Pending;
    TSet<FTopLevelAssetPath> Classes;
    const auto Expect = [&](UClass* Class, FPrimaryAssetType Type) {
        Classes.Add(Class->GetClassPathName());
        TArray<FPrimaryAssetId> Keys;
        Manager.GetPrimaryAssetIdList(Type, Keys);
        for (const auto& Key : Keys) Pending.Add(Manager.GetPrimaryAssetPath(Key), Key);
    };
    Expect(UMythicNpcKindDefinition::StaticClass(), UMythicNpcKindDefinition::PrimaryAssetType);
    Expect(UMythicNpcRoleDefinition::StaticClass(), UMythicNpcRoleDefinition::PrimaryAssetType);
    Expect(UMythicNpcGroupDefinition::StaticClass(), UMythicNpcGroupDefinition::PrimaryAssetType);
    Expect(UMythicNpcActivityDefinition::StaticClass(), UMythicNpcActivityDefinition::PrimaryAssetType);
    Expect(UMythicNpcDialogueDefinition::StaticClass(), UMythicNpcDialogueDefinition::PrimaryAssetType);
    Expect(UMythicNpcEncounterDefinition::StaticClass(), UMythicNpcEncounterDefinition::PrimaryAssetType);
    const int32 Expected = Pending.Num();
    int32 Unexpected = 0;
    State.EnumerateAllAssets([&](const FAssetData& Asset) {
        if (!Classes.Contains(Asset.AssetClassPath)) return;
        const auto Path = Asset.GetSoftObjectPath();
        const auto* Key = Pending.Find(Path);
        if (!Key || *Key != Asset.GetPrimaryAssetId()) {
            Test.AddError(FString::Printf(TEXT("Unexpected cooked identity %s at %s."),
                *Asset.GetPrimaryAssetId().ToString(), *Path.ToString()));
            ++Unexpected;
            return;
        }
        Pending.Remove(Path);
    });
    for (const auto& [Path, Id] : Pending) {
        Test.AddError(FString::Printf(TEXT("Cook omitted %s at %s."), *Id.ToString(), *Path.ToString()));
    }
    Test.AddInfo(FString::Printf(TEXT("Cooked identity: %d/%d primary assets, %d unexpected in %s."),
        Expected - Pending.Num(), Expected, Unexpected, *Filename));
    return Expected > 0 && Pending.IsEmpty() && Unexpected == 0;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSpawnCatalogTest, "Mythic.Content.Identity.SpawnCatalog",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSpawnCatalogTest::RunTest(const FString&) {
    using namespace MythicNpcSpawner;
    const auto Catalog = LoadKinds(EAudit::LoadAssets);
    AddInfo(Catalog.Report());
    for (const auto& Error : Catalog.Errors) AddError(Error);
    if (!Catalog.Errors.IsEmpty() || !Catalog.RoleKind) return false;
    TestEqual(TEXT("All authored kinds have one definition"), Catalog.Definitions.Num(), Catalog.AuthoredKinds);
    TestEqual(TEXT("Every directed kind pair resolves"), Catalog.KindRelations.ResolvedPairs(), FMath::Square(Catalog.KindRelations.NumKinds()));
    TestEqual(TEXT("Every authored rule wins a match"), Catalog.KindRelations.UsedRules(), Catalog.RelationRules);
    TestEqual(TEXT("One Mass provider per ecology profile"), Catalog.Providers, Catalog.Definitions.Num() - 1);
    if (!TestTrue(TEXT("The shipped kinds include both ecology and presentation"), !Catalog.Wild.IsEmpty()
        && !Catalog.Domestic.IsEmpty() && Catalog.Providers > 0)) return false;

    const auto* Factions = UMythicWorldSimulationSettings::Get().FactionSettings.LoadSynchronous();
    const auto Roles = LoadRoles(Factions, Catalog.RoleKind, EAudit::LoadAssets);
    AddInfo(Roles.Report());
    for (const auto& Error : Roles.Errors) AddError(Error);
    if (!Roles.Errors.IsEmpty() || !Factions) return false;
    TestEqual(TEXT("Every registered key has an asset"), Roles.RoleKeys, Roles.Definitions);
    TestEqual(TEXT("Every authored role reaches a live selector"), Roles.Definitions, Roles.Rows.Num());
    TestEqual(TEXT("Every activity has a selector"), Roles.Activities.Num(), Roles.ActivityKeys);
    TestEqual(TEXT("Every encounter has a selector"), Roles.Encounters.Num(), Roles.EncounterKeys);
    TestEqual(TEXT("Every dialogue line has a selector"), Roles.Dialogue.Num(), Roles.DialogueKeys);
    TestEqual(TEXT("Every registered assignment is available"), Roles.Assignments.Num(), Roles.AssignmentKeys);
    TestTrue(TEXT("Actual possessions resolve through Itemization"), Roles.Possessions >= Roles.ItemAssets.Num()
        && !Roles.ItemAssets.IsEmpty());
    FString CookedRegistry;
    if (FParse::Value(FCommandLine::Get(), TEXT("MythicCookedRegistry="), CookedRegistry)
        && !CheckCookedIdentity(*this, CookedRegistry)) return false;
    auto* BrokenFactions = DuplicateObject<UMythicFactionDatabaseSettings>(Factions, GetTransientPackage());
    BrokenFactions->InitialFactions.RemoveAll([&](const auto& Faction) {
        return Faction.FactionTag == Roles.EnemyFaction;
    });
    TestFalse(TEXT("An authored enemy with a missing host fails validation"),
        LoadRoles(BrokenFactions, Catalog.RoleKind, EAudit::References).Errors.IsEmpty());

    // Faults belong on transient copies so a failing check cannot dirty the designer's assets.
    TArray<FString> Errors;
    auto Definitions = LoadDefinitions<UMythicNpcRoleDefinition>(false, Errors);
    if (!TestTrue(TEXT("The shipped definitions are present"), Errors.IsEmpty() && Catalog.RoleKind
        && !Catalog.RoleKind->Assignments.IsEmpty() && !Definitions.IsEmpty())) return false;
    auto* Scheduled = DuplicateObject<UMythicNpcKindDefinition>(Catalog.RoleKind, GetTransientPackage());
    const auto InvalidRoles = [&] { return !CompileRoleCatalog(Factions, Definitions, Scheduled, EAudit::References).Errors.IsEmpty(); };
    auto& Person = Scheduled->Assignments[0];
    const auto Authored = Person;
    Person.Role = Roles.EnemyFaction;
    TestTrue(TEXT("An assignment with a missing role is rejected"), InvalidRoles());
    Person = Authored;
    Person.Tier = Roles.EnemyFaction;
    TestTrue(TEXT("Combat tier must resolve to rank data"), InvalidRoles());
    Person = Authored;
    Person.Traits.AddTag(Person.Assignment);
    TestTrue(TEXT("Extra traits cannot assign jobs"), InvalidRoles());
    Person = Authored;
    Person.Proficiencies.AddDefaulted();
    TestTrue(TEXT("A missing proficiency fails before an NPC can be hit"), InvalidRoles());
    Person = Authored;
    Person.SightRadius = Scheduled->Body.Sight;
    Person.LoseSightRadius = 0.f;
    TestTrue(TEXT("Pursuit cannot end inside the detection radius"), InvalidRoles());
    Person = Authored;
    Person.FlightOrFightOverrides.Add(Roles.EnemyFaction, 2.f);
    TestTrue(TEXT("An invalid faction preference is rejected"), InvalidRoles());
    Person = Authored;
    const auto Blames = [&](const FString& Words) {
        const auto Problems = CompileRoleCatalog(Factions, Definitions, Scheduled, EAudit::References).Errors;
        return Problems.ContainsByPredicate([&Words](const FString& Problem) { return Problem.Contains(Words); });
    };
    Person.Ties.Add({Roles.EnemyFaction});
    TestTrue(TEXT("A relative who does not exist is named"), Blames(Roles.EnemyFaction.ToString()));
    Person.Ties = {{Scheduled->Assignments.Last().Assignment, EMythicSocialRelation::Family, 0.f}};
    TestTrue(TEXT("A tie without strength is named"), Blames(Scheduled->Assignments.Last().Assignment.ToString()));
    Person = Authored;
    auto* Archetype = DuplicateObject<UMythicNpcRoleDefinition>(Definitions[0], GetTransientPackage());
    Definitions[0] = Archetype;
    const auto WeightBefore = Archetype->Archetype.BaseWeight;
    Archetype->Archetype.BaseWeight = 0.f;
    TestTrue(TEXT("An unreachable role is rejected"), InvalidRoles());
    Archetype->Archetype.BaseWeight = WeightBefore;
    TestFalse(TEXT("Correcting the assignment and role restores the production catalog"), InvalidRoles());
    Definitions.Add(Archetype);
    TestTrue(TEXT("Two definitions cannot share a role"), InvalidRoles());
    Definitions.Pop();
    Definitions.RemoveAt(0);
    TestTrue(TEXT("Removing an archetype fails the reverse lookup"), InvalidRoles());

    TArray<UMythicNpcKindDefinition*> Assets;
    for (const auto& Kind : Catalog.Definitions) Assets.Add(Kind.Get());
    Algo::Reverse(Assets);
    const auto Reversed = CompileSpawnCatalog(Assets, EAudit::References);
    for (const auto* Asset : Assets) {
        const auto Id = Catalog.KindRelations.Find(Asset->Profile.KindTag);
        if (!TestTrue(TEXT("Catalog order cannot change network ids"), Reversed.Find(Id) == Asset)) return false;
        auto Profile = Asset->Profile;
        Profile.RefreshSeed();
        TestEqual(TEXT("A loaded kind draws its salt from the tag"), Asset->Profile.KindSeed, Profile.KindSeed);
    }
    const int32 Index = Assets.IndexOfByPredicate([](const auto* Kind) {
        return Kind->Profile.Habitat == EMythicNpcHabitat::Wild
            && !Kind->Presentation.Provider.IsNull() && !Kind->Profile.HarvestYields.IsEmpty();
    });
    if (!TestTrue(TEXT("A wild kind has a Mass view and harvest yields"), Index != INDEX_NONE)) return false;
    const auto Rejected = [&] { return !CompileSpawnCatalog(Assets, EAudit::References).Errors.IsEmpty(); };
    auto* Changed = DuplicateObject<UMythicNpcKindDefinition>(Assets[Index], GetTransientPackage());
    Assets[Index] = Changed;
    auto& Yield = Changed->Profile.HarvestYields[0];
    const auto Material = Yield.Item;
    const int32 Quantity = Yield.Quantity;
    Yield.Item = DuplicateObject<UItemDefinition>(Material.Get(), GetTransientPackage());
    Yield.Item->Fragments.Reset();
    TestTrue(TEXT("A skinning material that cannot receive a quality grade is rejected"), Rejected());
    Yield.Item = Material;
    Yield.Quantity = 0;
    TestTrue(TEXT("A skinning row must grant something"), Rejected());
    Yield.Quantity = Material->StackSizeMax + Quantity;
    TestFalse(TEXT("A yield can fill more than one stack"), Rejected());
    Yield.Quantity = Quantity;
    TestFalse(TEXT("The shipped yields are valid"), Rejected());
    const auto Body = Changed->Body.Rig;
    Changed->Body.Rig = nullptr;
    TestTrue(TEXT("A provider without a matching body is rejected"), Rejected());
    Changed->Body.Rig = Body;
    TestFalse(TEXT("The restored asset compiles"), Rejected());
    const auto Weight = Changed->Profile.SpawnWeight;
    Changed->Profile.SpawnWeight = 0.f;
    TestTrue(TEXT("A definition without a live source fails reachability"), Rejected());
    Changed->Profile.SpawnWeight = Weight;
    const auto Band = Changed->Levels;
    Changed->Levels.Maximum = 0;
    TestTrue(TEXT("An inverted combat band cannot ship"), Rejected());
    Changed->Levels = Band;
    Assets.Add(Changed);
    TestTrue(TEXT("A duplicate kind id cannot ship"), Rejected());
    Assets.Pop();
    Assets.RemoveAtSwap(Index);
    TestTrue(TEXT("A registered kind cannot be orphaned"), Rejected());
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
    if (!Registry || !Grid) return false;
    const FMythicCellCoord Cell = Grid->WorldToCell(FVector::ZeroVector);
    const FVector Location = Grid->CellToWorld(Cell);
    const auto& Catalog = Living->GetRoleCatalog();
    FMythicNpcSpawnRequest RoleRequest;
    RoleRequest.Purpose = EMythicNpcPurpose::HostileCamp;
    RoleRequest.Cell = Cell;
    RoleRequest.Location = Location;
    RoleRequest.Seed = static_cast<int32>(GetTypeHash(Catalog.EnemyFaction));
    RoleRequest.SettlementEconomy = EMythicSettlementEconomy::Generic;
    MythicNpcSpawner::FSpawnPlan Batch;
    FMythicNpcSpawn Camp;
    const int32 BeforeRequest = Registry->GetIdentityCount();
    if (!TestTrue(TEXT("A camp resolves the authored host"), MythicNpcSpawner::Resolve(*Living, RoleRequest, Batch))) return false;
    TestEqual(TEXT("Preparing a draw issues no record"), Registry->GetIdentityCount(), BeforeRequest);
    if (!TestTrue(TEXT("Authority issues the camp identity"), MythicNpcSpawner::PrepareSpawn(*Living, RoleRequest, Batch, Camp))) return false;
    const auto* CampRole = Catalog.Find(Camp.Identity.GetRoleTag());
    TestTrue(TEXT("Camp identity has an enemy role with a living host"),
        CampRole && CampRole->Anchor == EMythicSpawnPointPurpose::Enemy && Camp.Identity.GetFaction().IsValid());
    const auto* Created = Registry->FindIdentityRecord(Camp.Identity.GetEntityId());
    if (!TestTrue(TEXT("The role and region commit once at creation"), Created && CampRole && Created->Origin.IsSet())) return false;
    const auto Origin = Created->Origin;
    const int32 Region = MythicCombat::ResolveCombatLevelAt(World, Location);
    TestTrue(TEXT("An enemy has the selected role, kind and faction and its clamped level"),
        Origin.Role == Camp.Identity.GetRoleTag() && Origin.Kind == Catalog.Kind && Origin.Faction == Camp.Identity.GetFaction()
        && Origin.CombatLevel == CampRole->Levels.Resolve(Region));
    auto Moved = Camp.Identity;
    Moved.Cell = FMythicCellCoord(Grid->GetWidth() - 1, Grid->GetHeight() - 1);
    MythicTestIdentity::Edit(Moved).Faction = {};
    const auto* Kept = MythicNpcSpawner::ResolveOrigin(*Living, Moved);
    TestTrue(TEXT("Travel and a new allegiance cannot reroll combat level or naming culture"),
        Kept && Kept->CombatLevel == Origin.CombatLevel && Kept->Faction == Origin.Faction);
    TestEqual(TEXT("A defector keeps their original name"),
        FMythicNPCGenerator::ResolveName(Registry, Moved.GetEntityId(), Moved.GetNameSeed(), Moved.GetFaction()),
        FMythicNPCGenerator::ReconstructNameFromHash(Camp.Identity.GetNameSeed(), Origin.Faction.Index).ToString());
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Registry->Serialize(Writer);
    auto* Restored = NewObject<UMythicPersistentNPCRegistry>();
    FMemoryReader Reader(Bytes);
    Restored->Serialize(Reader);
    const auto* Saved = Restored->FindIdentityRecord(Camp.Identity.GetEntityId());
    TestTrue(TEXT("Saved identity preserves level and tags without runtime kind indices"), !Writer.IsError() && !Reader.IsError()
        && Saved && Saved->Origin.Kind == Origin.Kind && Saved->Origin.Role == Origin.Role
        && Saved->Origin.Faction == Origin.Faction && Saved->Origin.CombatLevel == Origin.CombatLevel);
    auto* Events = World->GetSubsystem<UMythicActionEventSubsystem>();
    if (!Events) return false;
    auto& Manager = Mass->GetMutableEntityManager();
    const auto CampId = Camp.Identity.GetEntityId();
    const auto Members = MythicNpcSpawner::CreateNpcs(Manager, MakeArrayView(&Camp, 1));
    if (!TestEqual(TEXT("The camp has one real Mass member"), Members.Num(), 1)) return false;
    auto& Lives = Events->GetCombatLifeStates();
    Lives.Upsert(CampId, {}, Members[0]);
    auto& Member = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Members[0]);
    MythicTestIdentity::Edit(Member).Faction = {};
    TestFalse(TEXT("A live defector no longer serves the founding faction"),
        MythicCurrency::ResolveNpcFaction(*World, CampId).IsValid());
    RoleRequest.SettlementEconomy.Reset();
    TArray<FMythicNpcSpawn> Scheduled;
    for (auto Purpose : {EMythicNpcPurpose::Ambush, EMythicNpcPurpose::Ambient}) {
        RoleRequest.Purpose = Purpose;
        if (Purpose == EMythicNpcPurpose::Ambient) RoleRequest.Role = Camp.Identity.GetRoleTag();
        FMythicNpcSpawn Other;
        if (!MythicNpcSpawner::Resolve(*Living, RoleRequest, Batch)
            || !MythicNpcSpawner::PrepareSpawn(*Living, RoleRequest, Batch, Other)) return false;
        const auto* Record = Registry->FindIdentityRecord(Other.Identity.GetEntityId());
        const auto OtherId = Other.Identity.GetEntityId();
        Lives.Upsert(OtherId, {}, Members[0]);
        TestEqual(TEXT("A stale binding cannot borrow another NPC's allegiance"),
            MythicCurrency::ResolveNpcFaction(*World, OtherId), Other.Identity.GetFaction());
        Lives.Remove(OtherId);
        TestTrue(TEXT("Camp, ambush and ambient combat levels agree"), Record && Record->Origin.CombatLevel == Origin.CombatLevel);
        TestTrue(TEXT("One authored hostile identity policy for camps, ambushes and explicit ambient requests"),
            Camp.Identity.GetEntityId() != Other.Identity.GetEntityId() && Camp.Identity.GetRoleTag() == Other.Identity.GetRoleTag()
            && Camp.Identity.GetFaction() == Other.Identity.GetFaction() && Camp.Identity.GetNameSeed() == Other.Identity.GetNameSeed()
            && Camp.Identity.GetVisualArchetype() == Other.Identity.GetVisualArchetype()
            && Camp.Identity.GetDemographicFlags() == Other.Identity.GetDemographicFlags());
        Scheduled.Add(MoveTemp(Other));
    }
    const int32 BeforeInvalid = Registry->GetIdentityCount();
    RoleRequest.Role = Catalog.EnemyFaction;
    TestFalse(TEXT("An unrelated registered tag cannot become a role"), MythicNpcSpawner::Resolve(*Living, RoleRequest, Batch));
    TestFalse(TEXT("A rejected request cannot reuse the previous batch"),
        MythicNpcSpawner::PrepareSpawn(*Living, RoleRequest, Batch, Camp));
    TestEqual(TEXT("Invalid requests cannot leave orphan records"), Registry->GetIdentityCount(), BeforeInvalid);

    TArray<FMythicNpcSpawn> Natural;
    TMap<FMythicKindId, int32> ByKind;
    int32 ExpectedDebug = 0;
    for (const auto& Definition : Living->GetKindDefinitions()) {
        const auto& Kind = Definition->Profile;
        if (Kind.Habitat == EMythicNpcHabitat::Scheduled) continue;
        const auto Id = Living->GetKindRelations().Find(Kind.KindTag);
        const FName Name = Kind.KindTag.GetTagName();
        FMythicNpcSpawnRequest Request;
        Request.Purpose = EMythicNpcPurpose::Ecology;
        Request.Cell = Cell;
        Request.Location = Location;
        Request.Kind = Kind.KindTag;
        Request.Seed = static_cast<int32>(GetTypeHash(Name));
        if (Kind.Habitat == EMythicNpcHabitat::Domestic) Request.LivestockRadius = FMythicAuthoredSpawnAnchor{}.LivestockRadius;
        const int32 Before = Registry->GetIdentityCount();
        FMythicNpcSpawn NpcRow;
        if (!TestTrue(TEXT("Ecology resolves every configured kind"), MythicNpcSpawner::Resolve(*Living, Request, Batch))) return false;
        TestTrue(TEXT("A habitat plan cannot inherit a previous job"), Batch.Kind == Kind.KindTag
            && Batch.Habitat.KindId == Id && Batch.Candidates.IsEmpty() && !Batch.Faction.IsValid());
        auto Changed = Request;
        Changed.Role = CampRole->Archetype.RoleTag;
        TestFalse(TEXT("A stale request cannot borrow another plan"), MythicNpcSpawner::PrepareSpawn(*Living, Changed, Batch, NpcRow));
        TestEqual(TEXT("Resolution and rejection issue no identities"), Registry->GetIdentityCount(), Before);
        if (!TestTrue(TEXT("Authority commits the requested identity"), MythicNpcSpawner::PrepareSpawn(*Living, Request, Batch, NpcRow))) return false;
        ByKind.Add(Id, Natural.Add(NpcRow));
        Request.Purpose = EMythicNpcPurpose::Ambient;
        const auto Result = MythicNpcSpawner::QueueAmbientNpcs(*World, Request);
        TestEqual(*Name.ToString(), Result.Queued, 1);
        ++ExpectedDebug;
        TestEqual(TEXT("Both ecology and ambient requests allocate exactly one identity"), Registry->GetIdentityCount(), Before + 2);
    }
    TArray<FMythicNpcSpawn> Mixed = Natural;
    if (!TestTrue(TEXT("The catalog has both schedules and habitats"), !Mixed.IsEmpty() && !Scheduled.IsEmpty())) return false;
    Mixed.Insert(Scheduled.Pop(), 0);
    Mixed.Append(Scheduled);
    const auto MixedEntities = MythicNpcSpawner::CreateNpcs(Manager, Mixed);
    if (!TestEqual(TEXT("The entire mixed draw reaches Mass"), MixedEntities.Num(), Mixed.Num())) return false;
    for (int32 Index = 0; Index < MixedEntities.Num(); ++Index) {
        const auto Entity = MixedEntities[Index];
        const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        TestTrue(TEXT("Changing composition preserves order and identity"), Identity.GetEntityId() == Mixed[Index].Identity.GetEntityId());
        TestTrue(TEXT("Every record carries the NPC tag"), Manager.DoesEntityHaveElement<FMythicNPCTag>(Entity));
        TestEqual(TEXT("Only jobs cost a schedule"), Manager.DoesEntityHaveElement<FMythicScheduleFragment>(Entity), Identity.GetRoleTag().IsValid());
        TestEqual(TEXT("Only habitat members carry a home"), Manager.DoesEntityHaveElement<FMythicHabitatFragment>(Entity), Mixed[Index].Habitat.KindId.IsValid());
    }
    FMassEntityQuery Query(Manager.AsShared());
    Query.AddTagRequirement<FMythicNPCTag>(EMassFragmentPresence::All);
    Query.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Query.AddRequirement<FMythicHabitatFragment>(EMassFragmentAccess::ReadOnly);
    FMassExecutionContext Context(Manager);
    int32 Verified = 0;
    Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Profiles = Chunk.GetFragmentView<FMythicHabitatFragment>();
        const bool bDebug = Chunk.DoesArchetypeHaveTag<FMythicDebugNpcTag>();
        for (int32 Index = 0; Index < Identities.Num(); ++Index) {
            const auto& Identity = Identities[Index];
            const auto& Profile = Profiles[Index];
            const auto* ExpectedIndex = ByKind.Find(Profile.KindId);
            if (!ExpectedIndex) continue;
            const auto& Expected = Natural[*ExpectedIndex];
            if (!bDebug && Identity.GetEntityId() != Expected.Identity.GetEntityId()) continue;
            const auto* Record = Registry->FindIdentityRecord(Identity.GetEntityId());
            TestTrue(TEXT("A single registry record owns the same seed and ecology provenance"),
                Record && Record->Provenance == EMythicEntityIdentityProvenance::NpcEcology && Record->NameSeed == Expected.Identity.GetNameSeed());
            const auto* Kind = Living->FindKind(Identity.GetKindTag());
            TestTrue(TEXT("Natural and debug spawns clamp the same danger level to their kind"),
                Kind && Record && Record->Origin.Kind == Identity.GetKindTag() && Record->Origin.CombatLevel == Kind->Levels.Resolve(Region));
            TestTrue(TEXT("Both paths agree on cell, profile, variation and habitat"),
                Identity.Cell == Cell && Identity.GetVisualArchetype() == Expected.Identity.GetVisualArchetype()
                && Identity.GetKindTag() == Expected.Identity.GetKindTag()
                && Profile.DenCell == Cell && Profile.BaseAggression == Expected.Habitat.BaseAggression
                && Profile.TerritorialRadius == Expected.Habitat.TerritorialRadius
                && Profile.LivestockRadius == Expected.Habitat.LivestockRadius);
            if (bDebug) TestTrue(TEXT("A debug projection has its own identity at the requested anchor"),
                Identity.GetEntityId() != Expected.Identity.GetEntityId() && Identity.bHasSpawnOverride && Identity.SpawnOverridePos.Equals(Location));
            ++Verified;
        }
    });
    TestEqual(TEXT("Every source reaches Mass"), Verified, Natural.Num() + ExpectedDebug);
    TestEqual(TEXT("Every authored kind participates"), Natural.Num(), Living->GetKindDefinitions().Num() - 1);
    return true;
}

#endif
