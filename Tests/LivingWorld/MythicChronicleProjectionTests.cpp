#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "GameFramework/WorldSettings.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Chronicle/MythicChronicleRelayComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicChronicleRestoreTest,
    "Mythic.WorldRecord.ChronicleRestore",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicChronicleRestoreTest::RunTest(const FString &Parameters) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("the authority world starts"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    auto *Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto *Chronicle = Game->GetWorld()->GetSubsystem<UMythicWorldChronicleSubsystem>();
    if (!TestTrue(TEXT("the authority has Clock, Chronicle and World Record"),
                  Clock && Chronicle && Living && Living->IsSystemActive() && Living->GetCausalFabric())) {
        return false;
    }
    Clock->SetPaused(true);
    const auto *Settings = GetDefault<UMythicWorldRecordSettings>();
    auto Submit = [&](bool bPrivate) {
        FMythicWorldEvent Event;
        Event.EventTag = bPrivate ? TAG_LIVINGWORLD_EVENT_FACTION_RESTORATION : TAG_LIVINGWORLD_EVENT_DIPLOMACY_SHIFT;
        Event.CategoryFlags = EMythicEventCategory::Diplomacy;
        Event.Significance = Settings->ChronicleMinSignificance;
        Event.VisibilityGroup = bPrivate;
        Living->SubmitWorldEvent(Event);
    };
    auto Save = [&](TArray<uint8> &Bytes) {
        Bytes.Reset();
        FMemoryWriter Writer(Bytes);
        Living->SaveLivingWorld(Writer);
        return !Writer.IsError();
    };
    auto Join = [&] {
        auto *Relay = NewObject<UMythicChronicleRelayComponent>(World->GetWorldSettings());
        Relay->RegisterComponent();
        if (!Relay->HasBegunPlay()) {
            Relay->RegisterAllComponentTickFunctions(true);
            static_cast<UActorComponent *>(Relay)->BeginPlay();
        }
        return Relay;
    };

    TArray<uint8> Checkpoint;
    Submit(false);
    Submit(true);
    if (!TestTrue(TEXT("the checkpoint flushes the game frame"), Save(Checkpoint))) {
        return false;
    }
    auto *Connected = Join();
    ON_SCOPE_EXIT { Connected->DestroyComponent(); };
    const auto &View = Connected->GetProjection();
    if (!TestTrue(TEXT("only public history seeds the relay"),
                  View.VisibleCount == 1 && View.At(0).EventTag == TAG_LIVINGWORLD_EVENT_DIPLOMACY_SHIFT)) {
        return false;
    }
    const uint32 FirstId = View.At(0).Sequence;
    const FGuid Previous = View.Revision;
    // Checkpoint publication precedes the notification, so the cursor still includes the row sent at join.
    Living->OnWorldSimCommitted.Broadcast();
    TestEqual(TEXT("the joining player does not receive the same row twice"), View.VisibleCount, 1);

    TArray<uint8> Later;
    for (int32 Index = 0; Index < Settings->ChronicleLimit; ++Index) {
        Submit(false);
    }
    if (!TestTrue(TEXT("the next publication commits"), Save(Later))) {
        return false;
    }
    Living->OnWorldSimCommitted.Broadcast();
    const auto Recent = View.Recent(Settings->ChronicleLimit);
    if (!TestTrue(TEXT("the relay wraps without retaining the old row"),
                  Recent.Num() == Settings->ChronicleLimit && !Recent.IsEmpty() && Recent[0].Sequence > FirstId)) {
        return false;
    }
    for (int32 Index = 1; Index < Recent.Num(); ++Index) {
        if (Recent[Index].Sequence <= Recent[Index - 1].Sequence) {
            AddError(TEXT("the wrapped panel is out of order"));
            return false;
        }
    }

    FMemoryReader Reader(Checkpoint);
    Living->LoadLivingWorld(Reader);
    if (!TestTrue(TEXT("rollback replaces a connected player's newer history even while paused"),
                  !Reader.IsError() && View.Revision != Previous && View.VisibleCount == 1 && View.At(0).Sequence == FirstId)) {
        return false;
    }
    auto *Late = Join();
    ON_SCOPE_EXIT { Late->DestroyComponent(); };
    const auto &LateView = Late->GetProjection();
    TestTrue(TEXT("a late join starts at the same restored revision"),
             LateView.Revision == View.Revision && LateView.VisibleCount == 1 && LateView.At(0).Sequence == FirstId);

    const FGuid Restored = View.Revision;
    const int32 Capacity = Living->GetCausalFabric()->GetCapacity();
    // Deliver each batch before the next one so there is no reader gap to force a reset.
    const int32 BatchSize = FMath::DivideAndRoundUp(Capacity, 2);
    for (int32 Start = 0; Start < Capacity; Start += BatchSize) {
        for (int32 Index = Start; Index < FMath::Min(Start + BatchSize, Capacity); ++Index) {
            Submit(true);
        }
        if (!TestTrue(TEXT("the private batch commits"), Save(Later))) {
            return false;
        }
        Living->OnWorldSimCommitted.Broadcast();
    }
    TestTrue(TEXT("private turnover expires the same old news on the authority and both live relays"),
             Chronicle->GetRecentChronicle(Settings->ChronicleLimit).IsEmpty()
                 && View.Revision == Restored && LateView.Revision == Restored
                 && View.Recent(Settings->ChronicleLimit).IsEmpty() && LateView.Recent(Settings->ChronicleLimit).IsEmpty());
    for (int32 Index = 0; Index <= Capacity; ++Index) {
        Submit(true);
    }
    Submit(false);
    if (!TestTrue(TEXT("the cursor falls behind the hot window"), Save(Later))) {
        return false;
    }
    Living->OnWorldSimCommitted.Broadcast();
    TestTrue(TEXT("a reader gap rebuilds both views without disclosing private summaries"),
             View.Revision != Restored && LateView.Revision == View.Revision
                 && View.VisibleCount == 1 && LateView.VisibleCount == 1
                 && View.At(0).EventTag == TAG_LIVINGWORLD_EVENT_DIPLOMACY_SHIFT
                 && View.At(0).Sequence > FirstId && View.At(0).Sequence == LateView.At(0).Sequence);
    return true;
}

#endif
