#include "MythicAbilityHudWidget.h"
#include "Blueprint/WidgetTree.h"
#include "CommonTextBlock.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Abilities/MythicGA_AbilityWindow.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "Input/MythicInputConfig.h"
#include "Input/MythicControlsComponent.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "Itemization/Inventory/Fragments/Actionable/WeaponBlockFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Player/MythicCharacter.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicPlayerController.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "UI/MythicUIKit.h"
#include "UI/MythicUIStyle.h"
#include "UI/Controls/MythicControlGlyph.h"
#include "UI/Controls/MythicQuickUseHudCell.h"
#include "TimerManager.h"
#include "World/Clock/MythicClockSubsystem.h"

UMythicAbilityHudWidget::UMythicAbilityHudWidget(const FObjectInitializer& Initializer):Super(Initializer) { SetIsFocusable(false); }

void UMythicAbilityHudWidget::NativeOnInitialized() { Super::NativeOnInitialized(); BuildCells(); }

void UMythicAbilityHudWidget::BuildCells() {
    if (!WidgetTree || !Cells.IsEmpty()) return;
    auto* Root=WidgetTree->ConstructWidget<UVerticalBox>(); WidgetTree->RootWidget=Root;
    const auto &Style = FMythicUIStyle::Get();
    const auto *Kit = UMythicUIKit::Get();
    SlotPlate = FMythicUIStyle::MakeSlotBrush();
    LockedPlate = FMythicUIStyle::MakeSlotBrush(true);
    const auto AddGlyph = [this](UHorizontalBox &Line, EMythicControl Control) {
        auto *Glyph = WidgetTree->ConstructWidget<UMythicControlGlyph>();
        Glyph->SetControl(Control);
        Line.AddChildToHorizontalBox(Glyph)->SetVerticalAlignment(VAlign_Center);
    };

    CameraAdjustmentHint = WidgetTree->ConstructWidget<UHorizontalBox>();
    Root->AddChildToVerticalBox(CameraAdjustmentHint)->SetPadding(FMargin(0, 0, 0, Style.SpaceS));
    const auto AddHint = [this, &Style](const FText &Text) {
        auto *Label = FMythicUIStyle::MakeText(this, EMythicTextRole::Subtle);
        Label->SetText(Text);
        CameraAdjustmentHint->AddChildToHorizontalBox(Label)->SetPadding(FMargin(Style.SpaceXS, 0));
    };
    AddHint(NSLOCTEXT("Mythic", "CameraAdjustmentMode", "Camera adjustment"));
    AddGlyph(*CameraAdjustmentHint, EMythicControl::Secondary);
    AddGlyph(*CameraAdjustmentHint, EMythicControl::Primary);
    AddHint(NSLOCTEXT("Mythic", "CameraAdjustmentZoom", "Zoom"));
    AddGlyph(*CameraAdjustmentHint, EMythicControl::CameraMode);
    AddHint(NSLOCTEXT("Mythic", "CameraAdjustmentExit", "Exit"));
    CameraAdjustmentHint->SetVisibility(ESlateVisibility::Collapsed);

    SecondaryHint = WidgetTree->ConstructWidget<UBorder>();
    SecondaryHint->SetBrush(SlotPlate);
    SecondaryHint->SetPadding(FMargin(Style.SpaceS, Style.SpaceXS));
    auto *HintSlot = Root->AddChildToVerticalBox(SecondaryHint);
    HintSlot->SetHorizontalAlignment(HAlign_Center);
    HintSlot->SetPadding(FMargin(0, 0, 0, Style.SpaceS));
    auto *Hint = WidgetTree->ConstructWidget<UHorizontalBox>();
    SecondaryHint->SetContent(Hint);
    AddGlyph(*Hint, EMythicControl::Secondary);
    SecondaryLabel = FMythicUIStyle::MakeText(this, EMythicTextRole::Body);
    auto *Caption = Hint->AddChildToHorizontalBox(SecondaryLabel);
    Caption->SetVerticalAlignment(VAlign_Center);
    Caption->SetPadding(FMargin(Style.SpaceS, 0, 0, 0));
    SecondaryHint->SetVisibility(ESlateVisibility::Collapsed);

    auto *Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("AbilityRow"));
    Root->AddChildToVerticalBox(Row);
    auto* Heal=WidgetTree->ConstructWidget<UMythicQuickUseHudCell>(); Heal->InitializePurpose(true);
    auto* HealSlot=Row->AddChildToHorizontalBox(Heal); HealSlot->SetVerticalAlignment(VAlign_Bottom); HealSlot->SetPadding(FMargin(0, 0, Style.SpaceM, 0));
    Cells.SetNum(UMythicSkillComponent::SlotCount);
    for (int32 Index=0;Index<UMythicSkillComponent::SlotCount;++Index) {
        auto& Cell=Cells[Index];
        auto* Column=WidgetTree->ConstructWidget<UVerticalBox>();
        auto *CellWidth = WidgetTree->ConstructWidget<USizeBox>();
        CellWidth->SetWidthOverride(Style.HudSlotSize + Style.SpaceS);
        CellWidth->AddChild(Column);
        Row->AddChildToHorizontalBox(CellWidth)->SetPadding(FMargin(Index ? Style.SpaceS : 0, 0, 0, 0));
        const auto Well = FMythicUIStyle::MakeHudSlot(*WidgetTree, *Column, SlotPlate);
        Cell.Plate = Well.Plate;
        Cell.Icon = Well.Icon;
        Well.Glyph->SetControl(static_cast<EMythicControl>(static_cast<uint8>(EMythicControl::SkillQ) + Index));
        Cell.Sweep = FMythicUIStyle::AddHudLayer(*WidgetTree, *Well.Layers, Style.SpaceXS);
        if (Kit) Cell.Sweep->SetBrush(Kit->MakeBrush(TEXT("Radial.Sweep"), EMythicUIState::Normal, FVector2D(Style.HudSlotSize, Style.HudSlotSize)));
        Cell.SweepMaterial = Cell.Sweep->GetDynamicMaterial();
        Cell.Countdown=FMythicUIStyle::MakeText(this,EMythicTextRole::Body);
        auto* NumberSlot=Well.Layers->AddChildToOverlay(Cell.Countdown); NumberSlot->SetHorizontalAlignment(HAlign_Center); NumberSlot->SetVerticalAlignment(VAlign_Center);
        Cell.State = FMythicUIStyle::MakeText(this, EMythicTextRole::Body);
        auto* StateSlot=Well.Layers->AddChildToOverlay(Cell.State); StateSlot->SetHorizontalAlignment(HAlign_Center); StateSlot->SetVerticalAlignment(VAlign_Center);
        Cell.Sweep->SetVisibility(ESlateVisibility::Collapsed);
        Cell.Countdown->SetVisibility(ESlateVisibility::Collapsed);
    }
    SetVisibility(ESlateVisibility::HitTestInvisible);
}

void UMythicAbilityHudWidget::NativeConstruct() {
    Super::NativeConstruct(); bConstructed=true; BuildCells(); BindAttempts=0;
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
    auto* NewASC=PS ? PS->GetMythicAbilitySystemComponent() : nullptr;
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
        NewSkills->OnCooldownChanged().AddUObject(this, &ThisClass::QueueRefresh);
        TagsChanged=NewASC->RegisterGenericGameplayTagEvent().AddUObject(this,&ThisClass::HandleTagChanged);
        NewASC->OnVitalRateChanged.AddUObject(this, &ThisClass::QueueRefresh);
        ProjectionChanged=NewASC->OnAbilityProjectionChanged.AddUObject(this,&ThisClass::QueueRefresh);
        for (const auto Attribute:{UMythicAttributeSet_Life::GetMaxHealthAttribute(),
            UMythicAttributeSet_Utility::GetStaminaCostReductionAttribute()})
            AttributeListeners.Emplace(Attribute,NewASC->GetGameplayAttributeValueChangeDelegate(Attribute).AddUObject(this,&ThisClass::HandleAttributeChanged));
    }
    auto *Controller = Cast<AMythicPlayerController>(PC);
    auto *Inventory = Controller ? Controller->GetEquipmentInventory() : nullptr;
    if (Equipment.Get() != Inventory) {
        if (auto *Old = Equipment.Get()) Old->OnEquipmentChanged.Remove(EquipmentChanged);
        Equipment = Inventory;
        if (Inventory) EquipmentChanged = Inventory->OnEquipmentChanged.AddUObject(this, &ThisClass::HandleEquipmentChanged);
    }
    HandleEquipmentChanged();
    return true;
}

void UMythicAbilityHudWidget::Unbind() {
    if (CostDeadlineHandle) {
        if (auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld())) Clock->Cancel(CostDeadlineHandle);
        CostDeadlineHandle = 0;
    }
    if (auto* Controls=BoundControls.Get()) Controls->OnCameraAdjustmentChanged.Remove(CameraAdjustmentChanged);
    if (auto *Inventory = Equipment.Get()) Inventory->OnEquipmentChanged.Remove(EquipmentChanged);
    Equipment.Reset();
    Secondary = ESecondary::None;
    if (SecondaryHint) SecondaryHint->SetVisibility(ESlateVisibility::Collapsed);
    CameraAdjustmentChanged.Reset();
    BoundControls.Reset();
    if (CameraAdjustmentHint) CameraAdjustmentHint->SetVisibility(ESlateVisibility::Collapsed);
    if (auto* PC=Cast<AMythicPlayerController>(BoundController.Get())) PC->OnLocalGameplayOwnerChanged.Remove(OwnerChanged);
    if (auto* PC=BoundController.Get()) PC->OnPossessedPawnChanged.RemoveDynamic(this,&ThisClass::HandlePawnChanged);
    if (auto *Component = Skills.Get()) {
        Component->OnSkillsChanged.RemoveDynamic(this, &ThisClass::QueueRefresh);
        Component->OnCooldownChanged().RemoveAll(this);
    }
    if (auto* Component=ASC.Get()) {
        Component->OnVitalRateChanged.RemoveAll(this);
        Component->RegisterGenericGameplayTagEvent().Remove(TagsChanged); Component->OnAbilityProjectionChanged.Remove(ProjectionChanged);
        for (const auto& Pair:AttributeListeners) Component->GetGameplayAttributeValueChangeDelegate(Pair.Key).Remove(Pair.Value);
    }
    AttributeListeners.Reset(); ASC.Reset(); Skills.Reset(); BoundController.Reset();
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(CooldownTimer);
    for (auto& Cell:Cells) {
        ++Cell.IconRevision; if (Cell.IconLoad) Cell.IconLoad->CancelHandle(); Cell.IconLoad.Reset(); Cell.IconPath.Reset();
        Cell.Definition=nullptr; Cell.Cooldown={}; Cell.ShownSeconds=INDEX_NONE;
        Cell.Icon->SetBrushFromTexture(nullptr); Cell.Icon->SetVisibility(ESlateVisibility::Collapsed);
        Cell.Sweep->SetVisibility(ESlateVisibility::Collapsed); Cell.Sweep->ForceVolatile(false);
        Cell.Countdown->SetVisibility(ESlateVisibility::Collapsed);
        Cell.Plate->SetBrush(LockedPlate);
        FMythicUIStyle::SetOptionalText(Cell.State, NSLOCTEXT("Mythic","AbilityHudPending","…"), FMythicUIStyle::Get().Ink);
    }
}

void UMythicAbilityHudWidget::NativeDestruct() {
    bConstructed=false; Unbind();
    if (GetWorld()) { GetWorld()->GetTimerManager().ClearTimer(BindRetry); GetWorld()->GetTimerManager().ClearTimer(RefreshTimer); GetWorld()->GetTimerManager().ClearTimer(CooldownTimer); }
    bRefreshQueued=false;
    for (auto& Cell:Cells) { ++Cell.IconRevision; if (Cell.IconLoad) Cell.IconLoad->CancelHandle(); Cell.IconLoad.Reset(); Cell.IconPath.Reset(); Cell.Definition=nullptr; }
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
    if (CameraAdjustmentHint) CameraAdjustmentHint->SetVisibility(bOpen ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (bOpen && SecondaryHint) SecondaryHint->SetVisibility(ESlateVisibility::Collapsed);
    else QueueRefresh();
}

void UMythicAbilityHudWidget::HandleEquipmentChanged() {
    bEquipmentChanged = true;
    QueueRefresh();
}

void UMythicAbilityHudWidget::RefreshSecondary(bool bAcceptsInput) {
    if (bEquipmentChanged) {
        bEquipmentChanged = false;
        FGuid Item;
        const auto *Action = MythicWeaponAction::EquippedSecondary(Equipment.Get(), Item);
        Secondary = !Action ? ESecondary::None : Action->IsA<UWeaponBlockFragment>() ? ESecondary::Guard : ESecondary::Heavy;
    }
    const auto *System = ASC.Get();
    if (!bAcceptsInput || !Equipment.IsValid() || Secondary == ESecondary::None || CameraAdjustmentHint->IsVisible()
        || System->HasMatchingGameplayTag(GAS_DEBUFF_STUNNED) || System->HasMatchingGameplayTag(GAS_DEBUFF_FROZEN)) {
        SecondaryHint->SetVisibility(ESlateVisibility::Collapsed);
        return;
    }
    const bool bGuarding = Secondary == ESecondary::Guard && System->HasMatchingGameplayTag(GAS_STATE_GUARDING);
    const auto &Style = FMythicUIStyle::Get();
    const FText Caption = Secondary == ESecondary::Heavy ? NSLOCTEXT("Mythic", "HeavyAttackHint", "Heavy attack")
        : bGuarding ? NSLOCTEXT("Mythic", "GuardingHint", "Guarding") : NSLOCTEXT("Mythic", "HoldToGuardHint", "Hold to guard");
    FMythicUIStyle::SetOptionalText(SecondaryLabel, Caption, bGuarding ? Style.AccentBright : Style.Ink);
    SecondaryHint->SetVisibility(ESlateVisibility::HitTestInvisible);
}
void UMythicAbilityHudWidget::HandleOwnerChanged() { if (!BindToLocalPlayer()) RetryBinding(); QueueRefresh(); }
void UMythicAbilityHudWidget::HandlePawnChanged(APawn*,APawn*) { HandleOwnerChanged(); }
void UMythicAbilityHudWidget::HandleTagChanged(FGameplayTag,int32) { QueueRefresh(); }
void UMythicAbilityHudWidget::HandleAttributeChanged(const FOnAttributeChangeData&) { QueueRefresh(); }
void UMythicAbilityHudWidget::RefreshIcon(int32 Index,const FSoftObjectPath& Path) {
    auto& Cell=Cells[Index]; if (Cell.IconPath==Path) return;
    Cell.IconPath=Path; const uint32 Revision=++Cell.IconRevision;
    if (Cell.IconLoad) Cell.IconLoad->CancelHandle(); Cell.IconLoad.Reset();
    Cell.Icon->SetBrushFromTexture(nullptr); Cell.Icon->SetVisibility(ESlateVisibility::Collapsed);
    if (Path.IsNull()) return;
    auto SetLoaded=[this,Index,Path,Revision]() {
        if (!bConstructed || !Cells.IsValidIndex(Index) || Cells[Index].IconRevision!=Revision || Cells[Index].IconPath!=Path) return;
        if (auto* Texture=Cast<UTexture2D>(Path.ResolveObject())) { Cells[Index].Icon->SetBrushFromTexture(Texture); Cells[Index].Icon->SetVisibility(ESlateVisibility::HitTestInvisible); }
    };
    if (Path.ResolveObject()) SetLoaded();
    else Cell.IconLoad=UAssetManager::GetStreamableManager().RequestAsyncLoad(Path,FStreamableDelegate::CreateWeakLambda(this,SetLoaded));
}

void UMythicAbilityHudWidget::Refresh() {
    bRefreshQueued=false;
    if (!bConstructed || !GetWorld()) return;
    auto* Component=ASC.Get(); auto* OwnerSkills=Skills.Get();
    const auto* PS=GetOwningPlayer() ? GetOwningPlayer()->GetPlayerState<AMythicPlayerState>() : nullptr;
    if (!Component || !OwnerSkills || !PS || PS->GetMythicAbilitySystemComponent()!=Component || PS->GetSkillComponent()!=OwnerSkills) {
        if (!BindToLocalPlayer()) RetryBinding(); return;
    }
    const FTimespan Now = FTimespan::FromSeconds(UMythicClockSubsystem::ServerSeconds(*GetWorld()));
    bool Timed=false;
    double CostDelay = 0.;
    const bool bMovingVitals = Component->HasActiveVitalRates();
    const auto &Style = FMythicUIStyle::Get();
    const auto *Character = GetOwningPlayerPawn<AMythicCharacter>();
    const bool bLoaded = OwnerSkills->IsReady();
    const bool bAcceptsInput = bLoaded && Character && Component->GetAvatarActor() == Character && Component->CanAcceptAbilityInput();
    RefreshSecondary(bAcceptsInput);
    for (int32 Index=0;Index<Cells.Num();++Index) {
        auto& Cell=Cells[Index]; Cell.Definition=OwnerSkills->GetSkillInSlot(Index);
        RefreshIcon(Index,Cell.Definition ? Cell.Definition->Icon.ToSoftObjectPath() : FSoftObjectPath{});
        const auto *Window = OwnerSkills->GetWindow(Index);
        Cell.Cooldown = OwnerSkills->GetCooldown(Cell.Definition);
        const float Remaining = Cell.Cooldown.Remaining(Now).GetTotalSeconds();
        if (Remaining > 0.f) Timed = true;
        else Cell.Cooldown = {};
        const bool Active = Window && Window->IsActive();
        double Delay = 0.;
        const bool Ready = Window && bAcceptsInput && !Active && Remaining <= 0.f
            && Window->CanStart(bMovingVitals ? &Delay : nullptr);
        if (Delay > 0. && (CostDelay == 0. || Delay < CostDelay)) CostDelay = Delay;

        const bool bUnavailable = !bLoaded || !OwnerSkills->IsSlotUnlocked(Index)
            || (Cell.Definition && !Active && !Ready && Remaining <= 0.f);
        Cell.Plate->SetBrush(bUnavailable ? LockedPlate : SlotPlate);
        FText State;
        if (!bLoaded) State = NSLOCTEXT("Mythic","AbilityHudPending","…");
        else if (!Cell.Definition && !bUnavailable) State = NSLOCTEXT("Mythic","AbilityHudEmpty","Empty");
        FMythicUIStyle::SetOptionalText(Cell.State, State, Style.Ink);
        Cell.Icon->SetColorAndOpacity(Ready || (Active && Remaining <= 0.f) ? FLinearColor::White : Style.InkLabel);
        Cell.Sweep->SetVisibility(Remaining>0 ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed); Cell.Sweep->ForceVolatile(Remaining>0);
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

void UMythicAbilityHudWidget::AdvanceCooldowns() {
    if (!bConstructed || !GetWorld()) return;
    const FTimespan Now = FTimespan::FromSeconds(UMythicClockSubsystem::ServerSeconds(*GetWorld()));
    bool Timed = false, Expired = false;
    for (auto& Cell:Cells) {
        const float Remaining = Cell.Cooldown.Remaining(Now).GetTotalSeconds();
        Timed |= Remaining > 0.f;
        if (!Cell.Cooldown.GetDuration().IsZero() && Remaining <= 0.f) {
            Cell.Cooldown = {};
            Expired = true;
            Cell.Sweep->SetVisibility(ESlateVisibility::Collapsed);
            Cell.Sweep->ForceVolatile(false);
        }
        const int32 Seconds=Remaining>0 ? FMath::Max(1,FMath::CeilToInt(Remaining)) : 0;
        if (Cell.ShownSeconds != Seconds) {
            Cell.ShownSeconds = Seconds;
            const auto Text = Seconds > 0 ? FText::AsNumber(Seconds) : FText::GetEmpty();
            FMythicUIStyle::SetOptionalText(Cell.Countdown, Text, FMythicUIStyle::Get().Ink);
        }
        if (Cell.SweepMaterial && Remaining > 0.f) {
            const float Duration = Cell.Cooldown.GetDuration().GetTotalSeconds();
            Cell.SweepMaterial->SetScalarParameterValue(TEXT("Progress"), 1.f - Remaining / Duration);
        }
    }
    if (!Timed) GetWorld()->GetTimerManager().ClearTimer(CooldownTimer);
    if (Expired) QueueRefresh(); // Re-query authority once at the expiry edge, never from every cosmetic beat.
}
