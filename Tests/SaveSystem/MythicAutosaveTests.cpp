#include "Misc/AutomationTest.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNPCManager.h"
#include "AI/Party/PartySubsystem.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Player/MythicSessionPartySubsystem.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Subsystem/SaveSystem/MythicWorldSaveSubsystem.h"
#include "UObject/UObjectHash.h"
#include "World/Camping/MythicCampsiteSubsystem.h"
#include "World/Death/MythicCemeterySubsystem.h"
#include "World/Death/MythicCorpseHazardSubsystem.h"
#include "World/Digging/MythicDiggingSubsystem.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/EnvironmentController/MythicWeatherViewSubsystem.h"
#include "World/Feedback/MythicCamaraderieAttachSubsystem.h"
#include "World/Feedback/MythicRegionTrackerAttachSubsystem.h"
#include "World/GameDirector/MythicPacingDirectorSubsystem.h"
#include "World/Harvesting/MythicHarvestClaimMembershipSubsystem.h"
#include "World/Harvesting/MythicHarvestRewardOutboxSubsystem.h"
#include "World/LivingWorld/Acquaintance/MythicAvengerSubsystem.h"
#include "World/LivingWorld/Bounty/MythicBountySubsystem.h"
#include "World/LivingWorld/Chronicle/MythicWorldChronicleSubsystem.h"
#include "World/LivingWorld/Crime/MythicCrimeConsequenceSubsystem.h"
#include "World/LivingWorld/Crime/MythicFactionLawSubsystem.h"
#include "World/LivingWorld/EmergentQuests/MythicApexHuntSubsystem.h"
#include "World/LivingWorld/EmergentQuests/MythicEmergentQuestSubsystem.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicWorldStateSubsystem.h"
#include "World/LivingWorld/Pressure/MythicRegionalPressureSubsystem.h"
#include "World/LivingWorld/Threats/MythicPublicThreatSubsystem.h"
#include "World/LivingWorld/Vendetta/MythicVendettaSubsystem.h"
#include "World/POI/MythicPOIDiscoverySubsystem.h"
#include "World/Trading/MythicTradeLedgerSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GameModes/GameState/MythicGameState.h"
#include "GameMapsSettings.h"
#include "Kismet/GameplayStatics.h"
#include "Settings/MythicDirectorSettings.h"
#include "Settings/MythicPersistenceSettings.h"
#include "Settings/MythicSessionSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Subsystem/SaveSystem/MythicSaveGame.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Tests/SaveSystem/MythicSlotFrameFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"

namespace {
bool CheckWorldOwners(FAutomationTestBase &Test, UWorld &World, bool bExpected) {
    bool bOK = true;
    auto Check = [&](const UWorldSubsystem *Owner, const TCHAR *Label, bool bWantPresent = true) {
        const bool bShouldExist = bExpected && bWantPresent;
        bOK &= Test.TestEqual(Label, Owner != nullptr, bShouldExist);
        if (Owner) bOK &= Test.TestTrue(TEXT("the caller owns this subsystem"), Owner->GetWorld() == &World);
    };
    Check(World.GetSubsystem<UMythicLivingWorldSubsystem>(), TEXT("simulation"));
    Check(World.GetSubsystem<UMythicWorldChronicleSubsystem>(), TEXT("Chronicle"));
    Check(World.GetSubsystem<UMythicCemeterySubsystem>(), TEXT("cemeteries"));
    Check(World.GetSubsystem<UMythicPOIDiscoverySubsystem>(), TEXT("landmarks"));
    Check(World.GetSubsystem<UMythicEnvironmentSubsystem>(), TEXT("environment commands"));
    Check(World.GetSubsystem<UMythicDiggingSubsystem>(), TEXT("digging"));
    Check(World.GetSubsystem<UMythicLootManagerSubsystem>(), TEXT("loot"));
    Check(World.GetSubsystem<UMythicNPCManager>(), TEXT("NPC manager"));
    Check(World.GetSubsystem<UMythicWorldSaveSubsystem>(), TEXT("streaming and startup"));
    Check(World.GetSubsystem<UMythicWorldStateSubsystem>(), TEXT("world flags"));
    Check(World.GetSubsystem<UMythicActionEventSubsystem>(), TEXT("witness reviews"));
    Check(World.GetSubsystem<UMythicEncounterDirector>(), TEXT("encounter director"));
    Check(World.GetSubsystem<UMythicPartySubsystem>(), TEXT("companion parties"));
    Check(World.GetSubsystem<UMythicCognitiveBrainSubsystem>(), TEXT("cognitive decisions"));
    Check(World.GetSubsystem<UMythicCamaraderieAttachSubsystem>(), TEXT("camaraderie attachment"));
    Check(World.GetSubsystem<UMythicRegionTrackerAttachSubsystem>(), TEXT("region tracker attachment"));
    Check(World.GetSubsystem<UMythicVendettaSubsystem>(), TEXT("vendetta pursuit"));
    Check(World.GetSubsystem<UMythicApexHuntSubsystem>(), TEXT("apex hunts"));
    Check(World.GetSubsystem<UMythicEmergentQuestSubsystem>(), TEXT("emergent quests"));
    Check(World.GetSubsystem<UMythicRegionalPressureSubsystem>(), TEXT("regional pressure"));
    Check(World.GetSubsystem<UMythicCampsiteSubsystem>(), TEXT("campsites"));
    Check(World.GetSubsystem<UMythicCrimeConsequenceSubsystem>(), TEXT("crime consequences"));
    Check(World.GetSubsystem<UMythicFactionLawSubsystem>(), TEXT("faction law"));
    Check(World.GetSubsystem<UMythicPublicThreatSubsystem>(), TEXT("public threats"));
    Check(World.GetSubsystem<UMythicPacingDirectorSubsystem>(), TEXT("pacing director"));
    Check(World.GetSubsystem<UMythicCorpseHazardSubsystem>(), TEXT("corpse hazards"));
    Check(World.GetSubsystem<UMythicSessionPartySubsystem>(), TEXT("session party"));
    Check(World.GetSubsystem<UMythicHarvestClaimMembershipSubsystem>(), TEXT("harvest claim membership"));
    Check(World.GetSubsystem<UMythicHarvestRewardOutboxSubsystem>(), TEXT("harvest reward outbox"));

    const auto &Director = UMythicDirectorSettings::Get();
    const auto &WorldSim = UMythicWorldSimulationSettings::Get();
    Check(World.GetSubsystem<UMythicAvengerSubsystem>(), TEXT("avengers"), Director.bEnableAvengers);
    Check(World.GetSubsystem<UMythicBountySubsystem>(), TEXT("bounty hunters"), Director.bEnableBountyHunters);
    Check(World.GetSubsystem<UMythicTradeLedgerSubsystem>(), TEXT("trade ledger"), WorldSim.bEnableTrading);

    if (!bExpected) {
        TArray<UClass *> AuthorityClasses;
        GetDerivedClasses(UMythicAuthorityWorldSubsystem::StaticClass(), AuthorityClasses, true);
        for (UClass *Class : AuthorityClasses) {
            if (!Class || Class->HasAnyClassFlags(CLASS_Abstract)) {
                continue;
            }
            const bool bAbsent = World.GetSubsystemBase(Class) == nullptr;
            if (!Test.TestTrue(*FString::Printf(TEXT("no authority subsystem (%s)"), *Class->GetName()), bAbsent)) {
                bOK = false;
            }
        }
    }
    return bOK;
}

class FAuthorityCheckpointRun final : public IAutomationLatentCommand {
public:
    explicit FAuthorityCheckpointRun(FAutomationTestBase *InTest, bool bInTravel = false)
        : Test(InTest), bTravel(bInTravel) {}

    virtual bool Update() override {
        if (!Game.IsValid()) return Open();
        if (FPlatformTime::Seconds() >= Deadline) {
            Test->AddError(TEXT("The authority checkpoint did not settle"));
            return Close();
        }
        if (Phase == EPhase::WaitingForDeadline) {
            // Older simulation work must finish before the Clock can release the checkpoint.
            World->Tick(LEVELTICK_All, 0.f);
            const float Remaining = Saves->GetAutosaveTimeRemaining();
            if (Remaining == 0.f) return false;
            Test->TestEqual(TEXT("one write covers every missed deadline"), Saves->GetInFlightSaveCount(), 1);
            Test->TestEqual(TEXT("the next deadline starts at dispatch"), Remaining, static_cast<float>(Interval));
            Phase = EPhase::Writing;
            return false;
        }
        if (Saves->GetInFlightSaveCount() || Saves->GetPendingWorldLoadCount()) return false;

        if (Phase == EPhase::Writing) {
            const auto *Index = FMythicSlotFrameFixture::Read(FMythicSlotFrameFixture::Index(Route, Number));
            if (!Test->TestTrue(TEXT("one logical index for each completed write"),
                                Index && Index->CheckpointNumber == Number && Index->SaveSlotName == Route)) return Close();
            if (bTravel) {
                SavedTime = Clock->GetWorldTime();
                if (!Travel()) return Close();
                Saves->BeginAuthorityWorld(*World, Route);
                Phase = EPhase::Restart;
                return false;
            }
            if (Number < Writes) {
                Test->TestEqual(TEXT("only a second publication covers a transfer in both indexes"),
                                Saves->GetCoveredDeliverySequence(*World) != 0, Number > 1);
                ++Number;
                Clock->Restore(Clock->GetWorldTime() + Interval);
                if (Number == Writes) {
                    // Manual save and immediate restore must not race a seal or generation publication.
                    SavedTime = Clock->GetWorldTime();
                    auto Previous = MakeShared<TArray<uint8>>();
                    if (!Test->TestTrue(TEXT("the earlier generation is durable"), UGameplayStatics::LoadDataFromSlot(
                        *Previous, FMythicSlotFrameFixture::Generation(Route, Number - 1), 0))) return Close();
                    Saves->SaveWorld(Route);
                    Test->TestTrue(TEXT("a delayed seal cannot consume this write"),
                                   FMythicSlotFrameFixture::RejectPreviousSeal(*Saves, Route, Previous));
                    // The capture already owns the first value. Change it so installation must notify listeners.
                    auto *State = World->GetGameState<AMythicGameState>();
                    State->AuthorityRestoreSessionRules(MakeArrayView(&Rule, 1));
                    SessionWatch = State->OnSessionRuleChangedNative.AddLambda([this](FGameplayTag Changed, float, float) {
                        if (Changed != Rule.Rule) return;
                        bObservedRestore = true;
                        Test->TestEqual(TEXT("callbacks cannot capture a partly installed world"), Saves->GetPendingWorldLoadCount(), 1);
                        Test->TestEqual(TEXT("prior authority indexes cannot release a receipt during replacement"),
                                        Saves->GetCoveredDeliverySequence(*World), uint64(0));
                    });
                    Saves->LoadWorld(Route);
                    Test->TestTrue(TEXT("restore suspends the deadline"), Saves->GetAutosaveTimeRemaining() < 0.f);
                } else {
                    Phase = EPhase::WaitingForDeadline;
                }
                return false;
            }
            if (UGameplayStatics::DoesSaveGameExist(FMythicSlotFrameFixture::Generation(Route, 1), 0)) return false;
            Test->TestEqual(TEXT("only the oldest checkpoint aged out"), Index->OldestCheckpoint, uint64(2));
            for (uint64 Retained = Index->OldestCheckpoint; Retained <= Number; ++Retained) {
                const auto *Payload = FMythicSlotFrameFixture::Read(FMythicSlotFrameFixture::Generation(Route, Retained));
                Test->TestTrue(TEXT("each retained payload carries the deployment, generation and LivingWorld"),
                               Payload && Payload->CheckpointNumber == Retained && Payload->SaveSlotName == Route
                               && !Payload->WorldData.LivingWorldBlob.IsEmpty());
            }
            VerifyRestored();
            Saves->EndAuthorityWorld(*World);
            Clock->Restore(SavedTime + Interval);
            World->Tick(LEVELTICK_All, 0.f);
            Test->TestEqual(TEXT("travel cancelled the departing deadline"), Saves->GetInFlightSaveCount(), 0);
            // Interrupt the next index write. The last complete index and its payload must win even if the
            // deployment slot itself is now truncated.
            const FString Interrupted = FMythicSlotFrameFixture::Index(Route, Number + 1);
            TArray<uint8> IndexBytes;
            if (!Test->TestTrue(TEXT("read the previous index"),
                                UGameplayStatics::LoadDataFromSlot(IndexBytes, Interrupted, 0) && !IndexBytes.IsEmpty())) return Close();
            IndexBytes.Pop(EAllowShrinking::No);
            if (!Test->TestTrue(TEXT("interrupt the next index write"),
                                UGameplayStatics::SaveDataToSlot(IndexBytes, Interrupted, 0))) return Close();
            Saves->BeginAuthorityWorld(*World, Route);
            Phase = EPhase::Restart;
            return false;
        }
        VerifyRestored();
        return Close();
    }

private:
    enum class EPhase : uint8 { WaitingForDeadline, Writing, Restart };
    EPhase Phase = EPhase::WaitingForDeadline;
    FAutomationTestBase *Test;
    const bool bTravel;
    TStrongObjectPtr<UGameInstance> Game;
    UWorld *World = nullptr;
    UMythicSaveGameSubsystem *Saves = nullptr;
    UMythicClockSubsystem *Clock = nullptr;
    FString Route;
    uint64 Number = 1;
    uint64 Writes = 0;
    double SavedTime = 0.0;
    double Interval = 0.0;
    double Deadline = 0.0;

    FMythicSessionRuleValue Rule;
    FDelegateHandle SessionWatch;
    bool bObservedRestore = false;

    bool InitializePlayWorld() {
        if (!Test->TestTrue(TEXT("standalone authority starts"), World && World->SetGameMode(FURL()))) return false;
        World->InitializeActorsForPlay(FURL());
        if (!World->GetGameState<AMythicGameState>()) {
            auto *State = World->SpawnActor<AMythicGameState>();
            if (!Test->TestNotNull(TEXT("the authority has its Harvest coordinator"), State)) return false;
            World->SetGameState(State);
        }
        Clock = World->GetSubsystem<UMythicClockSubsystem>();
        Saves = Game->GetSubsystem<UMythicSaveGameSubsystem>();
        auto *Harvest = World->GetSubsystem<UMythicHarvestWorldSubsystem>();
        if (!Test->TestTrue(TEXT("Clock, Harvest and Persistence are installed"), Clock && Saves && Harvest)) return false;
        Harvest->OnWorldBeginPlay(*World);
        return true;
    }

    bool ReplaceWorld(UPackage *Package) {
        auto *Next = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, Package, true, ERHIFeatureLevel::Num, nullptr, true);
        if (!Test->TestNotNull(TEXT("destination world"), Next)) return false;
        auto *Previous = World;
        Previous->BeginTearingDown();
        if (Previous->HasBegunPlay()) Previous->EndPlay(EEndPlayReason::LevelTransition);
        Previous->DestroyWorld(false, Next);
        Previous->GetPackage()->SetDirtyFlag(false);
        Game->GetWorldContext()->SetCurrentWorld(Next);
        Next->SetGameInstance(Game.Get());
        World = Next;
        Next->InitWorld();
        Test->TestNull(TEXT("retired world detached its simulation"), Previous->GetSubsystem<UMythicLivingWorldSubsystem>());
        return true;
    }

    bool Travel() {
#if WITH_EDITOR
        if (!CheckWorldOwners(*Test, *World, true)) return false;
        const TWeakObjectPtr<UMythicLivingWorldSubsystem> Old = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        const FSoftObjectPath Menu(UGameMapsSettings::GetGameDefaultMap(EDefaultMapRequestType::Client));
        if (!Test->TestFalse(TEXT("the shell is authored"), Menu.IsNull())) return false;
        const FString Name = UWorld::ConvertToPIEPackageName(Menu.GetLongPackageName(), World->GetUniqueID());
        if (!Test->TestNull(TEXT("the temporary shell does not shadow an open map"), FindPackage(nullptr, *Name))) return false;
        auto *Shell = CreatePackage(*Name);
        Shell->SetPackageFlags(PKG_PlayInEditor);
        if (!ReplaceWorld(Shell) || !CheckWorldOwners(*Test, *World, false)) return false;
        Test->TestFalse(TEXT("travel stopped the outgoing worker"), Old.IsValid() && Old->IsSystemActive());
        Test->TestTrue(TEXT("no campaign deadline in the menu"), Saves->GetAutosaveTimeRemaining() < 0.f);
        Test->TestNull(TEXT("no sky state in the menu"), World->GetSubsystem<UMythicWeatherViewSubsystem>());
        Test->TestNull(TEXT("no harvest world owner in the menu"), World->GetSubsystem<UMythicHarvestWorldSubsystem>());
        if (!ReplaceWorld(nullptr) || !InitializePlayWorld()) return false;
        Test->TestTrue(TEXT("a new simulation is created"), Old.Get() != World->GetSubsystem<UMythicLivingWorldSubsystem>());
        Test->TestTrue(TEXT("no time survives before the slot opens"), Clock->GetWorldTime() < SavedTime);
        return true;
#else
        return false;
#endif
    }

    bool Open() {
        const auto &Settings = UMythicPersistenceSettings::Get();
        Interval = Settings.AutosaveIntervalSeconds;
        if (!Test->TestTrue(TEXT("shipped Persistence has an active cadence and valid retention"),
                            Interval > 0.0 && Settings.AutosaveHistoryCount >= 1)) return true;
        Writes = uint64(Settings.AutosaveHistoryCount) + 2;
        Game.Reset(NewObject<UGameInstance>(GEngine));
        Game->InitializeStandalone();
        World = Game->GetWorld();
        if (!InitializePlayWorld()) return Close();

        const auto *Choice = GetDefault<UMythicSessionSettings>()->Rules.Rules.FindByPredicate(
            [](const auto &Row) { return Row.Id.IsValid() && Row.bPersistsWithWorld && Row.MinValue < Row.MaxValue; });
        if (!Test->TestNotNull(TEXT("one authored rule can change across checkpoints"), Choice)) return Close();
        Rule.Rule = Choice->Id;
        Rule.Value = Choice->MinValue;
        World->GetGameState<AMythicGameState>()->AuthorityRestoreSessionRules(MakeArrayView(&Rule, 1));
        Rule.Value = Choice->MaxValue;

        Route = FGuid::NewGuid().ToString(EGuidFormats::Digits);
        Deadline = FPlatformTime::Seconds() + 30.0;
        Saves->BeginAuthorityWorld(*World, Route);
        Clock->Restore(Clock->GetWorldTime() + Interval * static_cast<double>(Writes), true);
        World->Tick(LEVELTICK_All, 0.f);
        Test->TestEqual(TEXT("a paused skip writes nothing"), Saves->GetInFlightSaveCount(), 0);
        Clock->SetPaused(false);
        return false;
    }

    void VerifyRestored() const {
        if (bTravel) {
            const auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
            Test->TestTrue(TEXT("restored world owns its running worker"), Living && Living->IsSystemActive());
            Test->TestTrue(TEXT("a new play world rebuilt its owners"), CheckWorldOwners(*Test, *World, true));
        } else {
            Test->TestTrue(TEXT("a real session rule changed while restoring"), bObservedRestore);
        }
        Test->TestEqual(TEXT("a restore only verified one index"), Saves->GetCoveredDeliverySequence(*World), uint64(0));
        Test->TestEqual(TEXT("the world restores the latest saved Clock"), Clock->GetWorldTime(), SavedTime);
        Test->TestEqual(TEXT("the restored Clock receives a fresh deadline"), Saves->GetAutosaveTimeRemaining(),
                        static_cast<float>(Interval));
    }

    bool Close() {
        if (World && SessionWatch.IsValid()) {
            if (auto *State = World->GetGameState<AMythicGameState>()) State->OnSessionRuleChangedNative.Remove(SessionWatch);
        }
        if (Saves && World) Saves->EndAuthorityWorld(*World);
        if (!Route.IsEmpty()) {
            UGameplayStatics::DeleteGameInSlot(Route, 0);
            for (uint64 Generation = 0; Generation <= Number; ++Generation) {
                const auto Path = FMythicSlotFrameFixture::Generation(Route, Generation);
                if (UGameplayStatics::DoesSaveGameExist(Path, 0)) UGameplayStatics::DeleteGameInSlot(Path, 0);
            }
        }
        if (World) DestroyOwnedAbilityTestWorld(Game.Get());
        return true;
    }
};
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNoWorldStateOnClient, "Mythic.Scope.NoWorldStateOnClient",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicNoWorldStateOnClient::RunTest(const FString &Parameters) {
    UWorld::InitializationValues Setup;
    Setup.CreatePhysicsScene(false).ShouldSimulatePhysics(false).EnableTraceCollision(false).CreateNavigation(false).CreateAISystem(false);
    TArray<UWorld *> Worlds;
    for (ENetMode Role : {NM_ListenServer, NM_Client, NM_DedicatedServer}) {
        auto *World = UWorld::CreateWorld(EWorldType::PIE, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Setup, true);
        if (!TestNotNull(TEXT("play world"), World)) break;
        Worlds.Add(World);
        World->SetPlayInEditorInitialNetMode(Role);
        World->InitWorld(Setup);
        TestEqual(TEXT("role at creation"), World->GetNetMode(), Role);
        CheckWorldOwners(*this, *World, Role != NM_Client);
        TestNotNull(TEXT("weather can arrive before the presenter"), World->GetSubsystem<UMythicWeatherViewSubsystem>());
    }
    for (auto *World : Worlds) World->DestroyWorld(false);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldTravelResets, "Mythic.Scope.TravelResets",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicWorldTravelResets::RunTest(const FString &Parameters) {
    ADD_LATENT_AUTOMATION_COMMAND(FAuthorityCheckpointRun(this, true));
    return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCaptureBudgetTest, "Mythic.Persistence.GatherBudget",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicCaptureBudgetTest::RunTest(const FString &) {
    FMythicCaptureBudget Budget;
    const double Limit = UMythicPersistenceSettings::Get().GatherBudgetMs;
    if (!TestTrue(TEXT("the shipped budget is positive"), Limit > 0.)) return false;
    const uint64 Frame = GFrameCounter;
    TestTrue(TEXT("a fresh frame can capture"), Budget.CanStart(Frame, Frame, Limit));
    Budget.Charge(Frame, Limit);
    TestFalse(TEXT("a full frame retains new requests"), Budget.CanStart(Frame, Frame, Limit));
    Budget.Charge(Frame + 1, Limit);
    TestTrue(TEXT("the oldest request cannot starve"), Budget.CanStart(Frame + 1, Frame, Limit));
    Budget.Started(Frame + 1);
    TestFalse(TEXT("another drain cannot replay the allowance"), Budget.CanStart(Frame + 1, Frame, Limit));
    TestTrue(TEXT("the next frame restores the allowance"), Budget.CanStart(Frame + 2, Frame + 2, Limit));
    TestFalse(TEXT("zero budget defers the current frame"), Budget.CanStart(Frame + 2, Frame + 2, 0.));
    TestTrue(TEXT("zero budget still advances older requests"), Budget.CanStart(Frame + 2, Frame + 1, 0.));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldSlotRouting, "Mythic.Persistence.AuthorityWorldRouting",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicWorldSlotRouting::RunTest(const FString &) {
    const FSoftObjectPath PlayMap(UGameMapsSettings::GetGameDefaultMap(EDefaultMapRequestType::Server));
    const FSoftObjectPath Menu(UGameMapsSettings::GetGameDefaultMap(EDefaultMapRequestType::Client));
    const FName Map = PlayMap.GetLongPackageFName();
    const auto Resolve = &UMythicSaveGameSubsystem::ResolveWorldSlot;
    FString Slot;
    if (!TestTrue(TEXT("the solo campaign has a slot"), Resolve(NM_Standalone, Map, TEXT(""), Slot))) return false;
    const FString Solo = Slot;
    TestTrue(TEXT("hosting the campaign retains its world"), Resolve(NM_ListenServer, Map, TEXT(""), Slot) && Slot == Solo);
    TestFalse(TEXT("the menu cannot open a campaign"), Resolve(NM_Standalone, Menu.GetLongPackageFName(), TEXT(""), Slot));
    TestFalse(TEXT("a deployment cannot borrow the local campaign"), Resolve(NM_DedicatedServer, Map, TEXT(""), Slot));
    const FString Deployment = FGuid::NewGuid().ToString();
    const FString Options = FString(TEXT("-MythicWorldSlot=")) + Deployment;
    TestTrue(TEXT("an explicit deployment wins"), Resolve(NM_DedicatedServer, Map, *Options, Slot) && Slot == Deployment);
    TestFalse(TEXT("the client cannot choose a slot"), Resolve(NM_Client, Map, *Options, Slot));
    TestTrue(TEXT("failed resolution clears the route"), Slot.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAuthorityAutosave, "Mythic.Persistence.AuthorityAutosave",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicAuthorityAutosave::RunTest(const FString &Parameters) {
    ADD_LATENT_AUTOMATION_COMMAND(FAuthorityCheckpointRun(this));
    return true;
}
#endif
