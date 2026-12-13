#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicClockSettings.h"
#include "Subsystem/SaveSystem/World/MythicWorldSections.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicPlayerEconomyDelta.h"
#include "Itemization/MythicLootSettings.h"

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
        Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDeliveryOwnerTest, "Mythic.Arch.Persistence.DeliveryOwner",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicDeliveryOwnerTest::RunTest(const FString &) {
    FSectionCheckpoint Checkpoint;
    if (!Checkpoint.Capture(*this)) return false;
    const auto *Factions = Checkpoint.Living->GetFactionDatabase();
    if (!Factions || Factions->GetRegisteredCount() >= FMythicFactionId::InvalidIndex) return false;
    FMythicFactionId Unassigned;
    Unassigned.Index = static_cast<uint8>(Factions->GetRegisteredCount());
    const auto Amount = static_cast<double>(GetDefault<UMythicLootSettings>()->DeathStake.MinStake);
    if (!(Amount > 0.)) return false;

    using FSections = FMythicWorldSections;
    FMemoryReader Reader(Checkpoint.Bytes, true);
    int32 Version;
    Reader << Version;
    while (!Reader.AtEnd() && !Reader.IsError()) {
        const int64 Start = Reader.Tell();
        FSections::FSectionHeader Header;
        Header.Serialize(Reader);
        const int64 End = Reader.Tell() + Header.Bytes;
        if (Header.Id != FSections::EId::PlayerEconomy) {
            Reader.Seek(End);
            continue;
        }
        FMythicPlayerResourceDeltas::FCheckpoint Pending;
        Pending.Serialize(Reader);
        if (Reader.IsError() || Reader.Tell() != End) return false;
        Pending.Balances.Add({Unassigned, EMythicResourceType::Wealth, Amount});
        TArray<uint8> Invalid;
        Invalid.Append(Checkpoint.Bytes.GetData(), static_cast<int32>(Start));
        FMemoryWriter Writer(Invalid, true, true);
        if (!FSections::Write(Writer, Header.Id, &Pending)) return false;
        Invalid.Append(Checkpoint.Bytes.GetData() + End, Checkpoint.Bytes.Num() - static_cast<int32>(End));

        FName Diagnostic;
        TestFalse(TEXT("future factions cannot inherit an old delivery"),
                  Checkpoint.Living->PreflightLoadLivingWorld(Invalid, Diagnostic));
        TestEqual(TEXT("framing passed and ownership failed"), Diagnostic, FName(TEXT("InvalidLivingWorldReferences")));
        TestTrue(TEXT("a refused transfer leaves the live economy running"), Checkpoint.Living->IsSystemActive());
        return TestTrue(TEXT("the original owners still validate"),
                        Checkpoint.Living->PreflightLoadLivingWorld(Checkpoint.Bytes, Diagnostic));
    }
    return false;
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
    auto Sibling = Checkpoint.Living->PrepareLivingWorld(Checkpoint.Bytes, Diagnostic);
    if (!TestTrue(TEXT("the complete world stages before publication"), Prepared.IsValid() && Sibling.IsValid())) return false;
    Checkpoint.Bytes.Reset();
    Checkpoint.Clock->Restore(LiveTime, false);
    TestTrue(TEXT("publication needs no original bytes"), Checkpoint.Living->InstallLivingWorld(*Prepared));
    TestEqual(TEXT("the staged Clock installs exactly once"), Checkpoint.Clock->GetWorldTime(), SavedTime);
    TestFalse(TEXT("a consumed plan cannot reapply its receipts"), Checkpoint.Living->InstallLivingWorld(*Prepared));
    Checkpoint.Clock->Restore(LiveTime, false);
    TestFalse(TEXT("a second plan from the previous run cannot replay receipts in the same frame"),
              Checkpoint.Living->InstallLivingWorld(*Sibling));
    TestEqual(TEXT("a superseded plan cannot rewind the new run"), Checkpoint.Clock->GetWorldTime(), LiveTime);
    return true;
}
#endif
