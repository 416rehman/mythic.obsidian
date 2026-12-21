#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"
#include "Settings/MythicPopulationSettings.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AbilitySystemComponent.h"
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassEntitySubsystem.h"
#include "MassSimulationSubsystem.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCognitiveBatchTest, "Mythic.LivingWorld.Cognition.MassBatch",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

struct FMythicCognitiveBatchFixture {
    static bool CheckDecisions(FAutomationTestBase &Test, UWorld *World);
};

bool FMythicCognitiveBatchFixture::CheckDecisions(FAutomationTestBase &Test, UWorld *World) {
    if (!Test.TestTrue(TEXT("standalone authority starts"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto *Batch = World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Test.TestTrue(TEXT("the world has its decision owners"), Living && Living->IsSystemActive() && Mass && Batch && Clock)) {
        return false;
    }
    const auto &Decision = UMythicDecisionSettings::Get();
    const auto &Rules = Decision.Utility;
    const auto &Memory = UMythicKnowledgeSettings::Get().BeliefMemory;
    const auto Faction = MythicTestIdentity::CivicFaction(*Living);
    auto* People = Living->GetPersistentNPCRegistry();
    auto& Manager = Mass->GetMutableEntityManager();
    const int32 Budget = UMythicPopulationSettings::Get().MindsPerPlayer;
    if (!Test.TestTrue(TEXT("The authority has a population and decision budget"),
        People && Faction.IsValid() && Budget > 0 && Rules.MinParallelDecisions > 0 && Rules.IntentionSeconds > 0)) return false;
    TArray<FMassEntityHandle> Guards;
    for (int32 Index = 0; Index <= Budget; ++Index) {
        const auto Entity = MythicTestIdentity::SpawnThinkingGuard(*Living, Faction);
        if (!Test.TestTrue(TEXT("A scheduled guard joins the population"), Entity.IsSet())) return false;
        auto& Psyche = Manager.GetFragmentDataChecked<FMythicPsychodynamicFragment>(Entity);
        Psyche.Pressure[static_cast<int32>(EMythicPressureChannel::Threat)] = Decision.Behavior.DespairThreshold + Rules.FearThreshold;
        Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Entity).Phase = EMythicSchedulePhase::Work;
        Guards.Add(Entity);
    }
    const auto Mind = [&](FMassEntityHandle Entity) -> FMythicSocialFragment& {
        return Manager.GetFragmentDataChecked<FMythicSocialFragment>(Entity);
    };
    const auto Recall = [&](FMassEntityHandle Entity) {
        return People->FindMemory(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId());
    };
    const auto First = Guards[0];
    FMythicWorldEvent Attack;
    Attack.Cell = Manager.GetFragmentDataChecked<FMythicScheduleFragment>(First).HomeCell;
    Attack.EventTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Attack.CategoryFlags = EMythicEventCategory::Combat | EMythicEventCategory::Crime;
    Attack.PrimaryFaction = Faction;
    if (!Test.TestTrue(TEXT("an attack enters the real World Record"), Living->SubmitWorldEvent(Attack))) {
        return false;
    }
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living->SaveLivingWorld(Writer);
    if (!Test.TestFalse(TEXT("the open frame publishes before the decision"), Writer.IsError())) {
        return false;
    }
    const uint32 Record = Living->GetCausalFabric()->GetTotalEventCount();
    Clock->SetPaused(true);
    const auto Alert = [&] {
        for (const auto Entity : Guards) Mind(Entity).NextDecision = Clock->GetWorldTime();
    };
    const auto CountDue = [&] {
        int32 Due = 0;
        for (const auto Entity : Guards) Due += Mind(Entity).NextDecision <= Clock->GetWorldTime();
        return Due;
    };
    Alert();
    Batch->RunDue(0.f);
    Test.TestEqual(TEXT("A paused authority keeps every alarm pending"), CountDue(), Guards.Num());
    Clock->SetPaused(false);
    Batch->RunDue(0.f);
    Test.TestEqual(TEXT("A full batch leaves the extra alarm pending"), CountDue(), 1);
    Batch->RunDue(0.f);
    Test.TestEqual(TEXT("The second pass serves the remaining guard"), CountDue(), 0);
    for (const auto Entity : Guards) {
        const auto* Diary = Recall(Entity);
        if (!Test.TestTrue(TEXT("Every Mass guard chose an intention and read the committed attack"),
            Mind(Entity).Intention.IsActive(Clock->GetWorldTime()) && Diary && Diary->LastObservedRecord == Record)) return false;
    }
    Test.TestEqual(TEXT("Decisions require no GAS hosts"), Living->NumActiveHusks(), 0);
    Test.TestEqual(TEXT("Decisions require no NPC pawns"), MythicTestIdentity::CountNpcPawns(*World), 0);
    const auto Confidence = [&] {
        const auto* Diary = Recall(First);
        if (!Diary) return 0.f;
        const auto* Evidence = Diary->Beliefs.FindByPredicate([Record](const auto& Belief) {
            return Belief.SourceEventId == Record;
        });
        return Evidence ? Evidence->Confidence : 0.f;
    };
    const float Initial = Confidence();
    if (!Test.TestTrue(TEXT("The first guard remembers the attack"), Initial > 0.f)) return false;
    const FMythicStrikeTarget Target(First, Manager.GetFragmentDataChecked<FMythicIdentityFragment>(First).GetEntityId());
    MythicMassCombat::FEventTarget Current;
    if (!Test.TestTrue(TEXT("Abilities see the guard's fear directly on Mass"),
        Living->MassCombat().Describe(Manager, Target, Current)
        && Current.Tags.HasTagExact(TAG_LIVINGWORLD_EMOTION_FEAR) && !Living->FindHusk(First))) return false;
    auto* Host = MythicTestIdentity::BorrowForEffect(*Living, First);
    if (!Test.TestNotNull(TEXT("A live effect can attach to a thinking guard"), Host)) return false;
    auto* ASC = Host->GetAbilitySystemComponent();
    Test.TestEqual(TEXT("The new host reflects existing fear"), ASC->GetTagCount(TAG_LIVINGWORLD_EMOTION_FEAR), 1);
    const double Start = Clock->GetWorldTime();
    for (int32 Step = 1; Step <= 2; ++Step) {
        const double Elapsed = Step * Decision.Cognition.CognitiveThinkIntervalMin;
        Clock->Restore(Start + Elapsed);
        Alert();
        Batch->RunDue(0.f);
        Batch->RunDue(0.f);
        const float Expected = UMythicCognitiveBrainSubsystem::DecayBeliefConfidence(Initial, Memory.BeliefConfidenceDecayRate, Elapsed);
        Test.TestEqual(TEXT("repeated alarms cannot refresh old evidence"), Confidence(), Expected, UE_KINDA_SMALL_NUMBER);
    }
    Test.TestEqual(TEXT("repeated threat does not stack fear tags"), ASC->GetTagCount(TAG_LIVINGWORLD_EMOTION_FEAR), 1);
    ASC->AddLooseGameplayTag(TAG_LIVINGWORLD_EMOTION_FEAR);
    auto& Pressure = Manager.GetFragmentDataChecked<FMythicPsychodynamicFragment>(First);
    Pressure.Pressure[static_cast<int32>(EMythicPressureChannel::Threat)] = 0.f;
    Mind(First).NextDecision = Clock->GetWorldTime();
    Batch->RunDue(0.f);
    Test.TestEqual(TEXT("calming down preserves independently granted fear"), ASC->GetTagCount(TAG_LIVINGWORLD_EMOTION_FEAR), 1);
    ASC->RemoveLooseGameplayTag(TAG_LIVINGWORLD_EMOTION_FEAR);
    Test.TestEqual(TEXT("the decision has withdrawn its fear contribution"), ASC->GetTagCount(TAG_LIVINGWORLD_EMOTION_FEAR), 0);
    if (!Test.TestTrue(TEXT("Passive gear allows the comparison actor to return"),
        MythicTestIdentity::ReleaseEffectHost(*Living, First))) return false;
    Test.TestFalse(TEXT("Equipment left no active talent behind"),
        ASC->GetActivatableAbilities().ContainsByPredicate([](const FGameplayAbilitySpec &Spec) { return Spec.IsActive(); }));
    Test.TestTrue(TEXT("Returning the actor keeps the guard's memory"), Confidence() > 0.f);
    Test.TestTrue(TEXT("Returning the actor keeps the guard's intention"), Mind(First).Intention.IsActive(Clock->GetWorldTime()));
    Test.TestTrue(TEXT("Calming down removes fear from Mass"),
        Living->MassCombat().Describe(Manager, Target, Current) && !Current.Tags.HasTagExact(TAG_LIVINGWORLD_EMOTION_FEAR));
    Manager.Defer().PushCommand<FMassCommandRemoveElements<FMythicHydratedTag, FMythicPsychodynamicFragment,
        FMythicPersonalityFragment, FMythicSocialFragment>>(First);
    Manager.FlushCommands();
    Guards.RemoveAtSwap(0);
    Test.TestTrue(TEXT("A demoted guard keeps its evidence without a scheduled decision"),
        !Manager.DoesEntityHaveElement<FMythicSocialFragment>(First) && Confidence() > 0.f);

    const int32 Limit = Memory.MaxFabricQueriesPerThink;
    for (int32 Index = 0; Index <= Limit; ++Index) {
        if (!Test.TestTrue(TEXT("the record accepts the alarm burst"), Living->SubmitWorldEvent(Attack))) {
            return false;
        }
    }
    TArray<uint8> BurstBytes;
    FMemoryWriter BurstWriter(BurstBytes);
    Living->SaveLivingWorld(BurstWriter);
    if (!Test.TestFalse(TEXT("the burst commits before the next alarm"), BurstWriter.IsError())) {
        return false;
    }
    Alert();
    Batch->RunDue(0.f);
    const uint32 Through = Record + Limit;
    const auto AllThrough = [&](uint32 Expected) {
        for (const auto Guard : Guards) {
            const auto* Diary = Recall(Guard);
            if (!Diary || Diary->LastObservedRecord != Expected) return false;
        }
        return true;
    };
    Test.TestTrue(TEXT("The cell cursor stops at the work budget"), AllThrough(Through));
    Alert();
    Batch->RunDue(0.f);
    Test.TestTrue(TEXT("The next alarm resumes from the last examined row"), AllThrough(Through + 1));
    Test.TestTrue(TEXT("A guard remembers evidence beyond the first pass"), Guards.ContainsByPredicate([&](auto Guard) {
        const auto* Diary = Recall(Guard);
        return Diary && Diary->Beliefs.ContainsByPredicate([&](const auto& Belief) { return Belief.SourceEventId == Through + 1; });
    }));

    Clock->Restore(Start);
    Batch->RunDue(0.f);
    Test.TestTrue(TEXT("rewind discards memories from the future and leaves their evidence unread"),
        AllThrough(Record) && !Guards.ContainsByPredicate([&](auto Guard) {
            return Recall(Guard)->Beliefs.ContainsByPredicate([&](const auto& Belief) {
                return Belief.FormationTime > Start || Belief.LastDecayTime > Start || Belief.SourceEventId > Record;
            });
        }));

    int32 Repeats = 0;
    if (FParse::Value(FCommandLine::Get(), TEXT("MythicDecisionBatches="), Repeats) && Repeats > 0) {
        Clock->Restore(Attack.WorldTime);
        Alert();
        Batch->RunDue(0.f);
        Alert();
        Batch->RunDue(0.f);
        TArray<double> Samples;
        Samples.Reserve(Repeats);
        for (int32 Index = 0; Index < Repeats; ++Index) {
            Alert();
            const double Begin = FPlatformTime::Seconds();
            Batch->RunDue(0.f);
            Samples.Add((FPlatformTime::Seconds() - Begin) * 1.e6);
        }
        Samples.Sort();
        Test.AddInfo(FString::Printf(TEXT("Decision: %d warm batches of %d NPCs, median %.2f us, p95 %.2f us"),
            Repeats, Budget, Samples[Repeats / 2], Samples[FMath::FloorToInt((Repeats - 1) * .95)]));
    }
    const auto &Values = UMythicValuesSettings::Get();
    if (Values.NourishmentDecayPerSecond <= 0.f || !Values.bSurvivalNeedsEnabled || Rules.TradeScale <= 0.f) return false;
    const auto Entity = Guards[0];
    const auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    const auto &Birth = Manager.GetFragmentDataChecked<FMythicConditionFragment>(Entity).Values;
    Clock->Restore(Birth.WrittenAt + Values.NourishmentCapacity / Values.NourishmentDecayPerSecond + Decision.Cognition.CognitiveThinkIntervalMin);
    float Hunger, Thirst;
    if (!Test.TestTrue(TEXT("a bodiless guard has consumed its initial food"),
        Living->ReadNpcNeeds(Entity, Identity.GetEntityId(), Hunger, Thirst) && Hunger == 1.f)) return false;
    auto &Guard = Manager.GetFragmentDataChecked<FMythicPsychodynamicFragment>(Entity);
    Guard.Pressure[static_cast<int32>(EMythicPressureChannel::Threat)] = 0.f;
    FMythicWorldEvent Famine;
    Famine.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_FAMINE;
    Famine.CategoryFlags = EMythicEventCategory::Diplomacy;
    const auto &Policies = GetDefault<UMythicWorldRecordSettings>()->GetRules();
    const auto *Policy = Policies->Find(Famine.EventTag);
    if (!Test.TestNotNull(TEXT("World Record defines the famine policy"), Policy)) return false;
    Famine.PrimaryFaction = Faction;
    Famine.Cell = Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Entity).HomeCell;
    if (!Living->SubmitWorldEvent(Famine)) return false;
    TArray<uint8> Snapshot;
    FMemoryWriter Save(Snapshot);
    Living->SaveLivingWorld(Save);
    if (Save.IsError()) return false;
    const auto Evidence = Living->GetCausalFabric()->GetTotalEventCount();
    for (int32 Pass = 0; Pass < 2 && !AllThrough(Evidence); ++Pass) {
        Alert();
        Batch->RunDue(0.f);
    }
    Test.TestEqual(TEXT("An empty food reserve reaches the safe-trade utility"),
        Batch->LastScore(Entity, EMythicDesireType::Trade), Rules.TradeScale, UE_KINDA_SMALL_NUMBER);
    const auto* Diary = Recall(Entity);
    Test.TestTrue(TEXT("Only a committed famine becomes evidence"), Diary && Diary->Beliefs.ContainsByPredicate(
        [&](const auto &Belief) {
            return Belief.EventTag == TAG_LIVINGWORLD_EVENT_FACTION_FAMINE && Belief.SourceEventId == Evidence
                && FMath::IsNearlyEqual(Belief.Confidence, FMath::Clamp(Policy->Significance, Rules.MinConfidence, 1.f));
        }));
    return true;
}

bool FMythicCognitiveBatchTest::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicNpcPossessionTests::FWaitForCatalog(*this, [](FAutomationTestBase &Test, UGameInstance &Game) {
        Test.TestTrue(TEXT("The decisions run with the shipped equipment"),
            FMythicCognitiveBatchFixture::CheckDecisions(Test, Game.GetWorld()));
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicUnifiedDecisionSchedulerTest, "Mythic.LivingWorld.Cognition.UnifiedScheduler",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicUnifiedDecisionSchedulerTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };

    UWorld *World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    if (AWorldSettings *Settings = World->GetWorldSettings()) {
        Settings->NotifyBeginPlay();
    }

    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Simulation = World->GetSubsystem<UMassSimulationSubsystem>();
    auto* Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!TestTrue(TEXT("The server runs Mass in an active world"), World->HasBegunPlay() && !World->IsPaused()
        && Living && Clock && Mass && Simulation && Simulation->IsSimulationStarted() && !Simulation->IsSimulationPaused())) return false;
    const auto Faction = MythicTestIdentity::CivicFaction(*Living);
    const auto Ready = MythicTestIdentity::SpawnThinkingGuard(*Living, Faction);
    const auto Later = MythicTestIdentity::SpawnThinkingGuard(*Living, Faction);
    if (!Ready.IsSet() || !Later.IsSet()) return false;
    auto& Manager = Mass->GetMutableEntityManager();
    const double Now = Clock->GetWorldTime();
    const auto* Settings = GetDefault<UMythicClockSettings>();
    const double Future = Now + UMythicDecisionSettings::Get().Cognition.CognitiveThinkIntervalMax;
    Manager.GetFragmentDataChecked<FMythicSocialFragment>(Ready).NextDecision = Now;
    Manager.GetFragmentDataChecked<FMythicSocialFragment>(Later).NextDecision = Future;
    ++GFrameCounter;
    World->Tick(LEVELTICK_All, Settings->SimulationInterval());
    const auto* Active = Manager.GetFragmentDataPtr<FMythicSocialFragment>(Ready);
    const auto* Pending = Manager.GetFragmentDataPtr<FMythicSocialFragment>(Later);
    TestTrue(TEXT("PrePhysics scores and reschedules the due mind"),
        Active && Active->ThinkInterval > 0.f && Active->NextDecision > Now && Active->Intention.IsActive(Now));
    TestTrue(TEXT("The later mind keeps its deadline"), Pending && Pending->NextDecision == Future
        && !Pending->Intention.IsActive(Now));
    TestEqual(TEXT("No NPC pawns are scheduled"), MythicTestIdentity::CountNpcPawns(*World), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCellRecordCursorTest, "Mythic.WorldRecord.CellCursor",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCellRecordCursorTest::RunTest(const FString &Parameters) {
    const auto &RecordSettings = UMythicWorldRecordSettings::Get();
    const auto &Memory = UMythicKnowledgeSettings::Get().BeliefMemory;
    if (!TestTrue(TEXT("shipped history supports capped reads"), Memory.MaxFabricQueriesPerThink > 0
            && RecordSettings.FabricCapacity > Memory.MaxFabricQueriesPerThink)) {
        return false;
    }
    auto *Record = NewObject<UMythicCausalFabric>();
    Record->Initialize(RecordSettings.FabricCapacity);
    FMythicCellRecordRead Reads[2];
    Reads[1].Cell.X = Reads[0].Cell.X + 1;
    FMythicWorldEvent Attack;
    Attack.EventTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Attack.CategoryFlags = EMythicEventCategory::Combat;
    const int32 Limit = Memory.MaxFabricQueriesPerThink;
    const uint32 Capacity = RecordSettings.FabricCapacity;
    const uint32 Total = Capacity + Limit + 1;
    const double Interval = GetDefault<UMythicClockSettings>()->SimulationInterval();
    Record->BeginSimulationTick(Interval);
    for (uint32 Index = 0; Index < Total; ++Index) {
        Attack.Cell = Reads[Index % UE_ARRAY_COUNT(Reads)].Cell;
        Record->Submit(Attack);
    }
    Record->CommitWrites();
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Record->Serialize(Writer);
    if (!TestFalse(TEXT("the shipped retention window saves"), Writer.IsError())) {
        return false;
    }
    const auto Read = [&] {
        Record->ReadCellsSince(MakeArrayView(Reads), 0., Interval, Limit);
    };
    uint32 Delivered = 0;
    for (int32 Pass = 0; Pass <= RecordSettings.FabricCapacity / Limit + 1; ++Pass) {
        Read();
        bool bFinished = true;
        for (const auto &Cell : Reads) {
            if (!TestTrue(TEXT("each cell obeys its budget and reports expired rows only once"),
                Cell.Events.Num() <= Limit && Cell.LostToRetention == (Pass ? 0 : Total - Capacity))) {
                return false;
            }
            uint32 Previous = 0;
            for (const auto &Event : Cell.Events) {
                if (Event.Cell != Cell.Cell || Event.EventId <= Previous || Event.EventId <= Total - Capacity) {
                    AddError(TEXT("a cell crossed a page or retention boundary out of order"));
                    return false;
                }
                ++Delivered;
                Previous = Event.EventId;
            }
            bFinished &= Cell.LastEventId == Total;
        }
        if (bFinished) {
            break;
        }
    }
    TestEqual(TEXT("every retained row appeared once"), Delivered, Capacity);
    const uint64 PreviousEpoch = Reads[0].Epoch;
    FMemoryReader Reader(Bytes);
    Record->Serialize(Reader);
    Read();
    TestTrue(TEXT("an in-place restore with the same newest ID starts fresh cursors"), !Reader.IsError()
        && Reads[0].Epoch != PreviousEpoch && Reads[0].Epoch == Reads[1].Epoch
        && !Reads[0].Events.IsEmpty() && !Reads[1].Events.IsEmpty());
    return true;
}

#endif
