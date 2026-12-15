#include "World/Harvesting/MythicHarvestRewardEscrowComponent.h"

#include "Engine/World.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GameFramework/Pawn.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/MythicLootSettings.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicSessionPartySubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicPlayerGravestone.h"
#include "World/Harvesting/MythicHarvestRewardOutboxSubsystem.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
constexpr int32 LastStakeDangerTier = static_cast<int32>(EMythicDangerTier::COUNT) - 1;
static_assert(LastStakeDangerTier > 0);

UMythicLivingWorldSubsystem *StakeEconomy(UWorld *World) {
    return UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
}

float StakeDanger(const UMythicLivingWorldSubsystem *Living, const FVector &Place) {
    const auto *Grid = Living ? Living->GetTerritoryGrid() : nullptr;
    if (!Grid) return 0.f;
    return static_cast<float>(Grid->GetCellDangerTier(Grid->WorldToCell(Place))) / LastStakeDangerTier;
}
}

FMythicReservedCurrency UMythicHarvestRewardEscrowComponent::FLiveStake::Snapshot(double Now) const {
    FMythicReservedCurrency Copy = Reservation;
    if (Deadline > 0.) Copy.Remaining = FMath::Max(0., Deadline - Now);
    return Copy;
}

AMythicPlayerController *UMythicHarvestRewardEscrowComponent::ReadyRecipient() const {
    const auto *Player = Cast<AMythicPlayerState>(GetOwner());
    auto *Controller = Player ? Cast<AMythicPlayerController>(Player->GetPlayerController()) : nullptr;
    const auto *Party = GetWorld() ? GetWorld()->GetSubsystem<UMythicSessionPartySubsystem>() : nullptr;
    return Party && Party->IsReadyController(Controller) && Controller->PlayerState == Player ? Controller : nullptr;
}

bool UMythicHarvestRewardEscrowComponent::PresentStake(FLiveStake &Stake, AMythicPlayerState &Player) {
    UClass *MarkerClass = GetDefault<UMythicLootSettings>()->GravestoneClass.Get();
    if (!MarkerClass || MarkerClass->HasAnyClassFlags(CLASS_Abstract)) return false;
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto *Marker = GetWorld()->SpawnActor<AMythicPlayerGravestone>(MarkerClass, Stake.Reservation.Site, Params);
    if (!Marker) return false;
    Stake.Stone = Marker;
    Marker->ShowStake(*this, FText::FromString(Player.GetPlayerName()));
    return Stake.Stone.IsValid();
}

bool UMythicHarvestRewardEscrowComponent::ReserveDeathStake(const FTransform &Site, FMythicEntityId *Receipt) {
    if (Receipt) Receipt->Reset();
    auto *Recipient = ReadyRecipient();
    if (!Recipient || HasOpenMutation() || !Site.IsValid() || EscrowRevision == MAX_uint64
        || Stakes.Num() >= GetConfiguredMaximumRows()) return false;
    auto *Player = Recipient->GetPlayerState<AMythicPlayerState>();
    const auto *Harvest = GetWorld()->GetSubsystem<UMythicHarvestWorldSubsystem>();
    auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    const auto *Items = GetDefault<UMythicLootSettings>();
    auto *Coin = Items->GetCurrencyItemDefinition();
    if (!Player || !Harvest || !Harvest->GetWorldEpoch().IsValid() || !Clock || !Coin) return false;

    FLiveStake Stake;
    auto &Row = Stake.Reservation;
    Row.Receipt = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::Runtime, FGuid::NewGuid());
    Row.Recipient = Player->GetPersistentEntityId();
    Row.WorldEpoch = Harvest->GetWorldEpoch();
    Row.Site = Site;
    Row.Remaining = Items->DeathStake.GravestoneLifetimeSeconds;
    if (!FMath::IsFinite(Row.Remaining) || Row.Remaining < 0.) return false;
    Row.bExpires = Row.Remaining > 0.;
    if (Row.bExpires) Stake.Deadline = Clock->GetWorldTime() + Row.Remaining;
    Row.Amount = FMythicDeathStakeRules::ComputeStakeAmount(
        UMythicInventoryComponent::CountCarriedCurrency(*Recipient, *Coin),
        StakeDanger(StakeEconomy(GetWorld()), Site.GetLocation()), Items->DeathStake);

    {
        TGuardValue<bool> Changing(bChangingStake, true);
        if (!PresentStake(Stake, *Player)) return false;
        if (Row.Amount && !UMythicInventoryComponent::TryChangeCarriedCurrency(*Recipient, *Coin, -Row.Amount)) {
            if (auto *Marker = Stake.Stone.Get()) Marker->Destroy();
            return false;
        }
        if (Receipt) *Receipt = Row.Receipt;
        Stakes.Add(MoveTemp(Stake));
        bStakesOnline = true;
        ++EscrowRevision;
    }
    ScheduleStakes();
    WriteStakes();
    return true;
}

void UMythicHarvestRewardEscrowComponent::MoveDeathStake(const FMythicEntityId &Receipt, const FVector &Location) {
    auto *Player = Cast<AMythicPlayerState>(GetOwner());
    if (!Player || !Player->HasAuthority() || !bStakesOnline || HasOpenMutation() || EscrowRevision == MAX_uint64
        || !Receipt.IsValid() || Location.ContainsNaN()) return;
    auto *Stake = Stakes.FindByPredicate([&Receipt](const FLiveStake &Entry) { return Entry.Reservation.Receipt == Receipt; });
    if (!Stake || Stake->Reservation.Site.GetLocation().Equals(Location)) return;

    {
        TGuardValue<bool> Changing(bChangingStake, true);
        // The marker sleeps after its first update. Replace it without restarting expiry or charging again.
        FLiveStake Moved = *Stake;
        Moved.Reservation.Site.SetLocation(Location);
        if (!PresentStake(Moved, *Player)) return;
        if (auto *Old = Stake->Stone.Get()) Old->Destroy();
        *Stake = MoveTemp(Moved);
        ++EscrowRevision;
    }
    WriteStakes();
}

bool UMythicHarvestRewardEscrowComponent::TryRecoverStake(AMythicPlayerGravestone &Stone, AMythicPlayerController &Opener) {
    if (!bStakesOnline || HasOpenMutation() || !IsValid(&Stone) || EscrowRevision == MAX_uint64) return false;
    auto *Recipient = ReadyRecipient();
    const auto *Party = GetWorld()->GetSubsystem<UMythicSessionPartySubsystem>();
    if (!Recipient || !Party || !Party->IsReadyController(&Opener)) return false;
    const auto *Player = Recipient->GetPlayerState<AMythicPlayerState>();
    const auto *Interactor = Opener.GetPlayerState<AMythicPlayerState>();
    const auto *Harvest = GetWorld()->GetSubsystem<UMythicHarvestWorldSubsystem>();
    const int32 Index = Stakes.IndexOfByPredicate([&Stone](const FLiveStake &Row) { return Row.Stone.Get() == &Stone; });
    if (Index == INDEX_NONE || !Harvest || !Player || !Interactor) return false;
    const auto &Stake = Stakes[Index];
    if (Stake.Reservation.Recipient != Player->GetPersistentEntityId() || Stake.Reservation.WorldEpoch != Harvest->GetWorldEpoch()
        || Stake.Snapshot(UMythicClockSubsystem::Now(*GetWorld())).IsExpired()) return false;
    const bool bOwner = Recipient == &Opener;
    const bool bAlly = !bOwner && UMythicCombatRelationshipLibrary::IsAbilityPartyMember(Player, Interactor);
    const APawn *Pawn = Opener.GetPawn();
    if (!Pawn || Pawn->GetController() != &Opener || !FMythicDeathStakeRules::CanRecover(bOwner, bAlly, Stone.IsActorInRange(Pawn))) {
        return false;
    }

    const int32 Amount = Stake.Reservation.Amount;
    auto *Coin = GetDefault<UMythicLootSettings>()->GetCurrencyItemDefinition();
    {
        // Stack callbacks may reenter recovery or request a save.
        TGuardValue<bool> Changing(bChangingStake, true);
        if (Amount && (!Coin || !UMythicInventoryComponent::TryChangeCarriedCurrency(*Recipient, *Coin, Amount))) return false;
        Stakes.RemoveAtSwap(Index, 1, EAllowShrinking::No);
        ++EscrowRevision;
    }
    ScheduleStakes();
    WriteStakes();
    if (IsValid(&Stone)) Stone.FinishRecovery(Opener);
    if (Amount && IsValid(Recipient)) Recipient->NotifyItemAcquired(Coin, Amount);
    return true;
}

void UMythicHarvestRewardEscrowComponent::WriteStakes() {
    if (auto *Outbox = GetWorld()->GetSubsystem<UMythicHarvestRewardOutboxSubsystem>()) {
        Outbox->RequestEscrowSave(*CastChecked<AMythicPlayerState>(GetOwner()));
    }
}

void UMythicHarvestRewardEscrowComponent::SetStakesOnline(bool bOnline) {
    if (bChangingStake || bOnline == bStakesOnline) return;
    if (bOnline && !ReadyRecipient()) return;
    bStakesOnline = bOnline;
    if (bOnline) {
        ServiceStakes();
        return;
    }

    TGuardValue<bool> Changing(bChangingStake, true);
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    for (auto &Stake : Stakes) {
        Stake.Reservation = Stake.Snapshot(Now);
        Stake.Deadline = 0.;
        if (auto *Marker = Stake.Stone.Get()) Marker->Destroy();
        Stake.Stone.Reset();
    }
    ScheduleStakes();
}

void UMythicHarvestRewardEscrowComponent::EndPlay(const EEndPlayReason::Type Reason) {
    SetStakesOnline(false);
    Super::EndPlay(Reason);
}

void UMythicHarvestRewardEscrowComponent::RestoreStakes(const FMythicHarvestItemEscrowSaveV1 &Snapshot) {
    SetStakesOnline(false);
    Stakes.Reset(Snapshot.Stakes.Num());
    for (const auto &Row : Snapshot.Stakes) {
        auto &Stake = Stakes.AddDefaulted_GetRef();
        Stake.Reservation = Row;
    }
    if (!Stakes.IsEmpty()) SetStakesOnline(true);
}

void UMythicHarvestRewardEscrowComponent::ScheduleStakes() {
    auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock) return;
    if (StakeDeadline) Clock->Cancel(StakeDeadline);
    StakeDeadline = 0;
    if (!bStakesOnline) return;
    double Next = 0.;
    for (const auto &Stake : Stakes) {
        if (Stake.Deadline > 0. && (!Next || Stake.Deadline < Next)) Next = Stake.Deadline;
    }
    if (Next > 0.) StakeDeadline = Clock->ScheduleAt(Next, FSimpleDelegate::CreateUObject(this, &ThisClass::ServiceStakes));
}

void UMythicHarvestRewardEscrowComponent::ServiceStakes() {
    if (HasOpenMutation() || !bStakesOnline) return;
    auto *Recipient = ReadyRecipient();
    const auto *Harvest = GetWorld()->GetSubsystem<UMythicHarvestWorldSubsystem>();
    if (!Recipient || !Harvest) return;
    auto *Player = Recipient->GetPlayerState<AMythicPlayerState>();
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    const uint64 Before = EscrowRevision;
    {
        TGuardValue<bool> Changing(bChangingStake, true);
        bRetryStakes = false;
        for (int32 Index = Stakes.Num() - 1; Index >= 0; --Index) {
            auto &Stake = Stakes[Index];
            auto &Row = Stake.Reservation;
            if (Row.WorldEpoch != Harvest->GetWorldEpoch() || Row.Recipient != Player->GetPersistentEntityId()) continue;
            if (Row.bExpires && !Stake.Deadline && Row.Remaining > 0.) Stake.Deadline = Now + Row.Remaining;
            if (!Row.bExpires || Stake.Deadline > Now) {
                if (!Stake.Stone.IsValid() && !PresentStake(Stake, *Player)) bRetryStakes = true;
                continue;
            }
            if (auto *Marker = Stake.Stone.Get()) Marker->Destroy();
            Stake.Stone.Reset();
            Stake.Deadline = 0.;
            Row.Remaining = 0.;
            if (EscrowRevision == MAX_uint64) continue;
            if (!Row.Amount) {
                Stakes.RemoveAtSwap(Index, 1, EAllowShrinking::No);
                ++EscrowRevision;
                continue;
            }
            if (!Row.ExpiryRevision) Row.ExpiryRevision = ++EscrowRevision;
            bRetryStakes = true;
        }
    }
    ScheduleStakes();
    if (EscrowRevision != Before) WriteStakes();
}

void UMythicHarvestRewardEscrowComponent::RetryExpiredStakes() {
    if (!NeedsStakeRetry() || HasOpenMutation() || !ReadyRecipient()) return;
    auto *Living = StakeEconomy(GetWorld());
    const auto *Harvest = GetWorld()->GetSubsystem<UMythicHarvestWorldSubsystem>();
    if (!Living || !Harvest) return;

    // Settling in order lets the world remember only the last revision per character.
    int32 Oldest = INDEX_NONE;
    for (int32 Index = 0; Index < Stakes.Num(); ++Index) {
        const auto &Row = Stakes[Index].Reservation;
        if (Row.WorldEpoch != Harvest->GetWorldEpoch() || !Row.ExpiryRevision) continue;
        if (Oldest == INDEX_NONE || Row.ExpiryRevision < Stakes[Oldest].Reservation.ExpiryRevision) Oldest = Index;
    }
    if (Oldest != INDEX_NONE && EscrowRevision < MAX_uint64) {
        const auto &Row = Stakes[Oldest].Reservation;
        if (DurableEscrowRevision < Row.ExpiryRevision
            || !Living->SettleExpiredStake(Row.Recipient, Row.ExpiryRevision, Row.Site.GetLocation(), Row.Amount)) return;
        Stakes.RemoveAtSwap(Oldest, 1, EAllowShrinking::No);
        ++EscrowRevision;
    }
    ServiceStakes();
}
