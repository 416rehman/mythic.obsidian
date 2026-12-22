#include "MythicSkillActions.h"

#include "Animation/AnimMontage.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GAS/Abilities/MythicGA_AbilityWindow.h"
#include "GAS/Abilities/MythicGA_Rune.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Combat/MythicShieldGrants.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "Stats/MythicStatDefinition.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "Player/MythicCharacter_Player.h"
#include "World/Harvesting/MythicHarvestToolTypeDefinition.h"
#include "World/Entity/MythicEntityPresentationComponent.h"

namespace {
UE::MassAbilities::FParticipant PlayerSource(const APawn &Avatar, uint32 Generation) {
    using UE::MassAbilities::FParticipant;
    if (Avatar.HasAuthority()) {
        const auto *Life = UMythicLifeComponent::FindHealthComponent(&Avatar);
        return Life ? MythicMassCombat::Participant(Life->GetMassEntity()) : FParticipant{};
    }
    // Local seat and body identify a prediction until the player changes pawns.
    const auto *Controller = Cast<APlayerController>(Avatar.GetController());
    const auto *Player = Controller ? Controller->GetLocalPlayer() : nullptr;
    const int32 Seat = Player ? Player->GetIndexInGameInstance() : INDEX_NONE;
    return Seat != INDEX_NONE && Generation ? FParticipant{uint32(Seat) + 1, Generation} : FParticipant{};
}

FTimespan PlayTime(const UWorld &World) {
    return FTimespan::FromSeconds(World.GetTimeSeconds());
}
}

FMythicSkillActions::FMythicSkillActions() {
    // Costs and cooldowns are checked against the live balances when windup finishes.
    FText Error;
    verify(Program.Compile({}, {}, Error));
}

int32 FMythicSkillActions::Define(const UMythicGA_AbilityWindow &Window) {
    if (!(Window.Duration > 0.f)) return INDEX_NONE;
    const auto Key = MakeTuple(Window.WindupSeconds, Window.Duration);
    if (const int32 *Found = Definitions.Find(Key)) return *Found;
    FMassAbilityActionSpec Rule;
    Rule.Windup.Fixed = Window.WindupSeconds;
    Rule.Duration.Fixed = Window.Duration;
    FText Error;
    const int32 Definition = Actions.Define(Rule, Error);
    if (Definition != INDEX_NONE) Definitions.Add(Key, Definition);
    return Definition;
}

FMythicSkillActions::FParticipant FMythicSkillActions::Source(const UMythicGA_AbilityWindow &Window) {
    const auto *Avatar = Window.CurrentPawn();
    if (!Avatar || Window.WindowAvatar.Get() != Avatar) return {};
    const auto *Body = Window.RetainedActors.Find(Avatar);
    return PlayerSource(*Avatar, Body ? Body->Instance.EmbodimentGeneration : 0);
}

FMythicSkillActions::FParticipant FMythicSkillActions::SwingSource(const AMythicCharacter_Player &Player) {
    const auto *Body = Player.EntityPresentationComponent.Get();
    return PlayerSource(Player, !Player.HasAuthority() && Body ? Body->GetPresentationInstance().EmbodimentGeneration : 0);
}

UAnimMontage *FMythicSkillActions::SwingMontage(const UAttackFragment &Attack) {
    const auto *Family = MythicWeaponAction::ResolveHarvestToolFamily(&Attack);
    if (auto *Tool = Family ? Family->HarvestMontage.Get() : nullptr) {
        const bool *Valid = ToolMontages.Find(Tool);
        if (!Valid) Valid = &ToolMontages.Add(Tool, UAttackFragment::IsAttackMontageContractValid(Tool));
        if (*Valid) return Tool;
    }
    return Attack.AttackConfig.AttackMontage;
}

bool FMythicSkillActions::PrepareWeapon(const AMythicCharacter_Player &Player) {
    auto *Game = Player.GetGameInstance();
    const auto *Registry = Game ? Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>() : nullptr;
    FText Error;
    if (!Registry || !Attacks.Prepare(*Registry, Error)) return false;
    QueueSwings(PlayTime(*Player.GetWorld()));
    return true;
}

FMythicSkillActions::FParticipant FMythicSkillActions::HoldDefense(const AMythicCharacter_Player &Player, FGuid Item,
        const UWeaponBlockFragment &Definition, FGameplayTagContainer &Granted) {
    const auto Owner = SwingSource(Player);
    if (!Owner.IsValid() || !PrepareWeapon(Player) || !Attacks.Hold(Owner, Item, Definition)) return {};
    Attacks.Runtime.AppendTags(Owner, Granted);
    return Owner;
}

bool FMythicSkillActions::StartSwing(AMythicCharacter_Player &Player, const UAttackFragment &Definition,
        const FMythicSwingPlayback &Playback) {
    const auto Owner = SwingSource(Player);
    if (!Owner.IsValid() || !PrepareWeapon(Player)) return false;
    auto &Swing = Player.Swing;
    Swing.Action = Attacks.BindWeapon(Definition, *Playback.Montage, Playback.Section);
    if (Swing.Action == INDEX_NONE) return false;

    if (!Attacks.Start(Owner, {}, Swing.Action, Playback.Press, Playback.Rate, Swing.Handle)) return false;
    Swings.Add(Swing.Handle, &Player);
    return true;
}

void FMythicSkillActions::StopSwing(FHandle Handle) {
    if (Swings.Remove(Handle)) Attacks.Runtime.Revoke(Handle.Grant, EMassGrantRemoval::Cancel);
}

void FMythicSkillActions::QueueSwings(FTimespan Through) {
    using namespace UE::MassAbilities;
    FActionEvent Event;
    while (Attacks.Runtime.Poll(Through, Event)) {
        if (Event.Stage == EActionStage::Signal || Event.Stage == EActionStage::Completed || Event.Stage == EActionStage::Cancelled)
            PendingSwings.Add(FSwingEvent{Event.Handle, Event.Source, Event.Stage});
    }
}

void FMythicSkillActions::DeliverSwing(FSwingEvent Event) {
    using namespace UE::MassAbilities;
    auto *Player = Swings.FindRef(Event.Handle).Get();
    if (!Player || Player->Swing.Handle != Event.Handle) {
        StopSwing(Event.Handle);
        return;
    }
    auto &Swing = Player->Swing;
    if (Event.Stage == EActionStage::Cancelled || SwingSource(*Player) != Event.Source) {
        Player->InterruptSwing();
    } else if (Event.Stage == EActionStage::Completed) {
        Swing.Finish(*Player, false);
    } else if (Player->HasAuthority()) {
        const int32 Index = Swing.NextSample++;
        const auto *Sample = Attacks.Sample(Swing.Action, Index);
        const auto *Previous = Attacks.Sample(Swing.Action, Index - 1);
        if ((!Sample || !Swing.HasSource(*Player) || !Swing.Contact(*Player, *Sample, Previous))
            && Swing.Handle == Event.Handle) Player->InterruptSwing();
    }
}

bool FMythicSkillActions::Start(UMythicGA_AbilityWindow &Window) {
    const auto Id = Window.ActivationId;
    const auto Now = PlayTime(*Window.GetWorld());
    Drain(Now);
    if (Window.bCleaned || Window.ActivationId != Id) return false;
    const auto Owner = Source(Window);
    if (!Owner.IsValid()) return false;
    const int32 Definition = Define(Window);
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

TSharedPtr<MythicMassCombat::FShieldGrants> FMythicSkillActions::ShieldGrants(const UWorld &World, float Duration) {
    if (!Shields) {
        const auto *Game = World.GetGameInstance();
        const auto *Registry = Game ? Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>() : nullptr;
        if (!Registry) return {};
        const auto Maximum = UMythicAttributeSet_Defense::GetMaxShieldAttribute();
        const auto *Balance = Registry->GetStatRegistry().FindBalance(Maximum);
        const auto *Capacity = Registry->FindStat(Maximum);
        auto Grants = MakeShared<MythicMassCombat::FShieldGrants>();
        if (!Balance || !Capacity || !Grants->Compile(Balance->StatTag, Capacity->StatTag, Duration)) return {};
        Shields = MoveTemp(Grants);
    }
    Shields->Advance(PlayTime(World));
    return Shields;
}

void FMythicSkillActions::Advance(const UWorld &World) {
    if (!Deferred.IsEmpty()) {
        // A callback may queue another payment. That payment belongs to the next step.
        Swap(Ready, Deferred);
        for (const auto &Callback : Ready) Callback.ExecuteIfBound();
        Ready.Reset();
    }
    const auto Through = PlayTime(World);
    if (Shields) Shields->Advance(Through);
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
    if (Attacks.Runtime.NextDeadline() <= Through) QueueSwings(Through);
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
            if (Window->IsAuthority()) Window->BeginAuthorityWindow();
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

    // A contact can start another action. Read each event by value after both bodies have moved.
    for (int32 Index = 0; Index < PendingSwings.Num(); ++Index) DeliverSwing(PendingSwings[Index]);
    PendingSwings.Reset();
}
