#include "MythicAbilityHudWidget.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "UI/MythicHUDLayout.h"
#include "UI/MythicUIStyle.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicStatComponent.h"
#include "GAS/Abilities/MythicGA_AbilityWindow.h"
#include "GAS/MythicTagComponent.h"
#include "Input/MythicInputConfig.h"
#include "Input/MythicControlsComponent.h"
#include "Player/MythicCharacter.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicPlayerController.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "UI/Controls/MythicControlGlyph.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "UI/MythicUIKit.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "CommonTextBlock.h"
#include "Engine/LocalPlayer.h"
#include "UI/Controls/MythicQuickUseHudCell.h"
#include "TimerManager.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Stats/MythicTags_Stats.h"

UMythicAbilityHudWidget::UMythicAbilityHudWidget(const FObjectInitializer& Initializer):Super(Initializer) { SetIsFocusable(false); }

void UMythicAbilityHudWidget::NativeOnInitialized() { Super::NativeOnInitialized(); BuildCells(); }

void UMythicAbilityHudWidget::BuildCells() {
    if (!PreparedSpace || !AbilityRow || !Remedy || !Cells.IsEmpty()) return;
    ZoomOut->SetControl(EMythicControl::Secondary);
    ZoomIn->SetControl(EMythicControl::Primary);
    FinishCamera->SetControl(EMythicControl::CameraMode);
    CameraAdjustmentHint->SetVisibility(ESlateVisibility::Collapsed);
    Remedy->InitializePurpose(EMythicControl::Heal);
    // Budget the full loadout even at rest. A growing life bar looks like a heal.
    const float Diameter = FMythicUIStyle::Get().HudSlotSize;
    float Width = 0.f;
    for (int32 Index = 0; Index < AbilityRow->GetChildrenCount(); ++Index) {
        auto *Action = Cast<UMythicQuickUseHudCell>(AbilityRow->GetChildAt(Index));
        if (!Action) continue;
        const auto Spacing = CastChecked<UHorizontalBoxSlot>(Action->Slot)->GetPadding();
        Width += Diameter + Spacing.Left + Spacing.Right;
        if (Action == Remedy) continue;
        if (Cells.Num() == UMythicSkillComponent::SlotCount) break;
        Action->InitializePurpose(static_cast<EMythicControl>(static_cast<uint8>(EMythicControl::SkillQ) + Cells.Num()));
        Cells.Add(Action);
    }
    PreparedSpace->SetWidthOverride(Width);
    SetVisibility(ESlateVisibility::HitTestInvisible);
}

void UMythicAbilityHudWidget::NativeConstruct() {
    Super::NativeConstruct();
    bConstructed = true;
    BindAttempts = 0;
    if (!BindToLocalPlayer()) RetryBinding();
}

void UMythicAbilityHudWidget::RetryBinding() {
    if (!bConstructed || !GetWorld()) return;
    BindAttempts=0;
    GetWorld()->GetTimerManager().SetTimer(BindRetry,FTimerDelegate::CreateWeakLambda(this,[this]() {
        if (BindToLocalPlayer() || ++BindAttempts>=20) GetWorld()->GetTimerManager().ClearTimer(BindRetry);
    }),0.25f,true);
}

bool UMythicAbilityHudWidget::BindToLocalPlayer() {
    auto* PC=GetOwningPlayer();
    auto* PS=PC && PC->IsLocalController() ? PC->GetPlayerState<AMythicPlayerState>() : nullptr;
    auto* NewASC=PS ? PS->GetCombatComponent() : nullptr;
    auto* NewSkills=PS ? PS->GetSkillComponent() : nullptr;
    if (!bConstructed) return false;
    if (!PC || !PC->GetLocalPlayer() || !NewASC || !NewSkills) {
        Unbind();
        // Possession may be announced before PlayerState arrives. Keep this local controller's event
        // route while the bounded initial binding retry waits for its private components.
        if (PC && PC->GetLocalPlayer()) BindController(PC);
        return false;
    }
    if (ASC.Get()!=NewASC || Skills.Get()!=NewSkills || BoundController.Get()!=PC) {
        Unbind(); ASC=NewASC; Skills=NewSkills; BindController(PC);
        NewSkills->OnSkillsChanged.AddUniqueDynamic(this,&ThisClass::QueueRefresh);
        NewSkills->OnLocalSkillPress.AddUObject(this, &ThisClass::HandlePress);
        NewSkills->OnCooldownChanged().AddUObject(this, &ThisClass::QueueRefresh);
        TagsChanged=UMythicTagComponent::OnAny(*NewASC).AddUObject(this,&ThisClass::HandleTagChanged);
        NewASC->OnVitalRateChanged.AddUObject(this, &ThisClass::QueueRefresh);
        ProjectionChanged=NewASC->OnAbilityProjectionChanged.AddUObject(this,&ThisClass::QueueRefresh);
        if (auto *Stats = UMythicStatComponent::Find(NewASC)) Stats->OnStatChanged.AddUObject(this, &ThisClass::HandleStatChanged);
    }
    QueueRefresh();
    return true;
}

void UMythicAbilityHudWidget::Unbind() {
    ClearRefusal();
    if (CostDeadlineHandle) {
        if (auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld())) Clock->Cancel(CostDeadlineHandle);
        CostDeadlineHandle = 0;
    }
    if (auto* Controls=BoundControls.Get()) Controls->OnCameraAdjustmentChanged.Remove(CameraAdjustmentChanged);
    CameraAdjustmentChanged.Reset();
    BoundControls.Reset();
    if (CameraAdjustmentHint) CameraAdjustmentHint->SetVisibility(ESlateVisibility::Collapsed);
    if (auto* PC=Cast<AMythicPlayerController>(BoundController.Get())) PC->OnLocalGameplayOwnerChanged.Remove(OwnerChanged);
    if (auto* PC=BoundController.Get()) PC->OnPossessedPawnChanged.RemoveDynamic(this,&ThisClass::HandlePawnChanged);
    if (auto *Component = Skills.Get()) {
        Component->OnSkillsChanged.RemoveDynamic(this, &ThisClass::QueueRefresh);
        Component->OnLocalSkillPress.RemoveAll(this);
        Component->OnCooldownChanged().RemoveAll(this);
    }
    if (auto* Component=ASC.Get()) {
        Component->OnVitalRateChanged.RemoveAll(this);
        UMythicTagComponent::OnAny(*Component).Remove(TagsChanged); Component->OnAbilityProjectionChanged.Remove(ProjectionChanged);
        if (auto *Stats = UMythicStatComponent::Find(Component)) Stats->OnStatChanged.RemoveAll(this);
    }
    ASC.Reset(); Skills.Reset(); BoundController.Reset();
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(CooldownTimer);
    for (UMythicQuickUseHudCell *Cell : Cells) {
        Cell->Cooldown = {};
        Cell->SetCountdown(0, 0.f);
        Cell->ShowSkill(nullptr, false, false);
    }
}

void UMythicAbilityHudWidget::NativeDestruct() {
    bConstructed=false; Unbind();
    if (GetWorld()) { GetWorld()->GetTimerManager().ClearTimer(BindRetry); GetWorld()->GetTimerManager().ClearTimer(RefreshTimer); GetWorld()->GetTimerManager().ClearTimer(CooldownTimer); }
    bRefreshQueued=false;
    Super::NativeDestruct();
}

void UMythicAbilityHudWidget::QueueRefresh() {
    if (!bConstructed || bRefreshQueued || !GetWorld()) return;
    bRefreshQueued=true; RefreshTimer=GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this,&ThisClass::Refresh));
}
void UMythicAbilityHudWidget::BindController(APlayerController* PC) {
    BoundController=PC; PC->OnPossessedPawnChanged.AddUniqueDynamic(this,&ThisClass::HandlePawnChanged);
    if (auto* MythicPC=Cast<AMythicPlayerController>(PC)) OwnerChanged=MythicPC->OnLocalGameplayOwnerChanged.AddUObject(this,&ThisClass::HandleOwnerChanged);
    BoundControls=PC->FindComponentByClass<UMythicControlsComponent>();
    if (auto* Controls=BoundControls.Get()) {
        CameraAdjustmentChanged=Controls->OnCameraAdjustmentChanged.AddUObject(this,&ThisClass::HandleCameraAdjustmentChanged);
        HandleCameraAdjustmentChanged(Controls->IsCameraAdjustmentOpen());
    }
}
void UMythicAbilityHudWidget::HandleCameraAdjustmentChanged(bool bOpen) {
    if (bOpen) ClearRefusal();
    if (CameraAdjustmentHint) CameraAdjustmentHint->SetVisibility(bOpen ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}
void UMythicAbilityHudWidget::HandleOwnerChanged() { if (!BindToLocalPlayer()) RetryBinding(); QueueRefresh(); }
void UMythicAbilityHudWidget::HandlePawnChanged(APawn*,APawn*) { HandleOwnerChanged(); }
void UMythicAbilityHudWidget::HandleTagChanged(FGameplayTag,int32) { QueueRefresh(); }
void UMythicAbilityHudWidget::HandleStatChanged(const FMythicStat &Stat, float Before, float After) {
    if (Stat == STAT_STAMINA_COST_REDUCTION) QueueRefresh();
}
void UMythicAbilityHudWidget::Refresh() {
    bRefreshQueued=false;
    if (!bConstructed || !GetWorld()) return;
    auto* Component=ASC.Get(); auto* OwnerSkills=Skills.Get();
    const auto* PS=GetOwningPlayer() ? GetOwningPlayer()->GetPlayerState<AMythicPlayerState>() : nullptr;
    if (!Component || !OwnerSkills || !PS || PS->GetCombatComponent()!=Component || PS->GetSkillComponent()!=OwnerSkills) {
        if (!BindToLocalPlayer()) RetryBinding(); return;
    }
    const auto &Assigned = OwnerSkills->GetEquippedSkills();
    if (RefusedSlot != INDEX_NONE && (!Assigned.IsValidIndex(RefusedSlot) || Assigned[RefusedSlot].Binding != RefusedBinding)) {
        ClearRefusal();
    }
    const FTimespan Now = FTimespan::FromSeconds(UMythicClockSubsystem::ServerSeconds(*GetWorld()));
    bool Timed=false;
    double CostDelay = 0.;
    const bool bMovingVitals = Component->HasActiveVitalRates();
    const auto *Character = GetOwningPlayerPawn<AMythicCharacter>();
    const bool bLoaded = OwnerSkills->IsReady();
    const bool bAcceptsInput = bLoaded && Character && Component->GetAvatarActor() == Character && Component->CanAcceptAbilityInput();
    for (int32 Index=0;Index<Cells.Num();++Index) {
        auto &Cell = *Cells[Index];
        auto *Skill = bLoaded ? OwnerSkills->GetSkillInSlot(Index) : nullptr;
        const auto *Window = OwnerSkills->GetWindow(Index);
        Cell.Cooldown = OwnerSkills->GetCooldown(Skill);
        const float Remaining = Cell.Cooldown.Remaining(Now).GetTotalSeconds();
        if (Remaining > 0.f) Timed = true;
        else Cell.Cooldown = {};
        const bool Active = Window && Window->IsActive();
        double Delay = 0.;
        FGameplayTagContainer PaymentFailure;
        const bool Ready = Window && bAcceptsInput && !Active && Remaining <= 0.f
            && Window->CanStart(bMovingVitals ? &Delay : nullptr, &PaymentFailure);
        if (Delay > 0. && (CostDelay == 0. || Delay < CostDelay)) CostDelay = Delay;

        const bool bAvailable = OwnerSkills->IsSlotUnlocked(Index) && (Ready || (Active && Remaining <= 0.f));
        Cell.ShowSkill(Skill, bAvailable, Skill && Active, !PaymentFailure.IsEmpty());
    }
    if (CostDelay > 0.) {
        if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
            const double Due = Clock->GetWorldTime() + CostDelay;
            if (!CostDeadlineHandle || Due < CostDeadline) {
                if (CostDeadlineHandle) Clock->Cancel(CostDeadlineHandle);
                CostDeadline = Due;
                CostDeadlineHandle = Clock->ScheduleAt(Due, FSimpleDelegate::CreateUObject(this, &ThisClass::HandleVitalCostChange));
            }
        }
    }
    AdvanceCooldowns();
    if (Timed && !GetWorld()->GetTimerManager().IsTimerActive(CooldownTimer)) GetWorld()->GetTimerManager().SetTimer(CooldownTimer,this,&ThisClass::AdvanceCooldowns,0.1f,true);
    else if (!Timed) GetWorld()->GetTimerManager().ClearTimer(CooldownTimer);
}

void UMythicAbilityHudWidget::HandleVitalCostChange() {
    CostDeadlineHandle = 0;
    QueueRefresh();
}

namespace {
    FText PressReason(EMythicSkillRefusal Reason) {
        using EReason = EMythicSkillRefusal;
        switch (Reason) {
            case EReason::AlreadyActive: return NSLOCTEXT("MythicCombat", "SkillActive", "In use");
            case EReason::Cooldown: return NSLOCTEXT("MythicCombat", "SkillCooldown", "Cooling down");
            case EReason::Stamina: return NSLOCTEXT("MythicCombat", "SkillStamina", "Low stamina");
            case EReason::Health: return NSLOCTEXT("MythicCombat", "SkillHealth", "Low health");
            case EReason::MissingItem: return NSLOCTEXT("MythicCombat", "SkillItem", "Missing item");
            case EReason::NoTarget: return NSLOCTEXT("MythicCombat", "SkillTarget", "No target");
            case EReason::Blocked: return NSLOCTEXT("MythicCombat", "SkillBlocked", "Blocked");
            case EReason::Unavailable: return NSLOCTEXT("MythicCombat", "SkillUnavailable", "Unavailable");
            default: return FText::GetEmpty();
        }
    }
}

void UMythicAbilityHudWidget::ClearRefusal() {
    if (RefusedSlot == INDEX_NONE) return;
    RefusedSlot = INDEX_NONE;
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(RefusalTimer);
    UMythicUIManagerSubsystem::Transition(RefusalLine, ESlateVisibility::Collapsed);
}

void UMythicAbilityHudWidget::HandlePress(int32 Index, const UMythicSkillDefinition *Skill, EMythicSkillRefusal Reason) {
    const auto *Component = Skills.Get();
    if (!Component || !GetWorld() || !Cells.IsValidIndex(Index) || !Component->GetEquippedSkills().IsValidIndex(Index)) return;
    const uint32 Binding = Component->GetEquippedSkills()[Index].Binding;
    if (RefusedSlot == Index && Refusal == Reason && RefusedBinding == Binding) return;
    const bool bAccepted = Reason == EMythicSkillRefusal::None;
    if (!Cells[Index]->Respond(Skill, bAccepted)) return;
    if (auto *Layout = GetTypedOuter<UMythicHUDLayout>()) Layout->PokeElement(AbilityRow);
    if (bAccepted) {
        ClearRefusal();
        return;
    }

    RefusedSlot = Index;
    RefusedBinding = Binding;
    Refusal = Reason;
    RefusalText->SetText(PressReason(Reason));
    UMythicUIManagerSubsystem::Transition(RefusalLine, ESlateVisibility::HitTestInvisible);
    GetWorld()->GetTimerManager().SetTimer(RefusalTimer, this, &ThisClass::ClearRefusal,
        FMythicUIStyle::Get().SkillRefusalSeconds, false);
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
}

void UMythicAbilityHudWidget::AdvanceCooldowns() {
    if (!bConstructed || !GetWorld()) return;
    const FTimespan Now = FTimespan::FromSeconds(UMythicClockSubsystem::ServerSeconds(*GetWorld()));
    bool Timed = false, Expired = false;
    for (UMythicQuickUseHudCell *Action : Cells) {
        auto &Cell = *Action;
        const float Remaining = Cell.Cooldown.Remaining(Now).GetTotalSeconds();
        if (Remaining > 0.f) {
            Timed = true;
            Cell.SetCountdown(FMath::CeilToInt(Remaining), 1.f - Remaining / Cell.Cooldown.GetDuration().GetTotalSeconds());
        } else {
            Expired |= !Cell.Cooldown.GetDuration().IsZero();
            Cell.Cooldown = {};
            Cell.SetCountdown(0, 0.f);
        }
    }
    if (!Timed) GetWorld()->GetTimerManager().ClearTimer(CooldownTimer);
    if (Expired) QueueRefresh(); // Re-query authority once at the expiry edge, never from every cosmetic beat.
}
