#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Misc/AutomationTest.h"
#include "Settings/MythicPopulationSettings.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AbilitySystemComponent.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "GameFramework/WorldSettings.h"
#include "MassEntitySubsystem.h"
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
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCognitiveBatchTest, "Mythic.LivingWorld.Cognition.MassBatch",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCognitiveBatchTest::RunTest(const FString &Parameters) {
    auto *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("standalone authority starts"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    auto *Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto *Batch = World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!TestTrue(TEXT("the world has its decision owners"), Living && Living->IsSystemActive() && Mass && Batch && Clock)) {
        return false;
    }
    const auto &Decision = UMythicDecisionSettings::Get();
    const auto &Rules = Decision.Utility;
    const auto &Memory = UMythicKnowledgeSettings::Get().BeliefMemory;
    FMythicFactionId Faction;
    FMythicFactionData Data;
    auto *Factions = Living->GetFactionDatabase();
    Factions->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &Row) {
        if (!Faction.IsValid() && Row.bHasCivilianPopulation) {
            Faction = Id;
        }
    });
    auto *People = Living->GetPersistentNPCRegistry();
    UClass *BodyClass = MythicPedFactory::GetKinds().LoadRoleBody();
    if (!TestTrue(TEXT("the shipped decision weights and human population are available"),
        Rules.MinParallelDecisions > 0 && Rules.IntentionSeconds > 0 && UMythicPopulationSettings::Get().MindsPerPlayer > 0
        && People && BodyClass && Factions->GetFaction(Faction, Data))) {
        return false;
    }
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto *Body = World->SpawnActor<AMythicNPCCharacter>(BodyClass, FTransform::Identity, Spawn);
    if (!TestTrue(TEXT("an embodied NPC has GAS"), Body && Body->GetAbilitySystemComponent())) {
        return false;
    }
    if (!Body->HasActorBegunPlay()) {
        Body->DispatchBeginPlay();
    }
    auto *ASC = Body->GetAbilitySystemComponent();
    auto &Manager = Mass->GetMutableEntityManager();
    const UScriptStruct *Composition[] = {FMythicIdentityFragment::StaticStruct(), FMythicPersonalityFragment::StaticStruct(),
        FMythicConditionFragment::StaticStruct(), FMythicPsychodynamicFragment::StaticStruct(), FMythicScheduleFragment::StaticStruct()};
    const auto Archetype = Manager.CreateArchetype(MakeArrayView(Composition));
    TArray<UMythicCognitiveBrainComponent *> Brains;
    const int32 Budget = UMythicPopulationSettings::Get().MindsPerPlayer;
    for (int32 Index = 0; Index <= Budget; ++Index) {
        const auto Entity = Manager.CreateEntity(Archetype);
        auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        MythicTestIdentity::SetRole(Identity, MythicTestIdentity::GuardRole(), Faction);
        if (!MythicPedFactory::CreateGeneratedIdentity(*People,
            EMythicEntityIdentityProvenance::SettlementPopulation, Identity, true)) {
            return false;
        }
        auto &Personality = Manager.GetFragmentDataChecked<FMythicPersonalityFragment>(Entity);
        Personality = FMythicNPCGenerator::GeneratePersonality(Identity.GetNameSeed(), Data.Ideology, Living->GetRoleCatalog().Find(Identity.GetRoleTag()));
        auto &Psyche = Manager.GetFragmentDataChecked<FMythicPsychodynamicFragment>(Entity);
        Psyche.Pressure[static_cast<int32>(EMythicPressureChannel::Threat)] = Decision.Behavior.DespairThreshold + Rules.FearThreshold;
        Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Entity).Phase = EMythicSchedulePhase::Work;
        auto *Brain = Index == 0 ? Body->FindComponentByClass<UMythicCognitiveBrainComponent>()
                                 : NewObject<UMythicCognitiveBrainComponent>(World->GetWorldSettings());
        if (!TestNotNull(TEXT("the NPC has a decision component"), Brain)) {
            return false;
        }
        if (!Brain->IsRegistered()) {
            Brain->RegisterComponent();
        }
        if (!Brain->HasBegunPlay()) {
            Brain->RegisterAllComponentTickFunctions(true);
            Brain->BeginPlay();
        }
        Brain->InitializeBrain(Faction, Identity.Cell, Personality, Entity, Faction, Identity.GetRoleTag());
        Brain->StartThinking();
        Brains.Add(Brain);
    }
    TestEqual(TEXT("repeat activation leaves one registration per brain"), Batch->Slots.Num(), Brains.Num());
    FMythicWorldEvent Attack;
    Attack.EventTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Attack.CategoryFlags = EMythicEventCategory::Combat | EMythicEventCategory::Crime;
    Attack.PrimaryFaction = Faction;
    if (!TestTrue(TEXT("an attack enters the real World Record"), Living->SubmitWorldEvent(Attack))) {
        return false;
    }
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living->SaveLivingWorld(Writer);
    if (!TestFalse(TEXT("the open frame publishes before the decision"), Writer.IsError())) {
        return false;
    }
    const uint32 Record = Living->GetCausalFabric()->GetTotalEventCount();
    Clock->SetPaused(true);
    const auto Alert = [&] {
        for (auto *Brain : Brains) {
            Brain->OnSignificantEvent(Attack.EventTag, Attack.Cell);
        }
    };
    Alert();
    Batch->RunDue(0.f);
    TestTrue(TEXT("a paused authority keeps the alarm pending"), Brains[0]->GetLastDesires().IsEmpty());
    Clock->SetPaused(false);
    Batch->RunDue(0.f);
    TestTrue(TEXT("a full batch leaves its last alarm pending"), Brains.Last()->GetLastDesires().IsEmpty());
    Batch->RunDue(0.f);
    UMythicCognitiveBrainComponent *Witness = nullptr;
    for (auto *Brain : Brains) {
        if (!TestTrue(TEXT("the two passes score all Mass identities and publish work schedules"),
                Brain->GetLastDesires().Num() == DesireTypeCount && Brain->GetCurrentIntention().bValid
                && Brain->GetCachedSchedulePhase() == EMythicSchedulePhase::Work && Brain->LastObservedRecord == Record)) {
            return false;
        }
        if (Brain->GetBeliefs().ContainsByPredicate([Record](const FMythicBelief &Belief) { return Belief.SourceEventId == Record; })) {
            Witness = Brain;
        }
    }
    if (!TestNotNull(TEXT("the local attack reached a generated guard"), Witness)) {
        return false;
    }
    const auto Confidence = [&] {
        for (const auto &Belief : Witness->GetBeliefs()) {
            if (Belief.SourceEventId == Record) {
                return Belief.Confidence;
            }
        }
        return 0.f;
    };
    const float Initial = Confidence();
    const double Start = Clock->GetWorldTime();
    for (int32 Step = 1; Step <= 2; ++Step) {
        const double Elapsed = Step * Decision.Cognition.CognitiveThinkIntervalMin;
        Clock->Restore(Start + Elapsed);
        Alert();
        Batch->RunDue(0.f);
        Batch->RunDue(0.f);
        TestTrue(TEXT("repeated alarms cannot refresh old evidence"), FMath::IsNearlyEqual(Confidence(),
            UMythicCognitiveBrainComponent::DecayBeliefConfidence(Initial, Memory.BeliefConfidenceDecayRate, Elapsed)));
    }
    TestEqual(TEXT("repeated threat does not stack fear tags"), ASC->GetTagCount(TAG_LIVINGWORLD_EMOTION_FEAR), 1);
    ASC->AddLooseGameplayTag(TAG_LIVINGWORLD_EMOTION_FEAR);
    auto *First = Brains[0];
    auto &Pressure = Manager.GetFragmentDataChecked<FMythicPsychodynamicFragment>(First->GetSourceEntity());
    Pressure.Pressure[static_cast<int32>(EMythicPressureChannel::Threat)] = 0.f;
    First->OnSignificantEvent(Attack.EventTag, Attack.Cell);
    Batch->RunDue(0.f);
    TestEqual(TEXT("calming down preserves independently granted fear"), ASC->GetTagCount(TAG_LIVINGWORLD_EMOTION_FEAR), 1);
    ASC->RemoveLooseGameplayTag(TAG_LIVINGWORLD_EMOTION_FEAR);
    TestEqual(TEXT("the decision has withdrawn its fear contribution"), ASC->GetTagCount(TAG_LIVINGWORLD_EMOTION_FEAR), 0);
    First->OnSignificantEvent(Attack.EventTag, Attack.Cell);
    First->ResetForReuse();
    Brains.RemoveAtSwap(0);
    Alert();
    Batch->RunDue(0.f);
    TestTrue(TEXT("pool return cancels pending work and clears the old mind"),
        First->GetLastDesires().IsEmpty() && First->GetBeliefs().IsEmpty() && !First->GetCurrentIntention().bValid);
    TestEqual(TEXT("the swapped slot stays registered"), Batch->Slots.Num(), Budget);

    const int32 Limit = Memory.MaxFabricQueriesPerThink;
    for (int32 Index = 0; Index <= Limit; ++Index) {
        if (!TestTrue(TEXT("the record accepts the alarm burst"), Living->SubmitWorldEvent(Attack))) {
            return false;
        }
    }
    TArray<uint8> BurstBytes;
    FMemoryWriter BurstWriter(BurstBytes);
    Living->SaveLivingWorld(BurstWriter);
    if (!TestFalse(TEXT("the burst commits before the next alarm"), BurstWriter.IsError())) {
        return false;
    }
    Alert();
    Batch->RunDue(0.f);
    const uint32 Through = Record + Limit;
    TestTrue(TEXT("the cell cursor stops at the per-think cap"), !Brains.ContainsByPredicate([&](const auto *Brain) {
        return Brain->LastObservedRecord != Through;
    }));
    Alert();
    Batch->RunDue(0.f);
    TestTrue(TEXT("the next alarm resumes from the last examined row"), !Brains.ContainsByPredicate([&](const auto *Brain) {
        return Brain->LastObservedRecord != Through + 1;
    }));
    TestTrue(TEXT("a guard remembers the evidence that exceeded the budget"), Brains.ContainsByPredicate([&](const auto *Brain) {
        return Brain->GetBeliefs().ContainsByPredicate([&](const auto &Belief) { return Belief.SourceEventId == Through + 1; });
    }));

    Clock->Restore(Start);
    Batch->RunDue(0.f);
    TestTrue(TEXT("rewind discards memories from the future and leaves their evidence unread"),
        !Brains.ContainsByPredicate([&](const auto *Brain) {
            return Brain->LastObservedRecord != Record || Brain->GetBeliefs().ContainsByPredicate([&](const auto &Belief) {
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
        AddInfo(FString::Printf(TEXT("Decision: %d warm batches of %d NPCs, median %.2f us, p95 %.2f us"),
            Repeats, Budget, Samples[Repeats / 2], Samples[FMath::FloorToInt((Repeats - 1) * .95)]));
    }
    const auto &Values = UMythicValuesSettings::Get();
    if (Values.NourishmentDecayPerSecond <= 0.f || !Values.bSurvivalNeedsEnabled || Rules.TradeScale <= 0.f) return false;
    const auto Entity = Brains[0]->GetSourceEntity();
    const auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    const auto &Birth = Manager.GetFragmentDataChecked<FMythicConditionFragment>(Entity).Values;
    Clock->Restore(Birth.WrittenAt + Values.NourishmentCapacity / Values.NourishmentDecayPerSecond + Decision.Cognition.CognitiveThinkIntervalMin);
    float Hunger, Thirst;
    if (!TestTrue(TEXT("a bodiless guard has consumed its initial food"),
        Living->ReadNpcNeeds(Entity, Identity.GetEntityId(), Hunger, Thirst) && Hunger == 1.f)) return false;
    auto &Guard = Manager.GetFragmentDataChecked<FMythicPsychodynamicFragment>(Entity);
    Guard.Pressure[static_cast<int32>(EMythicPressureChannel::Threat)] = 0.f;
    FMythicWorldEvent Famine;
    Famine.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_FAMINE;
    Famine.CategoryFlags = EMythicEventCategory::Diplomacy;
    const auto &Policies = GetDefault<UMythicWorldRecordSettings>()->GetRules();
    const auto *Policy = Policies->Find(Famine.EventTag);
    if (!TestNotNull(TEXT("World Record defines the famine policy"), Policy)) return false;
    Famine.PrimaryFaction = Faction;
    Famine.Cell = Identity.Cell;
    if (!Living->SubmitWorldEvent(Famine)) return false;
    TArray<uint8> Snapshot;
    FMemoryWriter Save(Snapshot);
    Living->SaveLivingWorld(Save);
    if (Save.IsError()) return false;
    const auto Evidence = Living->GetCausalFabric()->GetTotalEventCount();
    for (int32 Pass = 0; Pass < 2 && Brains[0]->LastObservedRecord != Evidence; ++Pass) {
        for (auto *Brain : Brains) Brain->OnSignificantEvent(Famine.EventTag, Famine.Cell);
        Batch->RunDue(0.f);
    }
    const auto &Desires = Brains[0]->GetLastDesires();
    if (!TestEqual(TEXT("the same Mass decision batch runs"), Desires.Num(), DesireTypeCount)) return false;
    TestEqual(TEXT("an empty food reserve reaches the safe-trade utility"),
        Desires[static_cast<int32>(EMythicDesireType::Trade)].Utility, Rules.TradeScale, UE_KINDA_SMALL_NUMBER);
    TestTrue(TEXT("only a committed famine becomes evidence"), Brains[0]->GetBeliefs().ContainsByPredicate(
        [&](const auto &Belief) {
            return Belief.EventTag == TAG_LIVINGWORLD_EVENT_FACTION_FAMINE && Belief.SourceEventId == Evidence
                && FMath::IsNearlyEqual(Belief.Confidence, FMath::Clamp(Policy->Significance, Rules.MinConfidence, 1.f));
        }));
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
