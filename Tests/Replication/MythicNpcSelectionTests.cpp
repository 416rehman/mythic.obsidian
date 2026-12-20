#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Replication/MythicNpcReplication.h"

#if UE_REPLICATION_COMPILE_SERVER_CODE
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"

namespace {
bool SameVisits(const FMythicNpcSelection& A, const FMythicNpcSelection& B) {
    if (A.Previous != B.Previous || A.Sets.Num() != B.Sets.Num()) return false;
    for (int32 I = 0; I < A.Sets.Num(); ++I) {
        if (!A.Sets[I].IsSame(B.Sets[I])) return false;
    }
    return true;
}

bool CompareSelection(FAutomationTestBase& Test, FMassEntityManager& Manager, const FMassArchetypeHandle& Archetype) {
    int32 Count = 1000;
    int32 Rounds = 1;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Count);
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Rounds);
    if (Count < 1 || Count > MAX_int32 / 2 || Rounds < 1) return false;
    TArray<FMassEntityHandle> Entities;
    Manager.BatchCreateEntities(Archetype, Count, Entities);
    ON_SCOPE_EXIT { Manager.BatchDestroyEntities(Entities); };
    if (Entities.Num() != Count) return false;

    TArray<FMassEntityHandle> Rows, Current;
    FHashTable Seen;
    if (FMythicNpcSelection::IndexBytes(Seen)) return false;
    FMythicNpcSelection Native, Distinct;
    for (int32 Overlap : {0, Count / 2, Count}) {
        TArray<FMassEntityHandle> Raw = Entities;
        for (int32 I = 0; I < Overlap; ++I) Raw.Add(Entities[Count - I - 1]);
        for (int32 Pass = -1; Pass < Rounds; ++Pass) {
            const auto Time = [&](FMythicNpcSelection& Result, FHashTable* Index) {
                Rows = Raw;
                const double Start = FPlatformTime::Seconds();
                Result.Rebuild(Manager, Rows, {}, Index);
                return (FPlatformTime::Seconds() - Start) * 1000.;
            };
            const bool bEarly = Pass % 2 == 0;
            const double First = bEarly ? Time(Distinct, &Seen) : Time(Native, nullptr);
            const double Second = bEarly ? Time(Native, nullptr) : Time(Distinct, &Seen);
            if (!SameVisits(Native, Distinct) || Native.Previous != Raw || Native.Sets.Num() != 1) return false;
            Current.Reset();
            Native.Sets[0].ExportEntityHandles(Current);
            if (Current.Num() != Count) return false;
            const auto Bytes = FMythicNpcSelection::IndexBytes(Seen);
            if (Seen.GetIndexSize() < uint32(Raw.Num()) || Seen.GetHashSize() != Seen.GetIndexSize()
                || Bytes != SIZE_T(Seen.GetIndexSize()) * sizeof(uint32) * 2) return false;
            if (Pass >= 0 && Rounds > 1) {
                Test.AddInfo(FString::Printf(TEXT("NpcSelection entities=%d repeated=%d pass=%d native_ms=%.5f distinct_ms=%.5f index_bytes=%llu"),
                    Count, Overlap, Pass, bEarly ? Second : First, bEarly ? First : Second, Bytes));
            }
        }
    }
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcSelectionTest, "Mythic.Replication.NpcBubble.ChunkIdentity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcSelectionTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    auto* Mass = Game->GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass) return false;
    auto& Manager = Mass->GetMutableEntityManager();
    const UScriptStruct* Types[] = {FTransformFragment::StaticStruct()};
    const auto Archetype = Manager.CreateArchetype(MakeArrayView(Types));
    const auto Other = Manager.CreateEntity(Archetype);
    const auto A = Manager.CreateEntity(Archetype);
    const auto B = Manager.CreateEntity(Archetype);
    ON_SCOPE_EXIT { Manager.DestroyEntity(A); Manager.DestroyEntity(B); };

    const FMassClientHandle Client(0, 1);
    const TArray<FMassEntityHandle> Raw{A, B, A};
    auto Candidates = Raw;
    FMythicNpcSelection Selection;
    Selection.Rebuild(Manager, Candidates, Client);
    Manager.GetFragmentDataChecked<FTransformFragment>(A).GetMutableTransform().AddToTranslation(FVector::ForwardVector);
    TestTrue(TEXT("Motion preserves chunk membership"), Selection.CanRetain(Client, Raw));
    TestFalse(TEXT("A reconnect can reuse a slot but has its own history"), Selection.CanRetain(FMassClientHandle(0, 2), Raw));
    TestFalse(TEXT("Grid order changed"), Selection.Matches({B, A, A}));
    TestFalse(TEXT("The prior visible list changed"), Selection.Matches({A, B}));

    Manager.DestroyEntity(Other);
    TestFalse(TEXT("Compaction moved a selected entity even with identical inputs"), Selection.CanRetain(Client, Raw));
    Candidates = Raw;
    Selection.Rebuild(Manager, Candidates, Client);
    TestTrue(TEXT("The fresh positions are usable"), Selection.CanRetain(Client, Raw));
    TArray<FMassEntityHandle> Current;
    for (const auto& Set : Selection.Sets) Set.ExportEntityHandles(Current);
    TestTrue(TEXT("Each live entity occurs once"), Current.Num() == 2 && Current.Contains(A) && Current.Contains(B));
    Candidates = {Other, A, B};
    Selection.Rebuild(Manager, Candidates, Client);
    TestFalse(TEXT("A retired handle cannot carry over"), Selection.CanRetain(Client, {Other, A, B}));
    FHashTable Seen;
    FMythicNpcSelection Distinct;
    Candidates = {Other, A, B, Other, A};
    auto Check = Candidates;
    Selection.Rebuild(Manager, Check, Client);
    Distinct.Rebuild(Manager, Candidates, Client, &Seen);
    TestTrue(TEXT("Repeated retired handles cannot suppress a live visit or enable reuse"),
        SameVisits(Selection, Distinct) && !Distinct.CanRetain(Client, Distinct.Previous));
    Selection.Reset();
    TestFalse(TEXT("A discarded list cannot be shared"), Selection.Matches(Raw));
    return TestTrue(TEXT("Removing repeated identities early preserves every visit in order"),
        CompareSelection(*this, Manager, Archetype));
}
#endif
#endif
