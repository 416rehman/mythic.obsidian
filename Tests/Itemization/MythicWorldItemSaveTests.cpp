#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EngineUtils.h"
#include "GameFramework/GameModeBase.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Itemization/MythicLootSettings.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Subsystem/SaveSystem/World/SavedWorldActor.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace {
void CheckItemFrame(FAutomationTestBase &Test, AMythicWorldItem &Source, AMythicWorldItem &Other) {
    TArray<uint8> Frame;
    Source.SerializeCustomData(Frame);
    if (!Test.TestTrue(TEXT("the shipped item produced a frame"), Frame.Num() > static_cast<int32>(sizeof(FGuid) + sizeof(int32)))) return;

    auto *Previous = Source.ItemInstance;
    auto *Unrelated = Other.ItemInstance;
    const auto Guid = Previous->GetItemInstanceGuid();
    Test.AddExpectedError(TEXT("WorldItemIdentityMismatch"), EAutomationExpectedErrorFlags::Contains, 1);
    Test.TestFalse(TEXT("the same class cannot adopt another drop's identity"), Other.TryDeserializeCustomData(Frame));
    Test.TestEqual(TEXT("the unrelated item stays published"), Other.ItemInstance, Unrelated);

    auto Corrupt = Frame;
    Corrupt.Last() ^= 1;
    Test.AddExpectedError(TEXT("CorruptWorldItemFrame"), EAutomationExpectedErrorFlags::Contains, 1);
    Test.TestFalse(TEXT("the checksum covers the whole frame"), Source.TryDeserializeCustomData(Corrupt));
    auto Unknown = Frame;
    FMemory::Memzero(Unknown.GetData() + sizeof(FGuid), sizeof(int32));
    Test.AddExpectedError(TEXT("UnsupportedWorldItemFrame"), EAutomationExpectedErrorFlags::Contains, 1);
    Test.TestFalse(TEXT("unknown versions fail closed"), Source.TryDeserializeCustomData(Unknown));
    Test.TestEqual(TEXT("neither rejection changed the source"), Source.ItemInstance, Previous);

    if (!Test.TestTrue(TEXT("the exact target accepts its frame"), Source.TryDeserializeCustomData(Frame))) return;
    Test.TestNotEqual(TEXT("restore published a staged item"), Source.ItemInstance, Previous);
    Test.TestEqual(TEXT("item identity survived"), Source.ItemInstance->GetItemInstanceGuid(), Guid);
    Test.TestTrue(TEXT("only the new instance is registered"),
                  Source.IsReplicatedSubObjectRegistered(Source.ItemInstance) && !Source.IsReplicatedSubObjectRegistered(Previous));
}

void CheckRuntimeKey(FAutomationTestBase &Test, AMythicWorldItem &Source, AMythicWorldItem &Other,
                     UMythicLootManagerSubsystem &Loot, AController &Recipient, UMythicClockSubsystem &Clock,
                     TWeakObjectPtr<AMythicWorldItem> &Pending) {
    auto *World = Source.GetWorld();
    const auto Key = Source.GetSaveableActorId();
    const auto ItemGuid = Source.ItemInstance->GetItemInstanceGuid();
    const auto OtherKey = Other.GetSaveableActorId();
    const auto Location = Source.GetActorLocation();
    Test.TestTrue(TEXT("runtime keys are valid and independent of the item's GUID"),
                  Key.IsValid() && Key.GetDomain() == EMythicEntityDomain::Runtime && Key.GetAuthorityGuid() != ItemGuid);
    Test.TestTrue(TEXT("different bodies have different ids"), Key != OtherKey);

    const auto Deadline = Clock.GetWorldTime() + GetDefault<UMythicLootSettings>()->PrivateDropSeconds;
    TArray<FSerializedWorldActorData> Records;
    if (!Test.TestTrue(TEXT("capture both drops"), FSerializedWorldActorHelper::SerializeAll(World, {}, Records))) return;
    auto *Record = Records.FindByPredicate([&](const auto &Row) { return Row.ActorId == Key; });
    auto *Unrelated = Records.FindByPredicate([&](const auto &Row) { return Row.ActorId == OtherKey; });
    if (!Test.TestTrue(TEXT("both actor records are keyed"), Record && Unrelated)) return;

    FName Diagnostic;
    FSerializedWorldActorHelper Restore;
    Swap(Record->CustomData, Unrelated->CustomData);
    Test.TestFalse(TEXT("swapped item frames fail before reconciliation"), Restore.PreflightDeserialize(World, Records, Diagnostic));
    Test.TestEqual(TEXT("the rejected envelope names the identity mismatch"), Diagnostic, FName(TEXT("WorldItemIdentityMismatch")));
    Swap(Record->CustomData, Unrelated->CustomData);
    Test.TestEqual(TEXT("a rejected batch has no visible effect"), Source.ItemInstance->GetItemInstanceGuid(), ItemGuid);

    const FName OldName = Source.GetFName();
    Source.Destroy();
    TArray<FSerializedWorldActorData> Deferred;
    if (!Test.TestTrue(TEXT("reconstruct a missing body"),
                       Restore.PreflightDeserialize(World, Records, Diagnostic) && Restore.DeserializeAll(Deferred))) return;
    AMythicWorldItem *Restored = nullptr;
    for (TActorIterator<AMythicWorldItem> It(World); It; ++It) {
        if (It->GetSaveableActorId() == Key) Restored = *It;
    }
    if (!Test.TestNotNull(TEXT("the respawned body has the saved actor id"), Restored)) return;
    Test.TestNotEqual(TEXT("the allocation name changed"), Restored->GetFName(), OldName);
    Test.TestTrue(TEXT("no drop scatter on replay"), Restored->GetActorLocation().Equals(Location));
    Test.TestEqual(TEXT("the same item survived"), Restored->ItemInstance->GetItemInstanceGuid(), ItemGuid);
    Test.TestTrue(TEXT("private peer rebound"), Restored->GetTargetRecipient() == &Recipient
                  && Restored->AllowsRecipient(&Recipient) && Restored->bOnlyRelevantToOwner);
    Loot.UpdateRecipient(Recipient, false);
    Test.TestFalse(TEXT("disconnect cannot publish a private drop"), Restored->AllowsRecipient(nullptr));
    Test.TestNull(TEXT("the disconnected controller is released"), Restored->GetTargetRecipient());
    Loot.UpdateRecipient(Recipient, true);
    Test.TestTrue(TEXT("the same typed character reclaims access"), Restored->AllowsRecipient(&Recipient));
    Clock.Restore(Deadline, true);
    World->Tick(LEVELTICK_All, 0.0f);
    Test.TestTrue(TEXT("paused deadlines wait"), Restored->bOnlyRelevantToOwner);
    Clock.SetPaused(false);
    Pending = Restored;
}

class FWaitForWorldItemData final : public IAutomationLatentCommand {
    FAutomationTestBase &Test;
    TStrongObjectPtr<UGameInstance> Game;
    double Deadline = FPlatformTime::Seconds() + 20;
    bool bCheckRuntime;
    TWeakObjectPtr<AMythicWorldItem> Pending;
    TWeakObjectPtr<AController> Recipient;

    bool CheckRelease() {
        // The simulation must accept earlier steps before Clock can dispatch the saved deadline.
        Game->GetWorld()->Tick(LEVELTICK_All, 0.f);
        auto *Drop = Pending.Get();
        if (!Test.TestTrue(TEXT("the drop and recipient survive catch-up"), Drop && Recipient.IsValid())) return true;
        if (Drop->bOnlyRelevantToOwner && FPlatformTime::Seconds() < Deadline) return false;
        Test.TestTrue(TEXT("the saved deadline opens the drop"), !Drop->bOnlyRelevantToOwner
                      && !Drop->GetTargetRecipient() && Drop->AllowsRecipient(nullptr));
        Game->GetWorld()->GetSubsystem<UMythicLootManagerSubsystem>()->UpdateRecipient(*Recipient.Get(), true);
        Test.TestFalse(TEXT("a later login cannot reclaim an expired entitlement"), Drop->bOnlyRelevantToOwner);
        return true;
    }

    void Exercise() {
        UWorld *World = Game->GetWorld();
        if (!Test.TestTrue(TEXT("authority world starts"), World && World->SetGameMode(FURL()))) return;
        World->InitializeActorsForPlay(FURL());
        auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
        auto *Loot = World->GetSubsystem<UMythicLootManagerSubsystem>();
        const auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        if (!Test.TestTrue(TEXT("shipped items and owners are available"),
                Clock && Loot && Living && !Living->GetRoleCatalog().ItemAssets.IsEmpty())) return;
        auto *Definition = Cast<UItemDefinition>(Living->GetRoleCatalog().ItemAssets[0].ResolveObject());
        if (!Test.TestNotNull(TEXT("a resident item is preloaded"), Definition)) return;
        auto *Controller = World->SpawnActor<AMythicPlayerController>(World->GetAuthGameMode()->PlayerControllerClass);
        auto *Player = World->SpawnActor<AMythicPlayerState>();
        if (!Test.TestTrue(TEXT("player and controller spawn"), Controller && Player)) return;
        Controller->PlayerState = Player;
        Player->SetOwner(Controller);
        Player->AuthoritySetPersistentEntityId(FMythicEntityId::FromAuthorityGuid(
            EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid()));

        Clock->SetPaused(true);
        auto *Source = Loot->CreateAndSpawn(Definition, FVector::ForwardVector, Controller, 1, 1, 0);
        auto *Other = Loot->CreateAndSpawn(Definition, FVector::RightVector, nullptr, 1, 1, 0);
        if (!Test.TestTrue(TEXT("the real factory issued a private and a public drop"), Source && Other)) return;
        if (bCheckRuntime) {
            Recipient = Controller;
            CheckRuntimeKey(Test, *Source, *Other, *Loot, *Controller, *Clock, Pending);
        } else {
            CheckItemFrame(Test, *Source, *Other);
        }
    }

    bool StartWhenReady() {
        auto *Registry = Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
        auto *Catalog = Game->GetSubsystem<UItemizationSubsystem>();
        if (Registry && Registry->IsActiveRulesetReady() && Catalog && Catalog->AreItemCreationClosuresPrewarmed()) {
            Exercise();
            if (!Pending.IsExplicitlyNull()) return false;
        } else if (FPlatformTime::Seconds() < Deadline) {
            return false;
        } else {
            Test.AddError(TEXT("the shipped itemization ruleset did not become ready"));
        }
        return true;
    }

public:
    FWaitForWorldItemData(FAutomationTestBase &InTest, bool bRuntime)
        : Test(InTest), Game(NewObject<UGameInstance>(GEngine)), bCheckRuntime(bRuntime) {
        Game->InitializeStandalone();
    }

    virtual bool Update() override {
        const bool bFinished = Pending.IsExplicitlyNull() ? StartWhenReady() : CheckRelease();
        if (!bFinished) return false;
        DestroyOwnedAbilityTestWorld(Game.Get());
        return true;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWorldItemFramedSaveTest, "Mythic.Itemization.Save.WorldItemFramingIsTransactional",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldItemFramedSaveTest::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForWorldItemData(*this, false));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWorldItemKeyTest, "Mythic.Persistence.NoPathKeys",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldItemKeyTest::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForWorldItemData(*this, true));
    return true;
}

#endif
