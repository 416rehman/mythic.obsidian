#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "GAS/MythicCombatRelationshipLibrary.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "Itemization/MythicLootSettings.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/Chronicle/MythicDossierComponent.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicNoNameIdentityTest,
    "Mythic.Currency.NoNameIdentity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNoNameIdentityTest::RunTest(const FString &Parameters) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    if (!TestNotNull(TEXT("standalone game instance created"), Game.Get())) {
        return false;
    }
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };

    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("standalone world initialized"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());

    AMythicPlayerState *PlayerState = World->SpawnActor<AMythicPlayerState>();
    AMythicPlayerController *Controller = World->SpawnActor<AMythicPlayerController>(World->GetAuthGameMode()->PlayerControllerClass);
    if (!TestTrue(TEXT("player state and controller spawned"), PlayerState != nullptr && Controller != nullptr)) {
        return false;
    }
    Controller->PlayerState = PlayerState;
    PlayerState->SetOwner(Controller);

    const FMythicEntityId PlayerId =
        FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    TestTrue(TEXT("player authority entity id assigned"), PlayerState->AuthoritySetPersistentEntityId(PlayerId));

    UMythicPlayerRegistrySubsystem *Registry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    if (!TestNotNull(TEXT("player registry exists"), Registry)) {
        return false;
    }
    TestEqual(TEXT("typed player id resolves player state"), Registry->GetPlayerStateForEntity(PlayerId), PlayerState);
    TestEqual(TEXT("typed player id resolves controller"), Registry->GetPlayerControllerForEntity(PlayerId), Controller);
    TestEqual(TEXT("reverse lookup recovers typed player entity id"), Registry->FindEntityIdForObject(PlayerState), PlayerId);

    Registry->UnregisterPlayerEntityIdentity(PlayerId);
    TestNull(TEXT("unregistered typed player id clears player state"), Registry->GetPlayerStateForEntity(PlayerId));
    TestFalse(TEXT("unregistered reverse lookup returns invalid id"), Registry->FindEntityIdForObject(PlayerState).IsValid());

    UMythicAcquaintanceComponent *Acquaintance = PlayerState->GetAcquaintanceComponent();
    UMythicDossierComponent *Dossier = PlayerState->GetDossierComponent();
    if (!TestTrue(TEXT("acquaintance and dossier components exist"), Acquaintance != nullptr && Dossier != nullptr)) {
        return false;
    }

    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!Living || !Living->IsSystemActive()) return false;
    const auto Faction = MythicTestIdentity::CivicFaction(*Living);
    const auto RoleTag = MythicTestIdentity::GuardRole();
    const auto Entity = MythicTestIdentity::SpawnNpc(*Living, RoleTag, Faction);
    const auto Other = MythicTestIdentity::SpawnNpc(*Living, RoleTag, Faction);
    FMythicFactionData FactionData;
    if (!TestTrue(TEXT("two guards of a registered faction exist without actors"),
        Entity.IsSet() && Other.IsSet() && Living->GetFactionDatabase()->GetFaction(Faction, FactionData))) return false;
    const auto& Manager = World->GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
    const auto NpcId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
    const auto OtherId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Other).GetEntityId();
    const auto FactionTag = FactionData.FactionTag;
    TestTrue(TEXT("each guard has its own identity"), NpcId.IsValid() && OtherId.IsValid() && NpcId != OtherId);
    TestTrue(TEXT("the identity finds its guard"), MythicCurrency::ResolveNpc(*World, NpcId).GetEntity() == Entity);
    TestTrue(TEXT("trade interaction grants warmth"),
        Acquaintance->ServerRecordInteraction(NpcId, FactionTag, EMythicNpcInteraction::Traded) > 0.0f);
    Acquaintance->ServerRecordInteraction(NpcId, FactionTag, EMythicNpcInteraction::Saved);
    Dossier->ServerObserveNpc(NpcId, FText::FromString(TEXT("Alder Guard")), FactionTag, RoleTag);
    TestTrue(TEXT("warmth increased above Stranger"), Acquaintance->GetWarmthTierForEntity(NpcId) != EMythicWarmthTier::Stranger);
    TestTrue(TEXT("a guard with the same role and faction is still a stranger"),
        Acquaintance->GetWarmthTierForEntity(OtherId) == EMythicWarmthTier::Stranger);

    FMythicNpcRelation Rel;
    TestTrue(TEXT("acquaintance relation lookup by typed entity id succeeds"), Acquaintance->GetRelation(NpcId, Rel));
    TestEqual(TEXT("relation stores typed entity id"), Rel.EntityId, NpcId);

    FMythicNpcDossier DossierRow;
    TestTrue(TEXT("dossier lookup by typed entity id succeeds"), Dossier->GetDossier(NpcId, DossierRow));
    TestEqual(TEXT("dossier stores typed entity id"), DossierRow.EntityId, NpcId);
    TestEqual(TEXT("dossier display name preserved"), DossierRow.DisplayName.ToString(), FString(TEXT("Alder Guard")));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicOneGridHierarchyTest,
    "Mythic.Currency.OneGridHierarchy",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicOneGridHierarchyTest::RunTest(const FString &Parameters) {
    const UMythicWorldSimulationSettings *WorldSimSettings = GetDefault<UMythicWorldSimulationSettings>();
    const UMythicLootSettings *LootSettings = GetDefault<UMythicLootSettings>();
    if (!TestTrue(TEXT("settings objects available"), WorldSimSettings != nullptr && LootSettings != nullptr)) {
        return false;
    }

    const UMythicTerritoryGridSettings *TerritorySettings = WorldSimSettings->TerritorySettings.LoadSynchronous();
    if (!TestNotNull(TEXT("authored DA_TerritoryGridSettings loaded"), TerritorySettings)) {
        return false;
    }

    const float BaseCellSizeCm = TerritorySettings->CellWorldSize;
    TestEqual(TEXT("territory base cell size is 1000 cm"), BaseCellSizeCm, 1000.0f);

    UMythicTerritoryGrid *Grid = NewObject<UMythicTerritoryGrid>(GetTransientPackage());
    TestEqual(TEXT("uninitialized territory grid carries no duplicate fallback cell size"), Grid->GetCellSize(), 0.0f);
    Grid->Initialize(TerritorySettings);
    TestEqual(TEXT("initialized territory grid uses loaded settings cell size"), Grid->GetCellSize(), BaseCellSizeCm);

    int32 Multiplier = 0;
    TestTrue(TEXT("regional pressure fallback cell size is a whole multiple of territory cell"),
             FMythicGridHierarchy::IsWholeMultiple(WorldSimSettings->RegionalPressure.FallbackCellSizeCm, BaseCellSizeCm, &Multiplier));
    TestTrue(TEXT("pressure multiplier is positive"), Multiplier >= 1);

    TestTrue(TEXT("harvest replication grid size is a whole multiple of territory cell"),
             FMythicGridHierarchy::IsWholeMultiple(LootSettings->ReplicationGridSizeCentimeters, BaseCellSizeCm, &Multiplier));
    TestTrue(TEXT("harvest multiplier is positive"), Multiplier >= 1);

    FConfigFile InstancedActorsConfig;
    const FString InstancedActorsIniPath = FPaths::ProjectConfigDir() / TEXT("DefaultInstancedActors.ini");
    InstancedActorsConfig.Read(InstancedActorsIniPath);
    FString InstancedGridSizeStr;
    TestTrue(TEXT("DefaultInstancedActors.ini defines GridSize"),
             InstancedActorsConfig.GetString(TEXT("/Script/InstancedActors.InstancedActorsProjectSettings"), TEXT("GridSize"), InstancedGridSizeStr));
    const float InstancedGridSizeCm = FCString::Atof(*InstancedGridSizeStr);
    TestTrue(TEXT("InstancedActors GridSize is a whole multiple of territory cell"),
             FMythicGridHierarchy::IsWholeMultiple(InstancedGridSizeCm, BaseCellSizeCm, &Multiplier));
    TestTrue(TEXT("InstancedActors multiplier is positive"), Multiplier >= 1);

    TestFalse(TEXT("12800 cm is rejected against 1000 cm base"), FMythicGridHierarchy::IsWholeMultiple(12800.0f, 1000.0f));
    TestFalse(TEXT("25600 cm is rejected against 1000 cm base"), FMythicGridHierarchy::IsWholeMultiple(25600.0f, 1000.0f));
    TestFalse(TEXT("smaller cell size than base is rejected"), FMythicGridHierarchy::IsWholeMultiple(500.0f, 1000.0f));
    TestFalse(TEXT("zero cell size is rejected"), FMythicGridHierarchy::IsWholeMultiple(0.0f, 1000.0f));

    TestEqual(TEXT("positive cell coarsening bins correctly"), FMythicGridHierarchy::CoarsenCell(FMythicCellCoord(23, 19), 20),
              FMythicCellCoord(1, 0));
    TestEqual(TEXT("negative cell coarsening floor-divides"), FMythicGridHierarchy::CoarsenCell(FMythicCellCoord(-1, -21), 20),
              FMythicCellCoord(-1, -2));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicOneFactionAnswerTest,
    "Mythic.Currency.OneFactionAnswer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicOneFactionAnswerTest::RunTest(const FString &Parameters) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    if (!TestNotNull(TEXT("standalone game instance created"), Game.Get())) {
        return false;
    }
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };

    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("standalone authority world starts"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());

    UMythicLivingWorldSubsystem *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!TestTrue(TEXT("the Living World is active"), Living && Living->IsSystemActive())) return false;

    const auto Faction = MythicTestIdentity::CivicFaction(*Living);
    if (!TestTrue(TEXT("a civic faction is registered"), Faction.IsValid())) return false;
    const auto Guard = MythicTestIdentity::SpawnNpc(*Living, MythicTestIdentity::GuardRole(), Faction);
    const auto Ally = MythicTestIdentity::SpawnNpc(*Living, MythicTestIdentity::CivilianRole(), Faction);
    if (!TestTrue(TEXT("two NPCs share a faction"), Guard.IsSet() && Ally.IsSet())) return false;
    const auto& Manager = World->GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
    const auto GuardId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Guard).GetEntityId();
    const auto AllyId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Ally).GetEntityId();
    TestEqual(TEXT("the guard's identity yields its faction"), MythicCurrency::ResolveNpcFaction(*World, GuardId), Faction);
    TestEqual(TEXT("the civilian's identity yields the same faction"), MythicCurrency::ResolveNpcFaction(*World, AllyId), Faction);
    TestFalse(TEXT("a guard considers the civilian an ally"),
        UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(World, GuardId, AllyId));

    return true;
}

#endif
