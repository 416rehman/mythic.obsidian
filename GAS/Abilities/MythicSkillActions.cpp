#include "MythicSkillActions.h"

#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GAS/Abilities/MythicGA_AbilityWindow.h"
#include "GAS/Abilities/MythicGA_Rune.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GameFramework/PlayerController.h"

namespace {
FTimespan PlayTime(const UWorld &World) {
    return FTimespan::FromSeconds(World.GetTimeSeconds());
}
}

FMythicSkillActions::FMythicSkillActions() {
    // Costs and cooldowns are checked against the live balances when windup finishes.
    FText Error;
    verify(Program.Compile({}, {}, Error));
}

int32 FMythicSkillActions::Define(const UMythicGA_AbilityWindow &Window, bool bAwaitAim) {
    const float Wait = bAwaitAim ? Window.AimTimeoutSeconds : 0.f;
    if (!(Window.Duration > 0.f) || (bAwaitAim && !(Wait > 0.f))) return INDEX_NONE;
    const auto Key = MakeTuple(Window.WindupSeconds, Window.Duration, Wait);
    if (const int32 *Found = Definitions.Find(Key)) return *Found;
    FMassAbilityActionSpec Rule;
    Rule.Windup.Fixed = Window.WindupSeconds;
    Rule.Duration.Fixed = Window.Duration;
    Rule.ConfirmationSeconds = Wait;
    FText Error;
    const int32 Definition = Actions.Define(Rule, Error);
    if (Definition != INDEX_NONE) Definitions.Add(Key, Definition);
    return Definition;
}

FMythicSkillActions::FParticipant FMythicSkillActions::Source(const UMythicGA_AbilityWindow &Window) {
    const auto *Info = Window.CurrentActorInfo;
    auto *Avatar = Window.WindowAvatar.Get();
    if (!Info || !Avatar || Info->AvatarActor.Get() != Avatar) return {};
    if (Info->IsNetAuthority()) {
        const auto *Life = UMythicLifeComponent::FindHealthComponent(Avatar);
        return Life ? MythicMassCombat::Participant(Life->GetMassEntity()) : FParticipant{};
    }
    // Only the owner predicts. Its local seat and current body identify this preview in the client world.
    const auto *Player = Info->PlayerController.IsValid() ? Info->PlayerController->GetLocalPlayer() : nullptr;
    const auto *Body = Window.RetainedActors.Find(Avatar);
    const int32 Seat = Player ? Player->GetIndexInGameInstance() : INDEX_NONE;
    return Seat != INDEX_NONE && Body ? FParticipant{uint32(Seat) + 1, Body->Instance.EmbodimentGeneration} : FParticipant{};
}

bool FMythicSkillActions::Start(UMythicGA_AbilityWindow &Window, bool bAwaitAim) {
    const auto Id = Window.ActivationId;
    const auto Now = PlayTime(*Window.GetWorld());
    Drain(Now);
    if (Window.bCleaned || Window.ActivationId != Id) return false;
    const auto Owner = Source(Window);
    if (!Owner.IsValid()) return false;
    const int32 Definition = Define(Window, bAwaitAim);
    if (Definition == INDEX_NONE) return false;
    const auto Grant = Actions.Give(Owner, Definition);
    if (Actions.Request({Owner, {}, Grant, 1}, {}, {}, Window.ScheduledAction) != UE::MassAbilities::EActionResult::Accepted) {
        Actions.Revoke(Grant);
        return false;
    }
    Windows.Add(Window.ScheduledAction, &Window);
    Drain(Now);
    return true;
}

bool FMythicSkillActions::Confirm(UMythicGA_AbilityWindow &Window) {
    const auto Cast = Window.ScheduledAction;
    const auto Now = PlayTime(*Window.GetWorld());
    Drain(Now);
    if (Window.ScheduledAction != Cast || Window.bCleaned) return false;
    if (Actions.Confirm(Source(Window), Cast, {}, {}, {}) != UE::MassAbilities::EActionResult::Accepted) return false;
    Drain(Now);
    return true;
}

bool FMythicSkillActions::Notify(const UMythicGA_AbilityWindow &Window, float Seconds, int32 Token) {
    FTimespan Delay;
    if (!FMassAbilityAmount::ReadTime(Seconds, Delay)) return false;
    // A zero delay resumes on the next advancing frame, even when catching up after a hitch.
    const auto Now = PlayTime(*Window.GetWorld());
    if (Delay.IsZero()) Delay = FTimespan(1);
    return Delay < FTimespan::MaxValue() - Now && Actions.NotifyAt(Source(Window), Window.ScheduledAction, Now + Delay, Token);
}

void FMythicSkillActions::Release(FHandle Cast) {
    if (Windows.Remove(Cast)) Actions.Revoke(Cast.Grant, EMassGrantRemoval::Cancel);
}

void FMythicSkillActions::Stop(UMythicGA_AbilityWindow &Window) {
    Release(Window.ScheduledAction);
    Window.ScheduledAction = {};
}

void FMythicSkillActions::Watch(UMythicGA_Rune &Rune, const FMassAbilityCooldown &Timer) {
    Stop(Rune);
    const auto Now = PlayTime(*Rune.GetWorld());
    const FTimespan Left = Timer.Remaining(Now);
    if (Left.IsZero()) return;

    Rune.Expiry = Expirations.Schedule(0, Now, {Left, FTimespan::Zero()});
    check(Rune.Expiry.IsValid());
    Runes.Add(Rune.Expiry, &Rune);
}

void FMythicSkillActions::Stop(UMythicGA_Rune &Rune) {
    if (!Rune.Expiry.IsValid()) return;
    Expirations.Cancel(Rune.Expiry);
    Runes.Remove(Rune.Expiry);
    Rune.Expiry = {};
}

void FMythicSkillActions::Advance(const UWorld &World) {
    const auto Through = PlayTime(World);
    UE::MassAbilities::FDue Due;
    while (Expirations.PopDue(Through, Due)) {
        TWeakObjectPtr<UMythicGA_Rune> Listener;
        Runes.RemoveAndCopyValue(Due.Effect, Listener);
        auto *Rune = Listener.Get();
        if (!Rune || Rune->Expiry != Due.Effect) continue;
        Rune->Expiry = {};
        Rune->HandleCooldownEnded();
    }
    if (Actions.NextDeadline() <= Through) Drain(Through);
}

void FMythicSkillActions::Drain(FTimespan Through) {
    using namespace UE::MassAbilities;
    if (bDraining) return;
    TGuardValue<bool> Guard(bDraining, true);
    FActionEvent Event;
    while (Actions.Poll(Through, Event)) {
        if (Event.Stage == EActionStage::Pending || Event.Stage == EActionStage::Committed) continue;
        auto *Window = Windows.FindRef(Event.Handle).Get();
        if (!Window || Window->ScheduledAction != Event.Handle) {
            Release(Event.Handle);
            continue;
        }
        // A Blueprint callback can end a cast and start another before it returns.
        if (Event.Stage == EActionStage::Cancelled || Source(*Window) != Event.Source
            || !Window->CheckTargetIncarnation(Window->WindowAvatar.Get())) {
            Window->AbortCast();
        } else if (Event.Stage == EActionStage::Ready) {
            if (Window->CurrentActorInfo->IsNetAuthority()) Window->BeginAuthorityWindow();
            else Window->BeginPredictedSequence();
        } else if (Event.Stage == EActionStage::Notification) {
            // Deadlines run before physics. Reading a moving capsule here would report last frame's position.
            if (Event.Notification == 0) MotionChecks.Add(Event.Handle);
            else Window->DeliverStep(Event.Notification);
        } else if (Event.Stage == EActionStage::Completed) {
            if (Window->IsWindowAuthority()) Window->EndAbilityWindow(EMythicAbilityWindowEnd::NaturalExpiry);
            else Stop(*Window);
        }
    }
}

void FMythicSkillActions::AfterMovement() {
    for (const FHandle Cast : MotionChecks) {
        auto *Window = Windows.FindRef(Cast).Get();
        if (!Window || Window->ScheduledAction != Cast) continue;
        if (!Window->CheckTargetIncarnation(Window->WindowAvatar.Get()) || !Source(*Window).IsValid()) Window->AbortCast();
        else Window->AdvanceMotion();
    }
    MotionChecks.Reset();
}
