#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Tests/Death/MythicStakeProbe.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GameFramework/Pawn.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameModes/MythicTags_Session.h"
#include "HAL/FileManager.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicEntityActionGrantComponent.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/MythicLootSettings.h"
#include "Mythic.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicSessionPartySubsystem.h"
#include "Replication/MythicNpcReplication.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Harvesting/MythicHarvestRewardEscrowComponent.h"
#include "World/Harvesting/MythicHarvestRewardOutboxSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Sites/MythicWorldSites.h"

namespace {
bool CanRecoverStake(const APlayerController &Player) {
    const APawn *Pawn = Player.GetPawn();
    const auto *Life = UMythicLifeComponent::FindHealthComponent(Pawn);
    return Pawn && Life && Pawn->GetController() == &Player && !Life->IsDowned() && !Life->IsDead() && Life->GetHealth() > 0.f;
}

/** The gravestone this machine shows, if any. */
const FMythicNpcView *FindStakeStone(const UWorld &World) {
    const FName Stone = FName(*GetDefault<UMythicLootSettings>()->DeathStake.Stone.GetAssetName());
    for (const auto &[Entity, View] : World.GetSubsystem<UMythicNpcReplicationSubsystem>()->GetViews()) {
        if (View.Frame.PublicIdentity == Stone) return &View;
    }
    return nullptr;
}

bool FindSettlementSite(UWorld &World, FVector &Site) {
    const auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!Living) return false;
    const auto *Grid = Living->GetTerritoryGrid();
    const auto *Factions = Living->GetFactionDatabase();
    if (!Grid || !Factions) return false;
    for (int32 Y = 0; Y < Grid->GetHeight(); ++Y) {
        for (int32 X = 0; X < Grid->GetWidth(); ++X) {
            const FMythicCellCoord Cell(X, Y);
            const auto Holder = Grid->GetDominantFaction(Cell);
            if (!Holder.IsValid() || !Factions->HasEconomy(Holder)) continue;
            Site = Grid->CellToWorld(Cell);
            return true;
        }
    }
    return false;
}
}

void FMythicStakeProbe::Observe(APlayerController &Player, const FString &StopFile) {
    auto *PC = Cast<AMythicPlayerController>(&Player);
    auto *Gold = GetDefault<UMythicLootSettings>()->GetCurrencyItemDefinition();
    if (!PC || !Gold) return;
    const auto *Stone = FindStakeStone(*PC->GetWorld());
    const int32 Coins = UMythicInventoryComponent::CountCarriedCurrency(*PC, *Gold);
    const bool bVisible = Stone != nullptr;
    if (LastBalance != Coins || bMarker != bVisible) {
        LastBalance = Coins;
        bMarker = bVisible;
        UE_LOG(Myth, Display, TEXT("MythicStakeQA purse player=%d balance=%d stone=%d"),
               PC->PlayerState->GetPlayerId(), Coins, bMarker);
    }
    if (!bOpened && Stone && CanRecoverStake(*PC)
        && IFileManager::Get().FileExists(*(StopFile + TEXT(".open")))) {
        const auto Action = GetDefault<UMythicLootSettings>()->DeathStake.RecoverAction->ActionTag;
        FMythicReplicatedContextActionGrant Offer;
        if (!PC->GetPlayerState<AMythicPlayerState>()->GetEntityActionGrantComponent()->FindActionGrant(Stone->Frame.Instance, Action, Offer)) {
            PC->ServerRequestContextActionOfferRefresh(Stone->Frame.Instance);
            return;
        }
        bOpened = true;
        UE_LOG(Myth, Display, TEXT("MythicStakeQA opening player=%d"), PC->PlayerState->GetPlayerId());
        // Both requests must leave before the first reply arrives.
        PC->ServerExecuteContextAction(Stone->Frame.Instance, Action, Offer.OfferRevision);
        PC->ServerExecuteContextAction(Stone->Frame.Instance, Action, Offer.OfferRevision);
    }
}

bool FMythicStakeProbe::Poll(UWorld &World, TConstArrayView<APlayerController *> Players, const FString &StopFile) {
    if (!Started()) Start = FPlatformTime::Seconds();
    const auto Finish = [&](bool Passed) {
        UE_LOG(Myth, Display, TEXT("MythicStakeQA authority dedicated=%d phase=%d passed=%d elapsed_ms=%.3f"),
               World.IsNetMode(NM_DedicatedServer), int32(Phase), Passed, (FPlatformTime::Seconds() - Start) * 1000.);
        return true;
    };
    auto *Party = World.GetSubsystem<UMythicSessionPartySubsystem>();
    auto *State = World.GetGameState<AMythicGameState>();
    const auto *Items = GetDefault<UMythicLootSettings>();
    auto *Gold = Items->GetCurrencyItemDefinition();
    auto *Clock = World.GetSubsystem<UMythicClockSubsystem>();
    if (!Party || !State || !Gold || !Clock) return Finish(false);
    AMythicPlayerController *Owner = nullptr;
    AMythicPlayerController *Helper = nullptr;
    for (auto *Player : Players) {
        if (Player->IsLocalPlayerController()) continue;
        auto *PC = Cast<AMythicPlayerController>(Player);
        if (!PC || !Party->IsReadyController(PC)) continue;
        if (!CanRecoverStake(*PC)) {
            UE_LOG(Myth, Display, TEXT("MythicStakeQA incapacitated player=%d pawn=%s phase=%d"),
                PC->PlayerState->GetPlayerId(), *GetNameSafe(PC->GetPawn()), int32(Phase));
            return Finish(false);
        }
        if (PC->PlayerState->GetPlayerId() == HelperId || (Phase == EPhase::Begin && Owner)) Helper = PC;
        else Owner = PC;
    }
    const auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto HasStone = [&] { return Receipt.IsValid() && Living && Living->GetSites()->Find(Receipt); };
    // The owner disconnects once. Losing a required pawn cannot count as a successful interaction.
    if (Started() && (!Helper || (!Owner && Phase != EPhase::Disconnect && Phase != EPhase::Rejoin))) return Finish(false);
    if (Phase == EPhase::Disconnect && Helper && !Owner && !HasStone()) {
        Phase = EPhase::Rejoin;
        UE_LOG(Myth, Display, TEXT("MythicStakeQA offline"));
    }
    if (!Owner || !Helper) return false;
    auto *Player = Owner->GetPlayerState<AMythicPlayerState>();
    auto *Escrow = Player ? Player->GetHarvestRewardEscrow() : nullptr;
    if (!Escrow) return Finish(false);
    const auto Balance = [&] { return UMythicInventoryComponent::CountCarriedCurrency(*Owner, *Gold); };
    const auto Change = [&](int32 Delta) { return UMythicInventoryComponent::TryChangeCarriedCurrency(*Owner, *Gold, Delta); };
    const auto Reserve = [&](const FVector &Site) {
        if (Balance() != Initial || !Escrow->ReserveDeathStake(FTransform(Site), &Receipt)) return false;
        Reserved = Initial - Balance();
        return Reserved > 0;
    };

    if (Phase == EPhase::Begin) {
        Identity = Player->GetPersistentEntityId();
        HelperId = Helper->PlayerState->GetPlayerId();
        HelperBalance = Helper->GetCarriedCurrency();
        const int32 Seed = Items->DeathStake.MinStake;
        if (HasStone() || !Owner->GetInventoryComponent() || !Change(Seed + Seed)) return Finish(false);
        Initial = Balance();
        if (!Reserve(Helper->GetPawn()->GetActorLocation())) return Finish(false);
        if (!HasStone()) return Finish(false);
        State->AuthoritySetSessionRule(SESSION_RULE_PVP, 1.f, nullptr);
        if (Escrow->TryRecoverStake(Receipt, Helper->GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId()) || !HasStone() || Balance() != Initial - Reserved) return Finish(false);
        State->AuthoritySetSessionRule(SESSION_RULE_PVP, 0.f, nullptr);
        State->AuthoritySetSessionRule(SESSION_RULE_SHAREDPARTY, 1.f, nullptr);
        const int32 Before = Balance();
        for (int32 Batch = Gold->StackSizeMax; Batch; Batch /= 2) {
            for (int32 N = Owner->GetInventoryComponent()->GetNumSlots(); N > 0 && Change(Batch); --N) {}
        }
        if (Reserved <= 1 || Balance() == Before || !Change(-1)) return Finish(false);
        const int32 Full = Balance();
        if (Escrow->TryRecoverStake(Receipt, Helper->GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId()) || !HasStone() || Balance() != Full || !Change(Before - Full) || Balance() != Before) return Finish(false);
        UE_LOG(Myth, Display, TEXT("MythicStakeQA denied stranger and partial credit"));
        Phase = EPhase::Saved;
        return false;
    }
    if (Helper->GetCarriedCurrency() != HelperBalance || Player->GetPersistentEntityId() != Identity) return Finish(false);
    if (Escrow->HasUndurableMutation()) return false;
    const int32 OwnerId = Player->GetPlayerId();
    if (Phase == EPhase::Saved || Phase == EPhase::Rejoin) {
        FMythicHarvestItemEscrowSaveV1 Snapshot;
        FName Why;
        if (!Escrow->BuildSaveSnapshot(Snapshot, Why) || Snapshot.Stakes.Num() != 1 || Balance() != Initial - Reserved
            || Snapshot.Stakes[0].Amount != Reserved || Snapshot.Stakes[0].Receipt != Receipt || !HasStone()) return Finish(false);
        if (Phase == EPhase::Saved) {
            Phase = EPhase::Disconnect;
            UE_LOG(Myth, Display, TEXT("MythicStakeQA disconnect owner=%d helper=%d initial=%d balance=%d other=%d"),
                   OwnerId, HelperId, Initial, Balance(), HelperBalance);
        } else {
            Phase = EPhase::Ally;
            UE_LOG(Myth, Display, TEXT("MythicStakeQA restored owner=%d"), OwnerId);
        }
        return false;
    }
    if (Phase == EPhase::Ally || Phase == EPhase::Owner) {
        if (HasStone()) return false;
        if (Escrow->HasPendingStakes() || Balance() != Initial) return Finish(false);
        UE_LOG(Myth, Display, TEXT("MythicStakeQA returned by=%s balance=%d"),
               Phase == EPhase::Ally ? TEXT("ally") : TEXT("owner"), Balance());
        Phase = Phase == EPhase::Ally ? EPhase::OwnerRequest : EPhase::ExpireRequest;
    }
    if (Phase == EPhase::OwnerRequest && IFileManager::Get().FileExists(*(StopFile + TEXT(".owner")))) {
        if (!Reserve(Owner->GetPawn()->GetActorLocation())) return Finish(false);
        UE_LOG(Myth, Display, TEXT("MythicStakeQA retry balance=%d"), Balance());
        Phase = EPhase::Owner;
    }
    if (Phase == EPhase::ExpireRequest && IFileManager::Get().FileExists(*(StopFile + TEXT(".expire")))) {
        FVector Site;
        const double Lifetime = Items->DeathStake.GravestoneLifetimeSeconds;
        if (Lifetime <= 0. || !FindSettlementSite(World, Site) || !Reserve(Site)) return Finish(false);
        UE_LOG(Myth, Display, TEXT("MythicStakeQA expiring balance=%d"), Balance());
        Clock->Restore(Clock->GetWorldTime() + Lifetime);
        Phase = EPhase::Expiry;
        return false;
    }
    if (Phase != EPhase::Expiry && Phase != EPhase::Settlement) return false;
    auto *Saves = World.GetGameInstance()->GetSubsystem<UMythicSaveGameSubsystem>();
    if (!Saves) return Finish(false);
    if (Phase == EPhase::Expiry && !HasStone() && Escrow->NeedsStakeRetry()) {
        auto *Outbox = World.GetSubsystem<UMythicHarvestRewardOutboxSubsystem>();
        if (!Outbox) return Finish(false);
        Escrow->RetryExpiredStakes();
        Escrow->RetryExpiredStakes();
        if (Balance() != Initial - Reserved || !Escrow->HasPendingStakes()) return Finish(false);
        Settlement = Outbox->GetLastIssuedWorldSnapshotSequence() + 1;
        Phase = EPhase::Settlement;
    }
    if (Phase == EPhase::Settlement) {
        if (!Escrow->HasPendingStakes()) return Finish(!HasStone() && Balance() == Initial - Reserved);
        if (Saves->GetCoveredDeliverySequence(World) < Settlement && !Saves->GetInFlightSaveCount()) {
            FString Slot;
            if (!Saves->TryResolveAuthorityWorldSlot(World, Slot)) return Finish(false);
            Saves->SaveWorld(Slot);
        }
    }
    return false;
}
#endif
