#include "World/Clock/MythicClockSubsystem.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "Engine/World.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Misc/MemStack.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicClockSettings.h"
#include "World/Camping/MythicTags_Camping.h"

namespace {
using FPlayerThreat = UMythicCognitiveBrainSubsystem::FPlayerThreat;

bool ParticipatesInSleep(const APlayerState *Player) {
    return IsValid(Player) && !Player->IsActorBeingDestroyed() && !Player->IsInactive()
        && !Player->IsABot() && !Player->IsOnlyASpectator();
}

const FGameplayTagContainer &SleepBlockers() {
    static const FGameplayTagContainer Tags = FGameplayTagContainer::CreateFromArray(TArray<FGameplayTag>{
        GAS_STATE_DEAD, GAS_STATE_DYING, GAS_STATE_DOWNED, GAS_STATE_INCOMBAT, GAS_STATE_MOVING, GAS_STATE_SPRINTING
    });
    return Tags;
}

bool MaySleep(const AMythicPlayerState &Player) {
    const auto *Controller = Player.GetPlayerController();
    const auto *Avatar = Cast<AMythicCharacter_Player>(Player.GetPawn());
    const auto *ASC = Player.GetMythicAbilitySystemComponent();
    return ParticipatesInSleep(&Player) && Player.GetPersistentEntityId().IsValid()
        && IsValid(Controller) && Controller->PlayerState == &Player && IsValid(Avatar)
        && Controller->GetPawn() == Avatar && Avatar->GetCharacterMovement()->IsMovingOnGround()
        && Avatar->GetVelocity().IsNearlyZero() && IsValid(ASC) && ASC->GetAvatarActor() == Avatar
        && !ASC->HasAnyMatchingGameplayTags(SleepBlockers());
}
}

int32 UMythicClockSubsystem::NextLightHour() const {
    const float Hour = GetGameHour();
    return Hour >= Settings->DawnHour && Hour < Settings->DuskHour ? Settings->DuskHour : Settings->DawnHour;
}

bool UMythicClockSubsystem::SleepUntil(AMythicPlayerState &Player, int32 WakeHour) {
    const auto *State = GetWorld()->GetGameState();
    if (GetWorld()->GetNetMode() == NM_Client || !State || !Player.HasAuthority() || Player.GetWorld() != GetWorld()
        || !State->PlayerArray.Contains(&Player) || WakeHour < 0 || WakeHour >= ETimespan::TicksPerDay / ETimespan::TicksPerHour
        || !FMath::IsFinite(Settings->SleepSettleSeconds) || Settings->SleepSettleSeconds < 0. || !MaySleep(Player)) {
        return false;
    }

    auto *ASC = Player.GetMythicAbilitySystemComponent();
    if (ASC->HasMatchingGameplayTag(TAG_Status_Sleeping)) return false;
    FPlayerThreat Threat{Player.GetPersistentEntityId()};
    UMythicCognitiveBrainSubsystem::CheckPlayerThreats(*GetWorld(), MakeArrayView(&Threat, 1));
    if (Threat.bKnownToHostiles) return false;
    const FTimespan Now = GetTimespan();
    if (Now > FTimespan::MaxValue() - FTimespan::FromDays(1)) return false;
    const FTimespan WakeAt(Now.GetDays() + (WakeHour <= Now.GetHours()), WakeHour, 0, 0);
    const double Until = (WakeAt - Settings->CalendarStart).GetTotalDays() * Settings->DayLengthSeconds;
    if (!FMath::IsFinite(Until) || Until <= GetWorldTime()) return false;

    Sleepers.Add(FSleeper{&Player, Until});
    Player.OnPawnSet.AddUniqueDynamic(this, &ThisClass::OnSleeperPawnChanged);
    for (FGameplayTag Tag : SleepBlockers()) {
        ASC->RegisterGameplayTagEvent(Tag, EGameplayTagEventType::NewOrRemoved)
            .AddUObject(this, &ThisClass::OnSleepBlocked, TWeakObjectPtr<AMythicPlayerState>(&Player));
    }
    ASC->AddLooseGameplayTag(TAG_Status_Sleeping, 1, EGameplayTagReplicationState::CountToOwner);
    SleepRosterChanged();
    return true;
}

void UMythicClockSubsystem::RemoveSleeper(int32 Index) {
    auto *Player = Sleepers[Index].Player.Get();
    Sleepers.RemoveAtSwap(Index, EAllowShrinking::No);
    if (!Player) return;
    Player->OnPawnSet.RemoveDynamic(this, &ThisClass::OnSleeperPawnChanged);
    if (auto *ASC = Player->GetMythicAbilitySystemComponent()) {
        for (FGameplayTag Tag : SleepBlockers()) {
            ASC->RegisterGameplayTagEvent(Tag, EGameplayTagEventType::NewOrRemoved).RemoveAll(this);
        }
        ASC->RemoveLooseGameplayTag(TAG_Status_Sleeping, 1, EGameplayTagReplicationState::CountToOwner);
    }
}

void UMythicClockSubsystem::ClearSleep() {
    if (SleepDeadline) Cancel(SleepDeadline);
    SleepDeadline = 0;
    while (!Sleepers.IsEmpty()) RemoveSleeper(Sleepers.Num() - 1);
}

void UMythicClockSubsystem::OnSleeperPawnChanged(APlayerState *Player, APawn *NewPawn, APawn *OldPawn) {
    if (NewPawn != OldPawn) {
        if (auto *State = Cast<AMythicPlayerState>(Player)) Wake(*State);
    }
}

void UMythicClockSubsystem::OnSleepBlocked(FGameplayTag, int32 Count, TWeakObjectPtr<AMythicPlayerState> Player) {
    if (Count > 0 && Player.IsValid()) Wake(*Player.Get());
}

void UMythicClockSubsystem::Wake(AMythicPlayerState &Player) {
    const int32 Index = Sleepers.IndexOfByPredicate([&](const FSleeper &Entry) { return Entry.Player.Get() == &Player; });
    if (Index != INDEX_NONE) {
        RemoveSleeper(Index);
        SleepRosterChanged();
    }
}

void UMythicClockSubsystem::SleepRosterChanged() {
    if (SleepDeadline) Cancel(SleepDeadline);
    SleepDeadline = 0;
    if (!Sleepers.IsEmpty()) EvaluateSleep(false);
}

void UMythicClockSubsystem::FSleepWindow::InterruptAt(double Time, AMythicPlayerState &Player, FSimpleDelegate Arrive) {
    if (Time <= Until && (!Interrupted || Time < Until) && Time >= 0. && Arrive.IsBound()) {
        Until = Time;
        Interrupted = &Player;
        OnArrival = MoveTemp(Arrive);
    }
}

void UMythicClockSubsystem::EvaluateSleep(bool bSettled) {
    SleepDeadline = 0;
    const auto *State = GetWorld()->GetGameState();
    if (!State || GetWorld()->GetNetMode() == NM_Client || GetWorld()->bIsTearingDown) {
        ClearSleep();
        return;
    }

    const double Now = GetWorldTime();
    FMemMark Mark(FMemStack::Get());
    TArray<FPlayerThreat, TMemStackAllocator<>> Threats;
    if (bSettled) {
        Threats.Reserve(Sleepers.Num());
        for (const auto &Sleeper : Sleepers) {
            const auto *Player = Sleeper.Player.Get();
            Threats.Add(FPlayerThreat{Player ? Player->GetPersistentEntityId() : FMythicEntityId{}});
        }
        UMythicCognitiveBrainSubsystem::CheckPlayerThreats(*GetWorld(), Threats);
    }

    double FirstWake = TNumericLimits<double>::Max();
    for (int32 Index = Sleepers.Num() - 1; Index >= 0; --Index) {
        const FSleeper &Entry = Sleepers[Index];
        const auto *Player = Entry.Player.Get();
        if (!Player || !State->PlayerArray.Contains(Player) || Entry.Until <= Now || !MaySleep(*Player)
            || (bSettled && Threats[Index].bKnownToHostiles)) {
            RemoveSleeper(Index);
        } else {
            FirstWake = FMath::Min(FirstWake, Entry.Until);
        }
    }
    if (Sleepers.IsEmpty()) return;

    // Count the world's current players, including a joiner who has yet to receive a pawn.
    int32 Present = 0;
    for (const APlayerState *Player : State->PlayerArray) Present += ParticipatesInSleep(Player);
    const bool bTogether = Present == Sleepers.Num();
    if (!bSettled || !bTogether) {
        const double Due = bTogether ? FMath::Min(Now + Settings->SleepSettleSeconds, FirstWake) : FirstWake;
        SleepDeadline = ScheduleAt(Due, FSimpleDelegate::CreateUObject(this, &ThisClass::EvaluateSleep, bTogether));
        return;
    }

    FSleepWindow Window{FirstWake};
    OnBeforeSleepSkip.Broadcast(Window);
    if (Window.Until > Now) {
        const FTimespan Previous = LastCalendar;
        SetAnchor(Window.Until, false);
        LastCalendar = Previous;
    }
    for (int32 Index = Sleepers.Num() - 1; Index >= 0; --Index) {
        if (Sleepers[Index].Until <= Window.Until || Sleepers[Index].Player.Get() == Window.Interrupted) {
            RemoveSleeper(Index);
        }
    }
    SleepRosterChanged();
    Window.OnArrival.ExecuteIfBound();
}
