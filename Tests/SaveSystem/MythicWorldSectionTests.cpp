#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicClockSettings.h"
#include "Subsystem/SaveSystem/World/MythicWorldSections.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace {
struct FSectionCheckpoint {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    UMythicLivingWorldSubsystem *Living = nullptr;
    UMythicClockSubsystem *Clock = nullptr;
    TArray<uint8> Bytes;

    ~FSectionCheckpoint() {
        if (Game->GetWorld()) DestroyOwnedAbilityTestWorld(Game.Get());
    }

    bool Capture(FAutomationTestBase &Test) {
        Game->InitializeStandalone();
        UWorld *World = Game->GetWorld();
        if (!Test.TestTrue(TEXT("an authority world starts"), World && World->SetGameMode(FURL()))) return false;
        World->InitializeActorsForPlay(FURL());
        Living = Game->GetSubsystem<UMythicLivingWorldSubsystem>();
        Clock = World->GetSubsystem<UMythicClockSubsystem>();
        if (!Test.TestTrue(TEXT("the shipped simulation and Clock are active"), Living && Living->IsSystemActive() && Clock)) return false;
        Clock->SetPaused(true);
        FMemoryWriter Writer(Bytes, true);
        Living->SaveLivingWorld(Writer);
        return Test.TestTrue(TEXT("all live sections save"), !Writer.IsError() && !Bytes.IsEmpty());
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLivingWorldOwnerDeclarations, "Mythic.Persistence.EveryOwnerDeclares.LivingWorld",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicLivingWorldOwnerDeclarations::RunTest(const FString &Parameters) {
    FSectionCheckpoint Checkpoint;
    if (!Checkpoint.Capture(*this)) return false;
    using FSections = FMythicWorldSections;
    FMemoryReader Reader(Checkpoint.Bytes, true);
    FMemoryWriter Edit(Checkpoint.Bytes, true);
    int32 Version = 0;
    Reader << Version;
    if (!TestEqual(TEXT("the authority emitted the current section contract"), Version, FSections::LivingWorldSaveVersion)) return false;

    // Corrupt each real frame in place, restoring its bytes before inspecting the next owner.
    FName Diagnostic;
    for (int32 Index = 0; Index < FSections::Count; ++Index) {
        const int64 Start = Reader.Tell();
        FSections::FSectionHeader Header;
        Header.Serialize(Reader);
        const int64 Payload = Reader.Tell();
        if (!TestTrue(TEXT("each registered owner emitted exactly one bounded frame"),
                      !Reader.IsError() && static_cast<int32>(Header.Id) == Index && Header.Bytes > 0
                      && Header.Bytes <= Reader.TotalSize() - Payload)) return false;
        FSections::FSectionHeader Invalid = Header;
        Invalid.Id = FSections::EId::Count;
        Edit.Seek(Start);
        Invalid.Serialize(Edit);
        TestFalse(TEXT("a foreign section is refused"), Checkpoint.Living->PreflightLoadLivingWorld(Checkpoint.Bytes, Diagnostic));
        Invalid.Id = Header.Id;
        Invalid.Bytes = MAX_int32;
        Edit.Seek(Start);
        Invalid.Serialize(Edit);
        TestFalse(TEXT("a section cannot span other owners"), Checkpoint.Living->PreflightLoadLivingWorld(Checkpoint.Bytes, Diagnostic));
        Edit.Seek(Start);
        Header.Serialize(Edit);
        int32 Schema = 0;
        Reader << Schema;
        int32 Unsupported = ~Schema;
        Edit << Unsupported;
        TestFalse(TEXT("a foreign owner schema is refused before installation"),
                  Checkpoint.Living->PreflightLoadLivingWorld(Checkpoint.Bytes, Diagnostic));
        Edit.Seek(Payload);
        Edit << Schema;
        if (Header.Id == FSections::EId::Clock) {
            const int64 Epoch = Reader.Tell();
            double SavedTime = 0;
            Reader << SavedTime;
            double InvalidTime = -GetDefault<UMythicClockSettings>()->SimulationInterval();
            Edit << InvalidTime;
            TestFalse(TEXT("valid framing cannot hide an invalid Clock epoch"),
                      Checkpoint.Living->PreflightLoadLivingWorld(Checkpoint.Bytes, Diagnostic));
            Edit.Seek(Epoch);
            Edit << SavedTime;
        }
        // Valid outer framing and a supported version must never conceal an unread byte inside any section.
        auto Extra = Checkpoint.Bytes;
        Extra.Insert(uint8(0), static_cast<int32>(Payload + Header.Bytes));
        FMemoryWriter Extend(Extra, true);
        Extend.Seek(Start);
        auto Larger = Header;
        ++Larger.Bytes;
        Larger.Serialize(Extend);
        TestFalse(TEXT("every owner consumes its exact payload"), Checkpoint.Living->PreflightLoadLivingWorld(Extra, Diagnostic));
        TestTrue(TEXT("rejected data leaves the worker active"), Checkpoint.Living->IsSystemActive());
        Reader.Seek(Payload + Header.Bytes);
    }
    TestTrue(TEXT("the final frame accounts for the entire world"), Reader.AtEnd() && !Reader.IsError() && !Edit.IsError());
    TestTrue(TEXT("the unchanged section list validates"), Checkpoint.Living->PreflightLoadLivingWorld(Checkpoint.Bytes, Diagnostic));
    Checkpoint.Bytes.Add(0);
    TestFalse(TEXT("trailing data is refused"), Checkpoint.Living->PreflightLoadLivingWorld(Checkpoint.Bytes, Diagnostic));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLivingWorldSectionRoundTrip, "Mythic.Persistence.RoundTrip.LivingWorldSections",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicLivingWorldSectionRoundTrip::RunTest(const FString &Parameters) {
    FSectionCheckpoint Checkpoint;
    if (!Checkpoint.Capture(*this)) return false;
    const double SavedTime = Checkpoint.Clock->GetWorldTime();
    const double LiveTime = SavedTime + GetDefault<UMythicClockSettings>()->SimulationInterval();
    Checkpoint.Clock->Restore(LiveTime, false);

    const uint8 Last = Checkpoint.Bytes.Pop(EAllowShrinking::No);
    FName Diagnostic;
    TestFalse(TEXT("a truncated final section cannot pass world preflight"),
              Checkpoint.Living->PreflightLoadLivingWorld(Checkpoint.Bytes, Diagnostic));
    AddExpectedError(TEXT("Living World load refused: InvalidLivingWorldSection"), EAutomationExpectedErrorFlags::Contains, 1);
    FMemoryReader Torn(Checkpoint.Bytes, true);
    Checkpoint.Living->LoadLivingWorld(Torn);
    TestTrue(TEXT("direct loads enforce the same preflight"), Torn.IsError());
    TestTrue(TEXT("a torn world leaves the authority running"), Checkpoint.Living->IsSystemActive());
    TestEqual(TEXT("a late error cannot rewind the live Clock"), Checkpoint.Clock->GetWorldTime(), LiveTime);
    TestFalse(TEXT("a late error cannot pause the live Clock"), Checkpoint.Clock->IsPaused());

    Checkpoint.Bytes.Add(Last);
    FMemoryReader Complete(Checkpoint.Bytes, true);
    const int64 Limit = Complete.GetMaxSerializeSize();
    Checkpoint.Living->LoadLivingWorld(Complete);
    TestFalse(TEXT("a valid section set installs"), Complete.IsError());
    TestEqual(TEXT("section reads restore the enclosing size limit"), Complete.GetMaxSerializeSize(), Limit);
    TestEqual(TEXT("preflight and live owners together consume the whole checkpoint"), Complete.Tell(), int64(Checkpoint.Bytes.Num()));
    TestEqual(TEXT("the complete checkpoint restores the saved epoch"), Checkpoint.Clock->GetWorldTime(), SavedTime);
    TestTrue(TEXT("the complete checkpoint restores pause"), Checkpoint.Clock->IsPaused());

    auto Prepared = Checkpoint.Living->PrepareLivingWorld(Checkpoint.Bytes, Diagnostic);
    if (!TestTrue(TEXT("the complete world stages before publication"), Prepared.IsValid())) return false;
    Checkpoint.Bytes.Reset();
    Checkpoint.Clock->Restore(LiveTime, false);
    TestTrue(TEXT("publication needs no original bytes"), Checkpoint.Living->InstallLivingWorld(*Prepared));
    TestEqual(TEXT("the staged Clock installs exactly once"), Checkpoint.Clock->GetWorldTime(), SavedTime);
    TestFalse(TEXT("a consumed plan cannot reapply its receipts"), Checkpoint.Living->InstallLivingWorld(*Prepared));
    return true;
}
#endif
