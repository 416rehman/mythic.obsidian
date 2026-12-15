#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"

namespace {
struct FSettlementWorld {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    ~FSettlementWorld() { DestroyOwnedAbilityTestWorld(Game.Get()); }

    AMythicSettlement *SpawnTown(FGameplayTag Tag, TArray<FMythicShopSlot> Slots) const {
        auto *Town = Game->GetWorld()->SpawnActor<AMythicSettlement>();
        if (Town) {
            Town->SettlementTag = Tag;
            Town->AuthoredShops = MoveTemp(Slots);
            Town->DispatchBeginPlay();
        }
        return Town;
    }
};

bool SaveSettlements(UMythicSettlementRegistry &Registry, TArray<uint8> &Bytes) {
    FMemoryWriter Writer(Bytes, true);
    Registry.Serialize(Writer);
    return !Writer.IsError();
}

bool LoadSettlements(UMythicSettlementRegistry &Registry, const TArray<uint8> &Bytes) {
    FMemoryReader Reader(Bytes, true);
    Registry.Serialize(Reader);
    return !Reader.IsError() && Reader.AtEnd();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLivingWorldSettlementRegistrySerializeGuardTest,
    "Mythic.LivingWorld.Phase3.SettlementRegistry.SerializeGuard",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FLivingWorldSettlementRegistrySerializeGuardTest::RunTest(const FString &Parameters) {
    FSettlementWorld Server;
    Server.Game->InitializeStandalone();
    auto *World = Server.Game->GetWorld();
    if (!TestTrue(TEXT("the game world has an authority"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    auto *Living = Server.Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Registry = Living ? Living->GetSettlementRegistry() : nullptr;
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("the authority writes the current empty section"), Registry && SaveSettlements(*Registry, Bytes))
        || !TestTrue(TEXT("an empty section round trips"), LoadSettlements(*Registry, Bytes))) {
        return false;
    }

    auto *Unbound = NewObject<UMythicSettlementRegistry>();
    TestFalse(TEXT("a registry without a world cannot restore authority data"), LoadSettlements(*Unbound, Bytes));
    FMemoryReader Header(Bytes, true);
    int32 Version = 0;
    Header << Version;
    if (!TestFalse(TEXT("the section has a version"), Header.IsError())) {
        return false;
    }

    const int64 CountOffset = Header.Tell();
    FMemoryWriter Overwrite(Bytes, true);
    const int32 InvalidCounts[] = {INDEX_NONE, MAX_int32};
    for (int32 Count : InvalidCounts) {
        Overwrite.Seek(CountOffset);
        Overwrite << Count;
        TestFalse(TEXT("a count outside the section is rejected before allocating"), LoadSettlements(*Registry, Bytes));
    }
    Overwrite.Seek(CountOffset);
    int32 Empty = 0;
    Overwrite << Empty;
    Overwrite.Seek(0);
    --Version;
    Overwrite << Version;
    TestFalse(TEXT("an obsolete layout cannot be decoded as the current version"), LoadSettlements(*Registry, Bytes));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSettlementShopRoundTripTest,
    "Mythic.LivingWorld.Settlement.ShopRoundTrip",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettlementShopRoundTripTest::RunTest(const FString &Parameters) {
    FSettlementWorld Server;
    Server.Game->InitializeStandalone();
    auto *World = Server.Game->GetWorld();
    auto *Living = Server.Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    if (!TestTrue(TEXT("standalone authority loads the shipped settings"), World && World->SetGameMode(FURL())
        && Living && Living->GetSettlementRegistry() && Living->GetPersistentNPCRegistry() && Clock)) {
        return false;
    }

    // Register before the automatic simulation starts so the test controls the exact adoption boundaries.
    auto *Registry = Living->GetSettlementRegistry();
    auto *People = Living->GetPersistentNPCRegistry();
    FMythicShopSlot Vendor;
    Vendor.RequiredRole = MythicTestIdentity::MerchantRole();
    auto Stall = Vendor;
    Stall.bPlayerOwned = true;
    auto *Hill = Server.SpawnTown(FGameplayTag::RequestGameplayTag(TEXT("Settlement.IronHill")), {Vendor, Vendor, Stall});
    auto *Village = Server.SpawnTown(FGameplayTag::RequestGameplayTag(TEXT("Settlement.JoesVillage")), {Vendor});
    TArray<int32> Ids;
    Registry->GetAllSettlementIds(Ids);
    auto TownId = [&](AMythicSettlement *Town) {
        const auto *Id = Ids.FindByPredicate([&](int32 Candidate) { return Registry->GetSettlementActor(Candidate) == Town; });
        return Id ? *Id : INDEX_NONE;
    };
    const int32 HillId = TownId(Hill);
    const int32 VillageId = TownId(Village);
    if (!TestTrue(TEXT("co-located templates register separately"), Hill && Village && HillId != INDEX_NONE
        && VillageId != INDEX_NONE && HillId != VillageId && Hill->GetSettlementData().CenterCell == Village->GetSettlementData().CenterCell)) {
        return false;
    }
    TestEqual(TEXT("a repeated registration cannot duplicate a town"), Registry->RegisterSettlement(Hill), INDEX_NONE);

    const auto First = People->GetOrCreateAuthoredIdentity(FGuid::NewGuid());
    const auto Second = People->GetOrCreateAuthoredIdentity(FGuid::NewGuid());
    const auto Survivor = People->GetOrCreateAuthoredIdentity(FGuid::NewGuid());
    const auto Successor = People->GetOrCreateAuthoredIdentity(FGuid::NewGuid());
    const FGameplayTag Role = MythicTestIdentity::MerchantRole();
    const int32 EpochShop = Registry->ClaimVacantShop(HillId, First, Role);
    const int32 LaterShop = Registry->ClaimVacantShop(HillId, Second, Role);
    const int32 OpenShop = Registry->ClaimVacantShop(VillageId, Survivor, Role);
    if (!TestTrue(TEXT("registered owners claim distinct slots"), EpochShop != INDEX_NONE && LaterShop != INDEX_NONE
            && OpenShop != INDEX_NONE && EpochShop != LaterShop)) {
        return false;
    }
    TestTrue(TEXT("the owner protects identity retention"), Registry->ReferencesEntityIdentity(First));

    const double Delay = UMythicWorldSimulationSettings::Get().Evolution.ShopSuccessionDelaySeconds;
    if (!TestTrue(TEXT("succession waits for the authored interval"), Delay > 0.0)) {
        return false;
    }
    Clock->Restore(0.0, true);
    const double Epoch = Clock->GetWorldTime();
    TestEqual(TEXT("the first death occurs at Clock zero"), Epoch, 0.0);
    Clock->Restore(Delay / 2.0, true);
    const double Later = Clock->GetWorldTime();
    const auto &Town = Hill->GetSettlementData();
    TMap<FMythicEntityId, double> Deaths;
    Deaths.Add(First, Epoch);
    Deaths.Add(Second, Later);
    for (const auto &Death : Deaths) {
        if (!TestTrue(TEXT("the authority declares each identity terminal"),
                      People->RegisterDeath(Death.Key, Town.GoverningFaction, Role, Town.CenterCell, Death.Value))) {
            return false;
        }
    }
    Registry->DetachForTravel();
    Async(EAsyncExecution::ThreadPool, [Registry, &Deaths] {
        Registry->HandleNPCDeaths(Deaths);
        Registry->CommitWrites();
    }).Get();
    TestFalse(TEXT("the whole death batch detached while the actors were absent"), Registry->ReferencesEntityIdentity(First)
              || Registry->ReferencesEntityIdentity(Second));
    TestTrue(TEXT("a detached owner is retained"), Registry->ReferencesEntityIdentity(Survivor));

    TArray<uint8> Saved;
    if (!TestTrue(TEXT("save includes detached shops"), SaveSettlements(*Registry, Saved))) {
        return false;
    }
    bool bRestored = false;
    TestEqual(TEXT("travel preserves the town id"), Registry->RegisterSettlement(Hill, &bRestored), HillId);
    TestTrue(TEXT("travel must not seed territory again"), bRestored);
    TestEqual(TEXT("the second town returns to its slot"), Registry->RegisterSettlement(Village), VillageId);
    if (!TestTrue(TEXT("unrestorable owner is cleared"), Registry->ClearUnrestorableShopOwner(Survivor))
        || !TestTrue(TEXT("registered actors adopt a complete section"), LoadSettlements(*Registry, Saved))) {
        return false;
    }
    TestTrue(TEXT("a restore republished the live owner"), Registry->ReferencesEntityIdentity(Survivor));

    auto *Loaded = NewObject<UMythicSettlementRegistry>(Living);
    TArray<uint8> Resaved;
    if (!TestTrue(TEXT("restore before actor registration"), LoadSettlements(*Loaded, Saved))
        || !TestTrue(TEXT("a second checkpoint keeps pending towns"), SaveSettlements(*Loaded, Resaved))
        || !TestTrue(TEXT("the second checkpoint loads"), LoadSettlements(*Loaded, Resaved))) {
        return false;
    }
    bRestored = false;
    const int32 RegisteredVillage = Loaded->RegisterSettlement(Village, &bRestored);
    TestTrue(TEXT("a saved town already contributed to territory"), bRestored);
    const int32 RegisteredHill = Loaded->RegisterSettlement(Hill);
    const auto *VillageData = Loaded->GetSettlementData(RegisteredVillage);
    const auto *HillData = Loaded->GetSettlementData(RegisteredHill);
    if (!TestTrue(TEXT("registering in reverse order binds the original slots"), VillageData && HillData
        && VillageData->Shops.IsValidIndex(OpenShop) && HillData->Shops.IsValidIndex(LaterShop))) {
        return false;
    }
    TestTrue(TEXT("the village kept its owner"), VillageData->Shops[OpenShop].OwnerEntityId == Survivor);
    TestTrue(TEXT("players retain their shop"), HillData->Shops.Last().bPlayerOwned);
    TestTrue(TEXT("zero survives the checkpoint"), HillData->Shops[EpochShop].VacatedTime == Epoch);
    TestTrue(TEXT("each owner retains its own deadline"), HillData->Shops[LaterShop].VacatedTime == Later);
    Loaded->TickShopSuccession(Later, Delay);
    TestEqual(TEXT("neither shop opens early"), Loaded->ClaimVacantShop(RegisteredHill, Successor, Role), INDEX_NONE);
    Loaded->TickShopSuccession(Epoch + Delay, Delay);
    TestEqual(TEXT("a terminal owner cannot reclaim an available slot"), Loaded->ClaimVacantShop(RegisteredHill, First, Role), INDEX_NONE);
    TestEqual(TEXT("the first deadline releases exactly one shop"), Loaded->ClaimVacantShop(RegisteredHill, Successor, Role), EpochShop);
    TestFalse(TEXT("the other shop still waits"), Loaded->CanClaimShop(HillData->Shops[LaterShop], Role));
    Loaded->TickShopSuccession(Later + Delay, Delay);
    TestTrue(TEXT("the last deadline opens its slot"), Loaded->CanClaimShop(HillData->Shops[LaterShop], Role));
    Resaved.Pop();
    TestFalse(TEXT("a truncated section is rejected"), LoadSettlements(*Loaded, Resaved));
    TestTrue(TEXT("failed restore leaves the last commit visible"), Loaded->ReferencesEntityIdentity(Successor));
    return true;
}

#endif
