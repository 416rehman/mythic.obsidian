#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Tests/Itemization/MythicCurrencyWalletTestTypes.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"

namespace {
void MeasureInventoryQueries(FAutomationTestBase &Test, AMythicPlayerController &Player) {
    int32 Iterations = 0;
    if (!FParse::Value(FCommandLine::Get(), TEXT("MythicInventoryQueries="), Iterations) || Iterations <= 0) return;
    auto *Inventory = Player.GetInventoryComponent();
    auto Measure = [&](auto Query) {
        int32 Found = 0;
        const double Start = FPlatformTime::Seconds();
        for (int32 Iteration = 0; Iteration < Iterations; ++Iteration) {
            Found += Query().Contains(Inventory);
        }
        const double Nanoseconds = (FPlatformTime::Seconds() - Start) * 1.e9 / Iterations;
        Test.TestEqual(TEXT("every query returns the actual primary inventory"), Found, Iterations);
        return Nanoseconds;
    };
    const auto Owned = Player.GetAllInventoryComponents();
    const double Copy = Measure([&] { return Player.GetAllInventoryComponents(); });
    const double View = Measure([&] { return Player.GetInventoryView(); });
    const double Snapshot = Measure([&] { return Player.GetInventorySnapshot(); });
    Test.AddInfo(FString::Printf(TEXT("Inventory components=%d queries=%d owned_bytes=%llu ns/query copy=%.2f view=%.2f snapshot=%.2f"),
        Owned.Num(), Iterations, static_cast<uint64>(Owned.GetAllocatedSize()), Copy, View, Snapshot));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicInventoryProviderTest, "Mythic.Itemization.Inventory.ProviderView",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicInventoryProviderTest::RunTest(const FString &) {
    auto *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto *World = Game->GetWorld();
    auto *Player = World->SpawnActor<AMythicPlayerController>();
    auto *State = World->SpawnActor<AMythicPlayerState>();
    auto *Wallet = World->SpawnActor<AMythicCurrencyWalletTestController>();
    auto *NPC = World->SpawnActor<AMythicNPCCharacter>();
    if (!TestTrue(TEXT("authority providers spawn"), Player && State && Wallet && NPC)) return false;
    TestTrue(TEXT("unbound NPC has no live possessions"), NPC->GetInventoryView().IsEmpty());
    TestTrue(TEXT("unowned state has no inventories"), State->GetInventoryView().IsEmpty());

    State->SetOwner(Player);
    const auto Primary = State->GetInventoryView();
    if (!TestTrue(TEXT("state borrows controller membership without a scratch array"),
                  Primary.Num() == 1 && Primary.GetData() == Player->GetInventoryView().GetData()
                  && Primary[0] == Player->GetInventoryComponent())) return false;
    const auto Snapshot = State->GetInventorySnapshot();
    TestTrue(TEXT("one inventory stays inline"), Snapshot.GetAllocatedSize() == 0);
    State->SetOwner(Wallet);
    const auto WalletView = State->GetInventoryView();
    const auto Blueprint = Wallet->GetAllInventoryComponents();
    if (!TestTrue(TEXT("both purses traverse in the same order through native and Blueprint paths"),
                  WalletView.Num() == 2 && Blueprint.Num() == WalletView.Num() &&
                  Blueprint[0] == WalletView[0] && Blueprint[1] == WalletView[1] &&
                  WalletView[0] == Wallet->GetInventoryComponent() && WalletView[1] != WalletView[0])) return false;
    const auto Purses = State->GetInventorySnapshot();
    TestTrue(TEXT("two inventories stay inline"), Purses.GetAllocatedSize() == 0);
    for (auto *Purse : Purses) {
        if (Purse == Wallet->GetInventoryComponent()) State->SetOwner(Player);
        TestTrue(TEXT("nested queries use the new controller"), State->GetInventoryView().Contains(Player->GetInventoryComponent()));
        TestTrue(TEXT("outer traversal holds its own original membership"), Blueprint.Contains(Purse));
    }
    TestTrue(TEXT("controller changes do not replace an earlier snapshot"), Snapshot[0] == Player->GetInventoryComponent());
    MeasureInventoryQueries(*this, *Player);
    MeasureInventoryQueries(*this, *Wallet);
    return true;
}
#endif
