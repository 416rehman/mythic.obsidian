#include "Misc/AutomationTest.h"
#include "Itemization/MythicLootSettings.h"
#include "Settings/MythicCombatSettings.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameModes/MythicTags_Session.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/ItemizationSubsystem.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicSessionPartySubsystem.h"
#include "Subsystem/SaveSystem/MythicSaveGame.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "World/LivingWorld/MythicPlayerEconomyDelta.h"
#include "World/Harvesting/MythicHarvestRewardEscrowComponent.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicNpcReplication.h"
#include "Tests/Itemization/MythicCurrencyWalletTestTypes.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Sites/MythicWorldSites.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDeathStakeTest,
    "Mythic.Death.PlayerStake",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDeathStakeTest::RunTest(const FString &Parameters) {
    using Rules = FMythicDeathStakeRules;

    const auto *Items = GetDefault<UMythicLootSettings>();
    const auto &Cfg = Items->DeathStake;
    const auto *Grave = Cfg.Stone.LoadSynchronous();
    TestTrue(TEXT("The shipped gravestone can be seen, recovered and read"), Grave && Grave->StationaryMesh
        && Cfg.RecoverAction.LoadSynchronous() && Cfg.ReadAction.LoadSynchronous() && !Cfg.Epitaph.IsEmpty());
    TestTrue(TEXT("Combat owns the respawn wait"), GetDefault<UMythicCombatSettings>()->RespawnDelay > 0);

    {
        TestEqual(TEXT("0 gold → 0 stake (safe)"), Rules::ComputeStakeAmount(0, 0.0f, Cfg), 0);
        TestEqual(TEXT("0 gold → 0 stake (extreme)"), Rules::ComputeStakeAmount(0, 1.0f, Cfg), 0);
        TestEqual(TEXT("negative gold → 0 stake"), Rules::ComputeStakeAmount(-500, 1.0f, Cfg), 0);

        TestEqual(TEXT("1000 gold, danger 0 → 250"), Rules::ComputeStakeAmount(1000, 0.0f, Cfg), 250);
        TestEqual(TEXT("1000 gold, danger 1 → 500"), Rules::ComputeStakeAmount(1000, 1.0f, Cfg), 500);
        {
            const int32 Mid = Rules::ComputeStakeAmount(1000, 0.5f, Cfg);
            TestTrue(TEXT("danger 0.5 stake between danger 0 and danger 1"), Mid > 250 && Mid < 500);
        }

        {
            const int32 Low = Rules::ComputeStakeAmount(400, 0.5f, Cfg);
            const int32 High = Rules::ComputeStakeAmount(800, 0.5f, Cfg);
            TestTrue(TEXT("more gold → strictly larger stake"), High > Low);
        }

        {
            const int32 Safe = Rules::ComputeStakeAmount(800, 0.0f, Cfg);
            const int32 Deadly = Rules::ComputeStakeAmount(800, 1.0f, Cfg);
            TestTrue(TEXT("more danger → strictly larger stake"), Deadly > Safe);
        }

        {
            int32 Prev = Rules::ComputeStakeAmount(0, 0.7f, Cfg);
            for (int32 Gold = 0; Gold <= 5000; Gold += 25) {
                const int32 Cur = Rules::ComputeStakeAmount(Gold, 0.7f, Cfg);
                TestTrue(*FString::Printf(TEXT("stake non-decreasing in gold @%d"), Gold), Cur >= Prev);
                TestTrue(*FString::Printf(TEXT("stake never exceeds carried gold @%d"), Gold), Cur <= Gold);
                Prev = Cur;
            }
        }

        {
            int32 Prev = Rules::ComputeStakeAmount(2000, 0.0f, Cfg);
            for (float D = 0.0f; D <= 1.0f; D += 0.05f) {
                const int32 Cur = Rules::ComputeStakeAmount(2000, D, Cfg);
                TestTrue(*FString::Printf(TEXT("stake non-decreasing in danger @%.2f"), D), Cur >= Prev);
                Prev = Cur;
            }
        }

        TestEqual(TEXT("tiny stake raised to MinStake floor"), Rules::ComputeStakeAmount(20, 0.0f, Cfg), Cfg.MinStake);
        TestEqual(TEXT("floor clamped to carried gold (5 < MinStake)"), Rules::ComputeStakeAmount(5, 0.0f, Cfg), 5);

        TestEqual(TEXT("huge stake capped to MaxStake"), Rules::ComputeStakeAmount(MAX_int32, 1.0f, Cfg), Cfg.MaxStake);

        {
            FMythicDeathStakeConfig Greedy = Cfg;
            Greedy.StakeFractionOfGold = 1.0f;
            Greedy.DangerScaleMax = 5.0f;
            Greedy.MinStake = 0;
            TestEqual(TEXT("cap applies before a large purse can overflow int32"),
                      Rules::ComputeStakeAmount(MAX_int32, 1.0f, Greedy), Greedy.MaxStake);
            TestEqual(TEXT("100% fraction × 5x danger still ≤ carried gold"),
                      Rules::ComputeStakeAmount(300, 1.0f, Greedy), 300);
        }

        {
            FMythicDeathStakeConfig Off = Cfg;
            Off.StakeFractionOfGold = 0.0f;
            TestEqual(TEXT("0 fraction → 0 stake"), Rules::ComputeStakeAmount(1000, 1.0f, Off), 0);
        }
    }

    return true;
}

namespace {
class FRunStakeRecovery final : public IAutomationLatentCommand {
    FAutomationTestBase &Test;
    TStrongObjectPtr<UGameInstance> Game;
    double Deadline = FPlatformTime::Seconds() + 30.;
    FMythicEntityId Expiring;
    TWeakObjectPtr<UMythicHarvestRewardEscrowComponent> OwnerEscrow;

    AMythicPlayerController *Join(UWorld &World, UMythicSessionPartySubsystem &Party) {
        auto *Controller = World.SpawnActor<AMythicPlayerController>(World.GetAuthGameMode()->PlayerControllerClass);
        if (!Controller) return nullptr;
        auto *Player = Controller->GetPlayerState<AMythicPlayerState>();
        if (!Player) {
            Player = World.SpawnActor<AMythicPlayerState>();
            if (!Player) return nullptr;
            Controller->PlayerState = Player;
            Player->SetOwner(Controller);
        }
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        ACharacter *Pawn = World.SpawnActor<ACharacter>(ACharacter::StaticClass(), FTransform::Identity, Params);
        if (!Pawn) return nullptr;
        Controller->Possess(Pawn);
        Player->AuthoritySetPersistentEntityId(FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid()));
        Player->SetPersistentCharacterId(FGuid::NewGuid().ToString(EGuidFormats::Digits));
        auto *Inventory = Controller->GetInventoryComponent();
        if (!Inventory || !Inventory->InventoryProfile) return nullptr;
        Inventory->InitializeSlots();
        Party.RegisterController(Controller);
        return Party.IsReadyController(Controller) && Inventory->GetNumSlots() ? Controller : nullptr;
    }

    bool HasStone(const FMythicEntityId &Receipt) const {
        const auto *Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
        return Living && Living->GetSites()->Find(Receipt);
    }

    void Exercise(UWorld &World) {
        const auto *Items = GetDefault<UMythicLootSettings>();
        const double Lifetime = Items->DeathStake.GravestoneLifetimeSeconds;
        auto *Gold = Items->GetCurrencyItemDefinition();
        if (!Test.TestTrue(TEXT("the shipped purse and marker are ready"),
                           Gold && Gold->StackSizeMax > Items->DeathStake.MinStake && Lifetime > 0. && Items->DeathStake.Stone.Get())) return;
        if (!Test.TestTrue(TEXT("authority world starts"), World.SetGameMode(FURL()))) return;
        World.InitializeActorsForPlay(FURL());
        auto *State = World.GetGameState<AMythicGameState>();
        auto *Clock = World.GetSubsystem<UMythicClockSubsystem>();
        auto *Party = World.GetSubsystem<UMythicSessionPartySubsystem>();
        if (!Test.TestTrue(TEXT("the server owns session rules, Clock and party"), State && Clock && Party)) return;
        Clock->Restore(0., true);
        auto *Owner = Join(World, *Party);
        auto *Guest = Join(World, *Party);
        if (!Test.TestTrue(TEXT("two players have real carried inventories"), Owner && Guest)) return;
        auto *Escrow = Owner->GetPlayerState<AMythicPlayerState>()->GetHarvestRewardEscrow();
        const auto StoneAt = [&World](const FMythicEntityId &Id) {
            return World.GetSubsystem<UMythicLivingWorldSubsystem>()->GetSites()->Find(Id)->Pose.GetLocation();
        };
        const auto Balance = [&] { return UMythicInventoryComponent::CountCarriedCurrency(*Owner, *Gold); };
        const auto Change = [&](int32 Delta) { return UMythicInventoryComponent::TryChangeCarriedCurrency(*Owner, *Gold, Delta); };
        const int32 GuestBefore = Guest->GetCarriedCurrency();
        const int32 Start = Items->DeathStake.MinStake;
        if (!Test.TestTrue(TEXT("the factory supplies a real purse"), Escrow && Start > 0 && Change(Start))) return;
        const int32 Initial = Balance();

        const UMythicItemInstance *Coin = nullptr;
        for (auto *Inventory : Owner->GetInventoryView()) {
            if (!Inventory || Inventory->GetOwner() != Owner) continue;
            for (const auto &Slot : Inventory->GetAllSlots()) {
                auto *Item = Slot.SlottedItemInstance.Get();
                if (Item && Item->GetItemDefinition() == Gold) Coin = Item;
            }
        }
        if (!Test.TestNotNull(TEXT("the granting stack exists"), Coin)) return;
        const FMythicItemCharge Costs[] = {{Gold, Initial}, {Gold, 1, Coin}};
        if (!Test.TestFalse(TEXT("two prices cannot spend the same coin"), UMythicInventoryComponent::TrySpendItems(*Owner, Costs, true))
            || !Test.TestEqual(TEXT("an uncovered price keeps the purse intact"), Balance(), Initial)
            || !Change(1)
            || !Test.TestTrue(TEXT("the exact source takes priority"), UMythicInventoryComponent::TrySpendItems(*Owner, Costs, false))
            || !Test.TestEqual(TEXT("a preview leaves every coin in place"), Balance(), Initial + 1)
            || !Test.TestTrue(TEXT("both costs commit together"), UMythicInventoryComponent::TrySpendItems(*Owner, Costs, true))
            || !Test.TestEqual(TEXT("the granting stack and carried cost both paid"), Balance(), 0)
            || !Change(Initial)) return;
        FMythicEntityId Receipt;
        if (!Test.TestTrue(TEXT("a death reserves carried gold"), Escrow->ReserveDeathStake(FTransform::Identity, &Receipt)
                          && Receipt.IsValid())) return;
        const int32 Amount = Initial - Balance();
        if (!Test.TestTrue(TEXT("the stone covers exactly the debit"), HasStone(Receipt) && Amount > 0 && Amount < Gold->StackSizeMax)) return;

        State->AuthoritySetSessionRule(SESSION_RULE_PVP, 1.f, nullptr);
        if (!Test.TestTrue(TEXT("strangers cannot redeem a visible marker"), !Escrow->TryRecoverStake(Receipt, *Guest)
                && HasStone(Receipt) && Balance() == Initial - Amount)) return;
        auto &Sites = *World.GetSubsystem<UMythicLivingWorldSubsystem>()->GetSites();
        if (!Test.TestTrue(TEXT("the stone stands in the world"),
            Sites.Show(World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager(), Receipt))) return;
        const auto Subject = World.GetSubsystem<UMythicNpcReplicationSubsystem>()->Find(Sites.FindView(Receipt))->Frame.Instance;
        const auto Offers = [&](AMythicPlayerController *Viewer, const UMythicContextActionDefinition *Action) {
            TArray<FMythicContextActionOffer> Found;
            IMythicContextActionProvider::Execute_GatherContextActions(Escrow, Viewer, Subject, Found);
            return Found.Num() == 1 && Found[0].Definition == Action;
        };
        const auto *Recover = Items->DeathStake.RecoverAction.Get();
        const auto *Read = Items->DeathStake.ReadAction.Get();
        Test.TestTrue(TEXT("the owner can recover and a stranger can read"), Offers(Owner, Recover) && Offers(Guest, Read));
        Owner->PlayerState->SetPlayerName(TEXT("Wren"));
        const TStrongObjectPtr<UMythicCurrencyWalletNoticeListener> Notices(NewObject<UMythicCurrencyWalletNoticeListener>(Game.Get()));
        Notices->Bind(Guest);
        FGameplayTag Failure;
        Test.TestTrue(TEXT("the epitaph names the owner"),
            IMythicContextActionProvider::Execute_ExecuteContextAction(Escrow, Guest, Subject, Read->ActionTag, 0, Failure)
            && Notices->LastNotice.Text.ToString().Contains(TEXT("Wren")));

        State->AuthoritySetSessionRule(SESSION_RULE_PVP, 0.f, nullptr);
        State->AuthoritySetSessionRule(SESSION_RULE_SHAREDPARTY, 1.f, nullptr);
        Test.TestTrue(TEXT("a party member can recover too"), Offers(Guest, Recover));

        const int32 BeforeFill = Balance();
        for (int32 Index = 0; Index < Owner->GetInventoryComponent()->GetNumSlots(); ++Index) {
            if (!Change(Gold->StackSizeMax)) break;
        }
        if (Balance() == BeforeFill || !Change(-1)) {
            Test.AddError(TEXT("the shipped inventory did not accept the full-purse setup"));
            return;
        }
        const int32 Full = Balance();
        if (!Test.TestTrue(TEXT("one free coin of capacity cannot accept a partial stake"),
                           !Escrow->TryRecoverStake(Receipt, *Guest) && HasStone(Receipt) && Balance() == Full && Guest->GetCarriedCurrency() == GuestBefore)) return;
        if (!Test.TestTrue(TEXT("room becomes available"), Change(BeforeFill - Full))) return;

        Clock->Restore(Lifetime / 2., true);
        const FVector Approach = FVector::ForwardVector * Owner->GetPawn()->GetSimpleCollisionHalfHeight();
        Escrow->MoveDeathStake(Owner->GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId(), Approach);
        if (!Test.TestTrue(TEXT("only the exact receipt can move the marker"), HasStone(Receipt) && StoneAt(Receipt).IsZero())) return;
        Escrow->MoveDeathStake(Receipt, Approach);
        if (!Test.TestTrue(TEXT("moving the stone keeps the original debit"),
                HasStone(Receipt) && StoneAt(Receipt).Equals(Approach) && Balance() == Initial - Amount)) return;
        Party->UnregisterController(Owner);
        if (!Test.TestFalse(TEXT("a departed owner has no live marker"), HasStone(Receipt))) return;
        auto *Save = NewObject<UMythicSaveGame>();
        TArray<uint8> Bytes;
        if (!Test.TestTrue(TEXT("currency and reservation enter one checked character archive"),
            FSerializedCharacterData::Serialize(Owner, Save->CharacterData)
            && Save->CaptureArchive(Bytes) && UMythicSaveGame::SealFrame(Bytes, {}))) return;
        auto *Loaded = UMythicSaveGame::ReadFrame(Bytes);
        if (!Test.TestTrue(TEXT("the real archive carries the entire stake"), Loaded
            && Loaded->CharacterData.HarvestItemEscrow.Stakes.Num() == 1
            && Loaded->CharacterData.HarvestItemEscrow.Stakes[0].Receipt == Receipt
            && Loaded->CharacterData.HarvestItemEscrow.Stakes[0].Site.GetLocation().Equals(Approach)
            && Loaded->CharacterData.HarvestItemEscrow.Stakes[0].Amount == Amount
            && Loaded->CharacterData.HarvestItemEscrow.Stakes[0].Remaining == Lifetime / 2.)) return;
        FName Diagnostic;
        const auto &Snapshot = Loaded->CharacterData.HarvestItemEscrow;
        auto Duplicate = Snapshot;
        auto &Expired = Duplicate.Stakes[0];
        Expired.Remaining = 0.;
        Expired.ExpiryRevision = Duplicate.EscrowRevision;
        auto Copy = Expired;
        Copy.Receipt = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::Runtime, FGuid::NewGuid());
        Duplicate.Stakes.Add(Copy);
        Test.TestFalse(TEXT("two different receipts cannot share an expiry revision"),
                       FMythicHarvestItemEscrowSaveV1::Validate(Duplicate, Diagnostic));
        auto *Stranger = Guest->GetPlayerState<AMythicPlayerState>()->GetHarvestRewardEscrow();
        Test.TestFalse(TEXT("a different character cannot adopt the receipt"), Stranger->RestoreSaveSnapshot(Snapshot, Diagnostic));
        Clock->Restore(Lifetime + Lifetime, true);
        if (!Test.TestTrue(TEXT("disconnected time does not spend the remaining lifetime"),
                           FSerializedCharacterData::Deserialize(Owner, Loaded->CharacterData) && !HasStone(Receipt))) return;
        Party->RegisterController(Owner);
        if (!Test.TestTrue(TEXT("the owner presents the saved stake on rejoin"), HasStone(Receipt))) return;
        Test.TestTrue(TEXT("an ally completes the return"), Escrow->TryRecoverStake(Receipt, *Guest) && !HasStone(Receipt));
        Test.TestFalse(TEXT("a simultaneous request cannot redeem the same stone"), Escrow->TryRecoverStake(Receipt, *Owner));
        Test.TestEqual(TEXT("the original recipient is paid once"), Balance(), Initial);
        Test.TestEqual(TEXT("the opener is never paid"), Guest->GetCarriedCurrency(), GuestBefore);
        if (!Test.TestTrue(TEXT("the next death has its own receipt"), Escrow->ReserveDeathStake(FTransform::Identity, &Receipt)
                && HasStone(Receipt))) return;
        Test.TestTrue(TEXT("the owner recovers alone"), Escrow->TryRecoverStake(Receipt, *Owner));
        Test.TestEqual(TEXT("owner recovery restores the same purse"), Balance(), Initial);
        if (!Test.TestTrue(TEXT("another stake can expire independently"), Escrow->ReserveDeathStake(FTransform::Identity, &Expiring))) return;
        OwnerEscrow = Escrow;
        Test.TestTrue(TEXT("a pending stake has a marker"), HasStone(Expiring));
        Clock->Restore(Clock->GetWorldTime() + Lifetime);
    }

public:
    explicit FRunStakeRecovery(FAutomationTestBase &InTest) : Test(InTest), Game(NewObject<UGameInstance>(GEngine)) {
        Game->InitializeStandalone();
    }
    virtual bool Update() override {
        if (!Expiring.IsValid()) {
            auto *Registry = Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
            auto *Catalog = Game->GetSubsystem<UItemizationSubsystem>();
            if (Registry && Registry->IsActiveRulesetReady() && Catalog && Catalog->AreItemCreationClosuresPrewarmed()) {
                Exercise(*Game->GetWorld());
                if (Expiring.IsValid()) return false;
            } else if (FPlatformTime::Seconds() < Deadline) {
                return false;
            } else {
                Test.AddError(TEXT("the shipped wallet did not finish loading"));
            }
        } else {
            Game->GetWorld()->Tick(LEVELTICK_All, 0.f);
            if (HasStone(Expiring) && FPlatformTime::Seconds() < Deadline) return false;
            Test.TestFalse(TEXT("the Clock removes the marker at expiry"), HasStone(Expiring));
            Test.TestTrue(TEXT("the expired receipt awaits durable settlement"), OwnerEscrow.IsValid() && OwnerEscrow->NeedsStakeRetry());
        }
        DestroyOwnedAbilityTestWorld(Game.Get());
        return true;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGravestoneClockTest, "Mythic.Death.GravestoneClock",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGravestoneClockTest::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(FRunStakeRecovery(*this));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStakeSettlementTest, "Mythic.Death.StakeSettlement",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStakeSettlementTest::RunTest(const FString &) {
    const auto *Settings = GetDefault<UMythicLootSettings>();
    const int32 Amount = Settings->DeathStake.MinStake;
    const auto Recipient = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    FMythicFactionId Holder;
    Holder.Index = 0;
    FMythicPlayerResourceDeltas Live;
    TestFalse(TEXT("a cell without a holder retains its receipt"), Live.Settle(Recipient, 1, Amount, {}, 0, 0));
    TestFalse(TEXT("wealth waits for the next world save"), Live.Settle(Recipient, 1, Amount, Holder, 0, 0));
    TestFalse(TEXT("a retry before publication is still pending"), Live.Settle(Recipient, 1, Amount, Holder, 1, 0));

    FMythicPlayerResourceDeltas::FCheckpoint Snapshot;
    Live.Capture(Snapshot);
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes, true);
    Snapshot.Serialize(Writer);
    if (!TestFalse(TEXT("the pending transfer saves"), Writer.IsError())) return false;
    FMythicPlayerResourceDeltas::FCheckpoint Restored;
    FMemoryReader Reader(Bytes, true);
    Restored.Serialize(Reader);
    if (!TestTrue(TEXT("the complete transfer and receipt restore"), !Reader.IsError() && Reader.AtEnd())) return false;
    FMythicPlayerResourceDeltas Reloaded;
    Reloaded.Install(Restored);
    TestFalse(TEXT("a named save cannot retire a receipt"), Reloaded.Settle(Recipient, 1, Amount, Holder, 1, 0));
    TestTrue(TEXT("reload confirms a published transfer after a change of governor"), Reloaded.Settle(Recipient, 1, Amount, {}, 1, 1));
    FMythicResourceStock Wealth;
    Reloaded.Apply(Holder, Wealth, Amount, Amount + Amount);
    Reloaded.Apply(Holder, Wealth, Amount, Amount + Amount);
    TestEqual(TEXT("the holder receives the amount exactly once"), Wealth.Wealth, static_cast<float>(Amount));
    return true;
}

#endif
