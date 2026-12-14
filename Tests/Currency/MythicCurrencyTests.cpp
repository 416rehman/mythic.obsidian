#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicAIController.h"
#include "AI/NPCs/MythicNPCAIController.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "Itemization/MythicLootSettings.h"
#include "Itemization/Vendor/MythicVendor.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicDeveloperSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/Chronicle/MythicDossierComponent.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSettings.h"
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

    FActorSpawnParameters SpawnParams;
    SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AMythicNPCCharacter *NpcA = World->SpawnActor<AMythicNPCCharacter>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
    AMythicNPCCharacter *NpcB = World->SpawnActor<AMythicNPCCharacter>(FVector(300.0f, 0.0f, 0.0f), FRotator::ZeroRotator, SpawnParams);
    if (!TestTrue(TEXT("two NPC embodiments spawned"), NpcA != nullptr && NpcB != nullptr)) {
        return false;
    }

    const FMythicEntityId NpcId =
        FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    NpcA->BindDesignerIdentity(NpcId);
    NpcB->BindDesignerIdentity(NpcId);

    TestEqual(TEXT("NpcA resolves typed entity id"), MythicCurrency::ResolveEntityId(NpcA), NpcId);
    TestEqual(TEXT("NpcB resolves same typed entity id"), MythicCurrency::ResolveEntityId(NpcB), NpcId);

    const FGameplayTag FactionTag = FGameplayTag::RequestGameplayTag(TEXT("Faction.AzrianRepublic"), false);
    const FGameplayTag RoleTag = FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Guard"), false);
    const float WarmthAfterTrade = Acquaintance->ServerRecordInteractionForActor(NpcA, FactionTag, EMythicNpcInteraction::Traded);
    TestTrue(TEXT("trade interaction grants warmth"), WarmthAfterTrade > 0.0f);
    Acquaintance->ServerRecordInteraction(NpcId, FactionTag, EMythicNpcInteraction::Saved);
    Dossier->ServerObserveNpc(NpcId, FText::FromString(TEXT("Alder Guard")), FactionTag, RoleTag);

    const EMythicWarmthTier TierBeforeRename = Acquaintance->GetWarmthTierForActor(NpcA);
    const float WarmthBeforeRename = Acquaintance->GetCurrentWarmth(NpcId);
    TestTrue(TEXT("warmth increased above Stranger"), TierBeforeRename != EMythicWarmthTier::Stranger);

    NpcA->Rename(TEXT("CurrencyTestRenamedNpcA"));
    TestEqual(TEXT("renaming actor keeps typed entity id"), MythicCurrency::ResolveEntityId(NpcA), NpcId);
    TestEqual(TEXT("renaming actor preserves warmth tier"), Acquaintance->GetWarmthTierForActor(NpcA), TierBeforeRename);

    TestEqual(TEXT("re-embodied NpcB preserves warmth tier"), Acquaintance->GetWarmthTierForActor(NpcB), TierBeforeRename);
    TestEqual(TEXT("re-embodied entity keeps exact warmth"), Acquaintance->GetCurrentWarmth(MythicCurrency::ResolveEntityId(NpcB)),
              WarmthBeforeRename, 0.01f);

    FMythicNpcRelation Rel;
    TestTrue(TEXT("acquaintance relation lookup by typed entity id succeeds"), Acquaintance->GetRelation(NpcId, Rel));
    TestEqual(TEXT("relation stores typed entity id"), Rel.EntityId, NpcId);

    FMythicNpcDossier DossierRow;
    TestTrue(TEXT("dossier lookup by typed entity id succeeds"), Dossier->GetDossier(NpcId, DossierRow));
    TestEqual(TEXT("dossier stores typed entity id"), DossierRow.EntityId, NpcId);
    TestEqual(TEXT("dossier display name preserved"), DossierRow.DisplayName.ToString(), FString(TEXT("Alder Guard")));

    AMythicVendor *Vendor = World->SpawnActor<AMythicVendor>(FVector(600.0f, 0.0f, 0.0f), FRotator::ZeroRotator, SpawnParams);
    if (!TestNotNull(TEXT("vendor actor spawned"), Vendor)) {
        return false;
    }
    const FMythicEntityId VendorId = MythicCurrency::ResolveEntityId(Vendor);
    TestTrue(TEXT("vendor resolves typed entity id without FName hashing"), VendorId.IsValid());
    const float VendorWarmth = Acquaintance->ServerRecordInteractionForActor(Vendor, FactionTag, EMythicNpcInteraction::QuestHelped);
    TestTrue(TEXT("vendor interaction recorded by entity id"), VendorWarmth > 0.0f);
    Vendor->Rename(TEXT("CurrencyTestRenamedVendor"));
    TestEqual(TEXT("renaming vendor preserves typed entity id"), MythicCurrency::ResolveEntityId(Vendor), VendorId);
    TestEqual(TEXT("renaming vendor preserves warmth tier"), Acquaintance->GetWarmthTierForActor(Vendor), EMythicWarmthTier::Acquaintance);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicOneGridHierarchyTest,
    "Mythic.Currency.OneGridHierarchy",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicOneGridHierarchyTest::RunTest(const FString &Parameters) {
    const UMythicDeveloperSettings *DevSettings = GetDefault<UMythicDeveloperSettings>();
    const UMythicLootSettings *LootSettings = GetDefault<UMythicLootSettings>();
    if (!TestTrue(TEXT("settings objects available"), DevSettings != nullptr && LootSettings != nullptr)) {
        return false;
    }

    const UMythicLivingWorldSettings *LWSettings = DevSettings->LivingWorldSettings.LoadSynchronous();
    const UMythicTerritoryGridSettings *TerritorySettings =
        LWSettings ? LWSettings->TerritorySettings.LoadSynchronous() : nullptr;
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
             FMythicGridHierarchy::IsWholeMultiple(DevSettings->RegionalPressure.FallbackCellSizeCm, BaseCellSizeCm, &Multiplier));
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

class FMythicOneFactionAnswerTest : public FAutomationTestBase {
public:
    FMythicOneFactionAnswerTest(const FString &InName, const bool bInComplexTask)
        : FAutomationTestBase(InName, bInComplexTask) {}

    virtual EAutomationTestFlags GetTestFlags() const override {
        return EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter;
    }
    virtual uint32 GetRequiredDeviceNum() const override { return 1; }
    virtual FString GetBeautifiedTestName() const override { return TEXT("Mythic.Currency.OneFactionAnswer"); }
    virtual void GetTests(TArray<FString> &OutBeautifiedNames, TArray<FString> &OutTestCommands) const override {
        OutBeautifiedNames.Add(TEXT("Mythic.Currency.OneFactionAnswer"));
        OutTestCommands.Add(FString());
    }
    virtual bool RunTest(const FString &Parameters) override;
};

namespace {
FMythicOneFactionAnswerTest GMythicOneFactionAnswerTestInstance(TEXT("FMythicOneFactionAnswerTest"), false);
}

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
    UMythicActionEventSubsystem *Actions = World->GetSubsystem<UMythicActionEventSubsystem>();
    const UMythicFactionDatabase *FactionDB = Living ? Living->GetFactionDatabase() : nullptr;
    if (!TestTrue(TEXT("LivingWorld, FactionDB, and ActionEventSubsystem are active"),
                  Living != nullptr && Living->IsSystemActive() && FactionDB != nullptr && Actions != nullptr)) {
        return false;
    }

    FMythicFactionId FactionA;
    FactionA.Index = 0;
    FMythicFactionId FactionB;
    FactionB.Index = 1;
    FMythicFactionData DataA;
    FMythicFactionData DataB;
    if (!TestTrue(TEXT("at least two factions exist in FactionDB"),
                  FactionDB->GetFaction(FactionA, DataA) && FactionDB->GetFaction(FactionB, DataB))) {
        return false;
    }

    FActorSpawnParameters SpawnParams;
    SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AMythicNPCCharacter *Npc = World->SpawnActor<AMythicNPCCharacter>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
    AMythicNPCCharacter *Ally = World->SpawnActor<AMythicNPCCharacter>(FVector(250.0f, 0.0f, 0.0f), FRotator::ZeroRotator, SpawnParams);
    AMythicAIController *AI = World->SpawnActor<AMythicNPCAIController>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
    AMythicVendor *Vendor = World->SpawnActor<AMythicVendor>(FVector(500.0f, 0.0f, 0.0f), FRotator::ZeroRotator, SpawnParams);
    if (!TestTrue(TEXT("actors spawned"), Npc != nullptr && Ally != nullptr && AI != nullptr && Vendor != nullptr)) {
        return false;
    }

    UMythicCognitiveBrainComponent *NpcBrain = Npc->FindComponentByClass<UMythicCognitiveBrainComponent>();
    UMythicCognitiveBrainComponent *AllyBrain = Ally->FindComponentByClass<UMythicCognitiveBrainComponent>();
    if (!TestTrue(TEXT("cognitive brains exist on NPCs"), NpcBrain != nullptr && AllyBrain != nullptr)) {
        return false;
    }

    // Initialize live cognition on FactionB while leaving authored NPCData.Faction empty/different so all callers agree on FactionB.
    FMythicPersonalityFragment Personality;
    NpcBrain->InitializeBrain(FactionB, FMythicCellCoord(0, 0), Personality, FMassEntityHandle());
    AllyBrain->InitializeBrain(FactionB, FMythicCellCoord(0, 0), Personality, FMassEntityHandle());
    AI->Possess(Npc);

    TestEqual(TEXT("shared resolver resolves live NPC faction"), MythicCurrency::ResolveActorFaction(Npc, FactionDB), FactionB);
    TestEqual(TEXT("ActionEventSubsystem agrees with shared resolver"), Actions->ResolveActorFaction(Npc), FactionB);
    TestEqual(TEXT("controller unwrap resolves identical faction"), MythicCurrency::ResolveActorFaction(AI, FactionDB), FactionB);
    TestEqual(TEXT("faction tag matches live faction tag"), MythicCurrency::ResolveActorFactionTag(Npc, FactionDB), DataB.FactionTag);
    TestTrue(TEXT("AI attitude agrees on same-faction ally"), AI->GetTeamAttitudeTowards(*Ally) == ETeamAttitude::Friendly);

    Vendor->VendorFactionTag = DataA.FactionTag;
    Vendor->VendorFaction = FactionA;
    TestEqual(TEXT("vendor resolves to FactionA via shared resolver"), MythicCurrency::ResolveActorFaction(Vendor, FactionDB), FactionA);
    TestEqual(TEXT("vendor action subsystem agrees on FactionA"), Actions->ResolveActorFaction(Vendor), FactionA);
    TestEqual(TEXT("vendor faction tag resolves identically"), MythicCurrency::ResolveActorFactionTag(Vendor, FactionDB), DataA.FactionTag);

    return true;
}

#endif
