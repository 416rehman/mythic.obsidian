#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicDeveloperSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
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
    auto *Living = Game->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!TestTrue(TEXT("the server started LivingWorld"),
                  Living && Living->SimThread && Living->PlayerResourceDeltas && Living->GetFactionDatabase())) {
        return false;
    }
    Living->SimThread->StopThread();
    auto *Factions = Living->GetFactionDatabase();
    FMythicFactionId Faction;
    Factions->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &Data) {
        if (!Faction.IsValid() && Data.bHasEconomy) {
            Faction = Id;
        }
    });
    if (!TestTrue(TEXT("the shipped world has an active economy"), Faction.IsValid())) {
        return false;
    }
    const float Limit = GetDefault<UMythicDeveloperSettings>()->Trading.MaxReserveInjectionPerAxisPerTick;
    const float MaxReserve = Living->GetSettings()->MaxReserve;
    Living->EnqueuePlayerResourceDelta(Faction, EMythicResourceType::Food, Limit + Limit);
    Living->SimThread->TickEconomy();
    FMythicResourceStock Remaining;
    Living->PlayerResourceDeltas->Apply(Faction, Remaining, MaxReserve, MaxReserve);
    TestEqual(TEXT("the production economy consumed one share of the server delivery"), Remaining.Food, Limit);
    return true;
}
#endif
