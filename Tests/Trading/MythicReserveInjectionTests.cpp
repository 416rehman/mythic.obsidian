#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Mythic.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicDeveloperSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Tests/Trading/MythicReserveInjectionProbe.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicPlayerEconomyDelta.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicTradingReserveInjectionClampTest,
    "Mythic.Trading.ReserveInjection.PerTickClamp",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTradingReserveInjectionClampTest::RunTest(const FString &Parameters) {
    const auto *Config = GetDefault<UMythicDeveloperSettings>();
    const auto *Settings = Config->LivingWorldSettings.LoadSynchronous();
    const auto *Factions = Settings ? Settings->FactionSettings.LoadSynchronous() : nullptr;
    const float Limit = Config->Trading.MaxReserveInjectionPerAxisPerTick;
    if (!TestTrue(TEXT("the shipped economy has multiple factions and room for carry"),
                  Factions && Factions->InitialFactions.Num() > 1 && Limit > 0 && Settings->MaxReserve >= Limit + Limit)) {
        return false;
    }
    const float MaxReserve = Settings->MaxReserve;
    FMythicFactionId First, Other;
    First.Index = 0;
    Other.Index = 1;
    FMythicPlayerResourceDeltas Pending;
    FMythicResourceStock Stock;
    Pending.Enqueue(First, EMythicResourceType::Food, Limit);
    Pending.Enqueue(First, EMythicResourceType::Food, Limit);
    Pending.Enqueue(First, EMythicResourceType::Wealth, -Limit - Limit);
    Pending.Enqueue(First, EMythicResourceType::Arms, Limit + Limit);
    Pending.Enqueue(First, EMythicResourceType::Arms, -Limit - Limit);
    Pending.Enqueue(First, EMythicResourceType::Materials, std::numeric_limits<float>::infinity());
    Pending.Enqueue(First, EMythicResourceType::COUNT, Limit);
    Pending.Enqueue({}, EMythicResourceType::Food, Limit);
    const float Sale = Config->Trading.StallUnitsToReservePerUnit;
    Pending.Enqueue(Other, EMythicResourceType::Food, -Limit - Sale);

    Pending.Apply(First, Stock, 0, MaxReserve);
    TestEqual(TEXT("a closed cap defers deliveries"), Stock.Food, 0.0f);
    Pending.Apply(First, Stock, Limit, MaxReserve);
    TestEqual(TEXT("one cap covers all deliveries"), Stock.Food, Limit);
    TestEqual(TEXT("a separate axis can lose one cap"), Stock.Wealth, -Limit);
    TestEqual(TEXT("opposite signed deliveries cancel before clamping"), Stock.Arms, 0.0f);
    TestEqual(TEXT("nonfinite input cannot poison reserves"), Stock.Materials, 0.0f);
    Pending.Enqueue(First, EMythicResourceType::Wealth, Limit);
    Pending.Apply(First, Stock, Limit, MaxReserve);
    TestEqual(TEXT("the second tick consumes the remaining food"), Stock.Food, Limit + Limit);
    TestEqual(TEXT("new input nets against the carry"), Stock.Wealth, -Limit);
    Pending.Apply(First, Stock, Limit, MaxReserve);
    TestEqual(TEXT("empty ticks do not repeat a delivery"), Stock.Food, Limit + Limit);
    FMythicResourceStock OtherStock;
    Pending.Apply(Other, OtherStock, Limit, MaxReserve);
    TestEqual(TEXT("other factions drain independently"), OtherStock.Food, -Limit);
    Pending.Apply(Other, OtherStock, Limit, MaxReserve);
    TestEqual(TEXT("a partial negative carry lands intact"), OtherStock.Food, -Limit - FMath::Min(Sale, Limit));

    FMythicResourceStock Full;
    Full.Food = MaxReserve - Limit;
    Full.Wealth = -MaxReserve + Limit;
    Pending.Enqueue(First, EMythicResourceType::Food, Limit + Limit);
    Pending.Enqueue(First, EMythicResourceType::Wealth, -Limit - Limit);
    Pending.Apply(First, Full, Limit + Limit, MaxReserve);
    Pending.Apply(First, Full, Limit + Limit, MaxReserve);
    TestEqual(TEXT("a delivery stops at the reserve ceiling"), Full.Food, MaxReserve);
    TestEqual(TEXT("a debt stops at the reserve floor"), Full.Wealth, -MaxReserve);
    FMythicPlayerResourceDeltas::FCheckpoint Carry;
    Pending.Capture(Carry);
    Pending.Install(Carry);
    FMythicResourceStock Space;
    Pending.Apply(First, Space, Limit, MaxReserve);
    TestEqual(TEXT("the excess delivery remains after a reload"), Space.Food, Limit);
    TestEqual(TEXT("the excess debt remains after a reload"), Space.Wealth, -Limit);

    const int32 Deliveries = Settings->FabricCapacity;
    const auto Drain = [&] {
        double Applied = 0;
        for (int32 Tick = 0; Tick < Deliveries; ++Tick) {
            FMythicResourceStock Frame;
            Pending.Apply(First, Frame, Limit, MaxReserve);
            Applied += Frame.Food;
        }
        return Applied;
    };
    auto Consumer = Async(EAsyncExecution::ThreadPool, Drain);
    for (int32 Index = 0; Index < Deliveries; ++Index) {
        Pending.Enqueue(First, EMythicResourceType::Food, Limit);
    }
    const double Concurrent = Consumer.Get();
    TestEqual(TEXT("concurrent drains conserve all deliveries"), Concurrent + Drain(), static_cast<double>(Limit) * Deliveries);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicTradingReserveInjectionHandoffTest,
    "Mythic.Trading.ReserveInjection.EconomyHandoff",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTradingReserveInjectionHandoffTest::RunTest(const FString &Parameters) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("authoritative world starts"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    return FMythicReserveInjectionProbe::Run(*World, this);
}

bool FMythicReserveInjectionProbe::Run(UWorld &World, FAutomationTestBase *Test) {
    const auto Check = [Test](const TCHAR *Why, bool Passed) {
        if (Test) return Test->TestTrue(Why, Passed);
        if (!Passed) UE_LOG(Myth, Error, TEXT("MythicReserveQA failed at %s"), Why);
        return Passed;
    };
    auto *Clock = World.GetSubsystem<UMythicClockSubsystem>();
    auto *Living = World.GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!Check(TEXT("the server started LivingWorld"),
                  Clock && Living && Living->IsSystemActive() && Living->PlayerResourceDeltas)) {
        return false;
    }
    const bool bWasPaused = Clock->IsPaused();
    Clock->SetPaused(true);
    ON_SCOPE_EXIT { Clock->SetPaused(bWasPaused); };
    Living->SimThread->FinishDispatchedWork();
    auto *Factions = Living->GetFactionDatabase();
    FMythicFactionId Faction;
    const float Limit = GetDefault<UMythicDeveloperSettings>()->Trading.MaxReserveInjectionPerAxisPerTick;
    const float Headroom = Living->GetSettings()->MaxReserve - Limit - Limit;
    Factions->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &Data) {
        if (!Faction.IsValid() && Data.bHasEconomy && Data.Reserves.Food <= Headroom && Data.Reserves.Wealth >= -Headroom) {
            Faction = Id;
        }
    });
    if (!Check(TEXT("a live economy has room for both deliveries"), Faction.IsValid())) return false;
    Living->EnqueuePlayerResourceDelta(Faction, EMythicResourceType::Food, Limit + Limit);
    Living->EnqueuePlayerResourceDelta(Faction, EMythicResourceType::Wealth, -Limit - Limit);
    const auto Reload = [&]() {
        TArray<uint8> Bytes;
        FMemoryWriter Writer(Bytes, true);
        Living->SaveLivingWorld(Writer);
        if (Writer.IsError()) return false;
        Living->EnqueuePlayerResourceDelta(Faction, EMythicResourceType::Arms, Limit);
        FMemoryReader Reader(Bytes, true);
        Living->LoadLivingWorld(Reader);
        return !Reader.IsError() && Reader.AtEnd() && Living->IsSystemActive() && Living->PlayerResourceDeltas.IsValid();
    };
    const auto HasCarry = [&](double Food, double Wealth) {
        FMythicPlayerResourceDeltas::FCheckpoint Snapshot;
        Living->PlayerResourceDeltas->Capture(Snapshot);
        for (const auto &Row : Snapshot.Balances) {
            if (Row.Faction != Faction) continue;
            if (Row.Axis == EMythicResourceType::Food) Food -= Row.Pending;
            if (Row.Axis == EMythicResourceType::Wealth) Wealth -= Row.Pending;
            if (Row.Axis == EMythicResourceType::Arms) return false;
        }
        return Food == 0. && Wealth == 0.;
    };
    const auto Verify = [&](float Amount) {
        return HasCarry(Amount, -Amount) && Reload() && HasCarry(Amount, -Amount);
    };
    if (!Check(TEXT("both deliveries survive before the first tick"), Verify(Limit + Limit))) return false;
    const auto StepAndReload = [&](float Expected) {
        // Reload starts a new worker. Wait for it before stepping the paused economy.
        Living->SimThread->FinishDispatchedWork();
        Living->SimThread->TickEconomy();
        return Verify(Expected);
    };
    return Check(TEXT("both partial balances reload with the reserves"), StepAndReload(Limit))
        && Check(TEXT("neither delivery repeats after the next load"), StepAndReload(0.f));
}
#endif
