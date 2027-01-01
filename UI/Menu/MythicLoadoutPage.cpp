// Copyright Stellar Games. All Rights Reserved.

#include "MythicLoadoutPage.h"

#include "CommonButtonBase.h"
#include "CommonTextBlock.h"
#include "CommonInputSubsystem.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Components/RichTextBlock.h"
#include "UI/Inventory/MythicItemComparisonPresentation.h"
#include "UI/Settings/MythicUserSettings.h"
#include "Blueprint/WidgetNavigation.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Texture2D.h"
#include "Stats/MythicTags_Stats.h"
#include "Player/Proficiency/MythicProficiencyLevels.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicStatComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameFramework/PlayerState.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "UI/Widgets/MythicBarWidget.h"
#include "Misc/App.h"
#include "Mythic/Mythic.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Progression/MythicAchievementSet.h"
#include "Progression/MythicUnlockRuleSet.h"
#include "Progression/Runes/MythicRuneComponent.h"
#include "Progression/Runes/MythicRuneDefinition.h"
#include "Settings/MythicValuesSettings.h"
#include "TimerManager.h"
#include "UI/Menu/MythicAbilityPickerWidget.h"
#include "UI/Menu/MythicRunePickerWidget.h"
#include "UI/Menu/MythicRuneSocketWidget.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/ViewModels/MythicRuneDescriber.h"
#include "UI/Inventory/MythicBackpackWidget.h"
#include "Components/TileView.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "Layout/WidgetPath.h"
#include "UI/Widgets/MythicStatSheetWidget.h"

float UMythicLoadoutPage::FrameWearer(UWidget &Loadout, bool bEmpty) {
    const auto Fit = [this, bEmpty](UWidget *Gap) {
        auto *Column = CastChecked<UHorizontalBoxSlot>(Gap->Slot);
        auto Size = Column->GetSize();
        const float Original = OriginalWeights.FindOrAdd(Column, Size.Value);
        Size.Value = bEmpty ? Original * EmptyPackStretch : Original;
        Column->SetSize(Size);
        return Original;
    };
    Fit(WorldGap);
    Fit(LookAtCharacter);
    if (AbilityPicker) {
        Fit(AbilityPicker->Spacer_L);
        Fit(AbilityPicker->FieldSpace);
    }
    if (RunePicker) {
        Fit(RunePicker->Spacer_L);
        Fit(RunePicker->FieldSpace);
    }
    // The pack and reading sheet fill one unit together.
    const float Share = Fit(&Loadout);
    const float Centre = FMythicUIStyle::Get().PackSubjectX;
    return bEmpty ? Centre * EmptyPackStretch / (Share * EmptyPackStretch + 1.f - Share) : Centre;
}

void UMythicLoadoutPage::NativeConstruct() {
    if (!AbilityPicker && AbilityPickerClass && GetOwningLocalPlayer()) AbilityPicker=CharacterPool.GetOrCreateInstance<UMythicAbilityPickerWidget>(AbilityPickerClass);
    BuildAbilitySockets();
    BuildSockets();
    if (!RunePicker && RunePickerClass && GetOwningLocalPlayer()) {
        RunePicker = CharacterPool.GetOrCreateInstance<UMythicRunePickerWidget>(RunePickerClass);
    }

    const auto Observe = [this](UCommonActivatableWidget *Picker) {
        if (!Picker) return;
        Picker->OnActivated().RemoveAll(this);
        Picker->OnDeactivated().RemoveAll(this);
        Picker->OnActivated().AddUObject(this, &ThisClass::TogglePickerCommands);
        Picker->OnDeactivated().AddUObject(this, &ThisClass::TogglePickerCommands);
    };
    Observe(AbilityPicker);
    Observe(RunePicker);

    Super::NativeConstruct();

    if (StatPanel && SummaryHost) StatPanel->PresentSummary(*SummaryHost);
    UpdateAttributeFocus();
}

void UMythicLoadoutPage::NativeOnInitialized() {
    Super::NativeOnInitialized();
    AttributesButton->OnClicked().AddUObject(this, &ThisClass::OpenAttributes);
    EditButton->OnClicked().AddWeakLambda(this, [this] { OnCustomize.ExecuteIfBound(); });
    AttributesButton->OnHovered().AddWeakLambda(this, [this] {
        if (bPresented && !IsReading() && !HasPicker() && UMythicUIActionRouter::IsPointerMoving(GetOwningLocalPlayer())) {
            AttributesButton->SetUserFocus(GetOwningPlayer());
        }
        UpdateAttributeFocus();
    });
    AttributesButton->OnUnhovered().AddUObject(this, &ThisClass::UpdateAttributeFocus);
    AttributesButton->OnFocusReceived().AddUObject(this, &ThisClass::UpdateAttributeFocus);

    EditButton->OnHovered().AddUObject(this, &ThisClass::RefreshControlFocus);
    EditButton->OnUnhovered().AddUObject(this, &ThisClass::RefreshControlFocus);
    EditButton->OnFocusReceived().AddUObject(this, &ThisClass::RefreshControlFocus);
    EditButton->OnFocusLost().AddUObject(this, &ThisClass::RefreshControlFocus);
    AttributesButton->OnFocusLost().AddUObject(this, &ThisClass::UpdateAttributeFocus);
}

void UMythicLoadoutPage::UpdateAttributeFocus() {
    const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    const bool bPointer = AttributesButton->IsHovered() && Input
        && Input->GetCurrentInputType() == ECommonInputType::MouseAndKeyboard;
    const bool bFocused = AttributesButton->HasUserFocus(GetOwningPlayer())
        || AttributesButton->HasUserFocusedDescendants(GetOwningPlayer());
    const bool bHot = bPointer || bFocused || IsReading();
    if (bHot && bPresented && !AttributeFocus->IsVisible() && !IsReading()) {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
    }
    UMythicUIManagerSubsystem::Transition(AttributeFocus,
        bHot ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicLoadoutPage::TogglePickerCommands() {
    const bool bPicker = HasPicker();
    if (bPicker) DismissPreview();
    else UpdatePreview();
    RefreshActions();
    UMythicInterfaceAudioSubsystem::Respond(this, bPicker ? EMythicInterfaceSound::Open : EMythicInterfaceSound::Back);
}

void UMythicLoadoutPage::BindProgression() {
    if (bProgressionBound) {
        return;
    }
    const APlayerController *PC = GetOwningPlayer();
    if (!PC) {
        return;
    }
    auto *Stats = UMythicStatComponent::Find(UMythicCombatComponent::Find(PC->PlayerState));
    if (!Stats) {
        return;
    }

    Stats->OnStatChanged.AddUObject(this, &ThisClass::HandleStatChanged);
    bProgressionBound = true;
}

void UMythicLoadoutPage::UnbindProgression() {
    if (!bProgressionBound) {
        return;
    }
    if (const APlayerController *PC = GetOwningPlayer()) {
        if (auto *Stats = UMythicStatComponent::Find(UMythicCombatComponent::Find(PC->PlayerState))) {
            Stats->OnStatChanged.RemoveAll(this);
        }
    }
    bProgressionBound = false;
}

void UMythicLoadoutPage::HandleStatChanged(const FMythicStat &Stat, float, float) {
    if (Stat == STAT_OVERALL_XP || Stat == STAT_OVERALL_XP_MAX) RefreshHeader();
}

void UMythicLoadoutPage::RefreshHeader() {
    const AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer());
    if (!PC) {
        return;
    }

    if (Txt_CharacterName) {
        const auto *Player = PC->GetPlayerState<AMythicPlayerState>();
        const FText Name = Player ? Player->GetRosterName() : FText::GetEmpty();
        Txt_CharacterName->SetText(Name);
        FMythicUIStyle::Describe(*EditButton, Name.IsEmpty()
            ? NSLOCTEXT("MythicLoadout", "CustomizeSelf", "Customize appearance")
            : FText::Format(NSLOCTEXT("MythicLoadout", "CustomizeName", "Customize appearance of {0}"), Name));
    }

    const int32 Level = PC->GetPlayerLevel();
    if (Txt_Level && Level != LastShownLevel) {
        LastShownLevel = Level;
        Txt_Level->SetText(FText::Format(NSLOCTEXT("Mythic", "CharLevel", "Level {0}"), FText::AsNumber(Level)));
    }

    float Current = 0.0f;
    float Max = 0.0f;
    if (const APlayerState *PS = PC->PlayerState) {
        if (const UMythicCombatComponent *ASC = UMythicCombatComponent::Find(
                const_cast<APlayerState *>(PS))) {
            Current = UMythicStatComponent::Read(ASC, STAT_OVERALL_XP);
            Max = UMythicStatComponent::Read(ASC, STAT_OVERALL_XP_MAX);
        }
    }

    const bool bProgressionLive = Max > 0.0f;
    const float Fraction = bProgressionLive ? FMath::Clamp(PC->GetPlayerLevelProgress(), 0.0f, 1.0f) : 0.0f;

    if (LevelTrack) {
        LevelTrack->SetVisibility(bProgressionLive ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
        if (bProgressionLive) LevelTrack->SetPercent(Fraction);
    }
    if (Txt_XpValue) {
        if (bProgressionLive) {
            // The bar measures progress within the current level.
            int32 WindowLevel = 1;
            float IntoLevel = 0.0f;
            float LevelSpan = 0.0f;
            MythicProficiencyLevels::GetLevelXpWindow(Current, Max, WindowLevel, IntoLevel, LevelSpan);
            Txt_XpValue->SetVisibility(ESlateVisibility::HitTestInvisible);
            Txt_XpValue->SetText(FText::Format(NSLOCTEXT("Mythic", "CharXp", "{0} / {1}"),
                                               FText::AsNumber(FMath::FloorToInt(LevelSpan > 0.0f ? IntoLevel : Current)),
                                               FText::AsNumber(FMath::CeilToInt(LevelSpan > 0.0f ? LevelSpan : Max))));
        }
        else {
            Txt_XpValue->SetVisibility(ESlateVisibility::Collapsed);
        }
    }
}

void UMythicLoadoutPage::Present(UMythicBackpackWidget &Pack,
        const TDelegate<bool(UMythicLoadoutChoice *)> &DeferPointer) {
    ActivePack = &Pack;
    Pack.MountGear(CharacterInfo, Oaths, Arts);
    bPresented = true;
    FocusedSocket = INDEX_NONE;
    BindingSlot = INDEX_NONE;
    KitPreview->SetVisibility(ESlateVisibility::Collapsed);
    ClearRuneNote();
    RefreshControlFocus();
    StatPanel->CloseBreakdown();
    LoadoutLayout->SetVisibility(ESlateVisibility::Collapsed);
    if (!RosterSource.IsValid()) {
        RosterSource = GetWorld()->GetGameState<AMythicGameState>();
        if (RosterSource.IsValid()) RosterSource->OnRosterChanged.AddUObject(this, &ThisClass::RefreshHeader);
    }
    BindProgression();
    BindRunes();
    RefreshHeader();
    bSocketsDrawn = false;
    RefreshAbilitySockets();
    RefreshSockets();
    for (const auto &Socket : Sockets) Socket.Widget->DeferPointer = DeferPointer;
    for (UMythicRuneSocketWidget *Ability : AbilitySockets) Ability->DeferPointer = DeferPointer;
    ConnectControls(Pack);
    UpdateAttributeFocus();
}

void UMythicLoadoutPage::Disconnect() {
    bPresented = false;
    if (StatPanel) StatPanel->CloseBreakdown();
    DismissPreview();
    OnChanged.Unbind();
    OnCustomize.Unbind();
    for (const auto &Socket : Sockets) Socket.Widget->DeferPointer.Unbind();
    for (UMythicRuneSocketWidget *Ability : AbilitySockets) Ability->DeferPointer.Unbind();
    if (auto *Pack = ActivePack.Get()) Pack->MountGear(nullptr, nullptr, nullptr);
    ActivePack.Reset();
    UnbindSkills();
    UnbindRunes();
    if (RosterSource.IsValid()) RosterSource->OnRosterChanged.RemoveAll(this);
    RosterSource.Reset();
    UnbindProgression();
}

void UMythicLoadoutPage::NativeDestruct() {
    Disconnect();
    Super::NativeDestruct();
}

void UMythicLoadoutPage::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    CharacterPool.ReleaseAllSlateResources();
}

UWidget *UMythicLoadoutPage::AbilityFocus() const {
    return AbilitySockets.IsEmpty() ? nullptr : AbilitySockets[0]->GetFocusWidget();
}

UWidget *UMythicLoadoutPage::RuneFocus() const {
    auto *First = GetSocketWidget(0);
    return First ? First->GetFocusWidget() : nullptr;
}

UWidget *UMythicLoadoutPage::StatsFocus() const {
    return AttributesButton;
}

UWidget *UMythicLoadoutPage::EditFocus() const {
    return EditButton;
}

bool UMythicLoadoutPage::OwnsFocus(const FWidgetPath &Path) const {
    const UWidget *Parts[] = {this, CharacterInfo, Oaths, Arts};
    for (const UWidget *Part : Parts) {
        if (Part && Path.ContainsWidget(Part->GetCachedWidget().Get())) return true;
    }
    return false;
}

UWidget *UMythicLoadoutPage::FocusedControl() const {
    if (IsReading()) return StatPanel;
    const auto Focused = [this](const UWidget *Widget) {
        return Widget && (Widget->HasUserFocus(GetOwningPlayer()) || Widget->HasUserFocusedDescendants(GetOwningPlayer()));
    };
    for (auto *Button : {EditButton.Get(), AttributesButton.Get()}) {
        if (Focused(Button)) return Button;
    }
    for (const auto &Mark : AbilitySockets) {
        if (Focused(Mark)) return Mark->GetFocusWidget();
    }
    for (const auto &Socket : Sockets) {
        if (Focused(Socket.Widget)) return Socket.Widget->GetFocusWidget();
    }
    return nullptr;
}

bool UMythicLoadoutPage::HasControlFocus() const {
    const UWidget *Parts[] = {this, CharacterInfo, Oaths, Arts};
    for (const UWidget *Part : Parts) {
        if (Part && (Part->HasUserFocus(GetOwningPlayer()) || Part->HasUserFocusedDescendants(GetOwningPlayer()))) return true;
    }
    return false;
}

void UMythicLoadoutPage::RefreshControlFocus() {
    const bool bHot = EditButton->IsHovered() || EditButton->HasUserFocus(GetOwningPlayer())
        || EditButton->HasUserFocusedDescendants(GetOwningPlayer());
    if (bHot && !EditFocusLight->IsVisible()) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
    UMythicUIManagerSubsystem::Transition(EditFocusLight,
        bHot ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

FText UMythicLoadoutPage::DescribePlacement(int32 Source, int32 Target, const FText &Current) {
    if (Source == Target) return FText();
    if (Source == INDEX_NONE) {
        return Current.IsEmpty() ? FText() :
            FText::Format(NSLOCTEXT("MythicLoadout", "Replace", "Replaces {0}"), Current);
    }
    const FText Position = FText::AsNumber(Source + 1);
    return Current.IsEmpty()
        ? FText::Format(NSLOCTEXT("MythicLoadout", "MoveFrom", "From slot {0}"), Position)
        : FText::Format(NSLOCTEXT("MythicLoadout", "SwapFrom", "From slot {0} · Swap with {1}"), Position, Current);
}

FText UMythicLoadoutPage::FocusLabel() const {
    const auto Focused = [this](UWidget *Button) {
        return Button->HasUserFocus(GetOwningPlayer()) || Button->HasUserFocusedDescendants(GetOwningPlayer());
    };
    if (Focused(EditButton)) return NSLOCTEXT("MythicLoadout", "Edit", "Customize");
    if (Focused(AttributesButton)) return NSLOCTEXT("MythicLoadout", "Stats", "All stats");
    if (FocusedSocket != INDEX_NONE) return NSLOCTEXT("MythicLoadout", "Rune", "Choose rune");
    if (BindingSlot != INDEX_NONE) return NSLOCTEXT("MythicLoadout", "Ability", "Choose ability");
    return FText();
}

void UMythicLoadoutPage::ConnectControls(UMythicBackpackWidget &Pack) {
    using Nav = EUINavigation;
    UWidget *Bag = Pack.GetPackGrid();
    FCustomWidgetNavigationDelegate ReturnToBag;
    ReturnToBag.BindDynamic(&Pack, &UMythicBackpackWidget::ReturnToPockets);
    UWidget *Tabs = Pack.GetCategories();
    Tabs->SetNavigationRuleExplicit(Nav::Up, AttributesButton);
    AttributesButton->SetNavigationRuleExplicit(Nav::Down, Tabs);
    AttributesButton->SetNavigationRuleExplicit(Nav::Up, EditButton);
    EditButton->SetNavigationRuleExplicit(Nav::Down, AttributesButton);

    UWidget *Previous = nullptr;
    for (UMythicRuneSocketWidget *Mark : AbilitySockets) {
        UWidget *Button = Mark->GetFocusWidget();
        Button->SetNavigationRuleCustom(Nav::Up, ReturnToBag);
        if (Previous) {
            Previous->SetNavigationRuleExplicit(Nav::Right, Button);
            Button->SetNavigationRuleExplicit(Nav::Left, Previous);
        }
        Previous = Button;
    }
    UWidget *LastAbility = Previous;
    if (LastAbility) LastAbility->SetNavigationRuleExplicit(Nav::Right, Pack.GetWeapon());
    Previous = Tabs;
    for (const auto &Socket : Sockets) {
        UWidget *Button = Socket.Widget->GetFocusWidget();
        Button->SetNavigationRuleExplicit(Nav::Up, Previous);
        Button->SetNavigationRuleCustom(Nav::Left, ReturnToBag);
        Button->SetNavigationRuleExplicit(Nav::Right, Pack.GetArmour());
        if (Previous != Tabs) Previous->SetNavigationRuleExplicit(Nav::Down, Button);
        Previous = Button;
    }
    if (Previous != Tabs) {
        if (LastAbility) {
            Previous->SetNavigationRuleExplicit(Nav::Down, LastAbility);
            LastAbility->SetNavigationRuleExplicit(Nav::Up, Previous);
        }
        Bag->SetNavigationRuleExplicit(Nav::Right, RuneFocus());
        Pack.GetArmour()->SetNavigationRuleExplicit(Nav::Left, RuneFocus());
        if (LastAbility) Pack.GetWeapon()->SetNavigationRuleExplicit(Nav::Left, LastAbility);
    }
}

bool UMythicLoadoutPage::HasPicker() const {
    return (AbilityPicker && AbilityPicker->IsActivated()) || (RunePicker && RunePicker->IsActivated());
}

bool UMythicLoadoutPage::CanRemove() const {
    const auto *Socket = GetSocketWidget(FocusedSocket);
    if (!Socket || Socket->GetState() != EMythicRuneSocketState::Filled) return false;
    // CommonInput can move a virtual pointer during the same event as a hardware change.
    const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    return (Input && Input->GetCurrentInputType() == ECommonInputType::MouseAndKeyboard && Socket->IsHovered())
        || Socket->HasUserFocusedDescendants(GetOwningPlayer());
}

bool UMythicLoadoutPage::IsSealed() const {
    if (AbilitySockets.IsValidIndex(BindingSlot)) {
        return AbilitySockets[BindingSlot]->GetState() == EMythicRuneSocketState::Sealed;
    }
    const auto *Socket = GetSocketWidget(FocusedSocket);
    return Socket && Socket->GetState() == EMythicRuneSocketState::Sealed;
}

void UMythicLoadoutPage::RefreshActions() {
    if (bPresented) OnChanged.ExecuteIfBound();
}

void UMythicLoadoutPage::ConfirmChoice() {
    if (!bPresented || HasPicker()) return;
    const auto Focused = [this](const UWidget *Widget) {
        return Widget && (Widget->HasUserFocus(GetOwningPlayer()) || Widget->HasUserFocusedDescendants(GetOwningPlayer()));
    };
    if (Focused(EditButton)) { OnCustomize.ExecuteIfBound(); return; }
    if (Focused(AttributesButton)) return OpenAttributes();
    if (IsReading() && Focused(StatPanel)) return ReturnToMeasures();
    for (int32 Index = 0; Index < AbilitySockets.Num(); ++Index) {
        if (Focused(AbilitySockets[Index])) return OpenAbilityPicker(Index);
    }
    for (const auto &Socket : Sockets) {
        if (Focused(Socket.Widget)) return HandleSocketPressed(Socket.SlotIndex);
    }
    if (HasControlFocus()) return;
    const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    if (!Input || Input->GetCurrentInputType() != ECommonInputType::MouseAndKeyboard) return;
    if (FocusedSocket != INDEX_NONE) return HandleSocketPressed(FocusedSocket);
    if (BindingSlot != INDEX_NONE) OpenAbilityPicker(BindingSlot);
}

void UMythicLoadoutPage::RemoveRune() {
    if (bPresented && !HasPicker() && CanRemove()) HandleSocketAltPressed(FocusedSocket);
}

bool UMythicLoadoutPage::IsReading() const {
    return StatPanel && StatPanel->IsReading();
}

void UMythicLoadoutPage::OpenAttributes() {
    if (IsReading()) {
        ReturnToMeasures();
        return;
    }
    DismissPreview();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);
    UMythicUIManagerSubsystem::Transition(LoadoutLayout, ESlateVisibility::SelfHitTestInvisible);
    StatPanel->OpenBreakdown();
    UpdateAttributeFocus();
    RefreshActions();
}

void UMythicLoadoutPage::LeaveAttributes() {
    if (!IsReading()) return;
    StatPanel->CloseBreakdown();
    UMythicUIManagerSubsystem::Transition(LoadoutLayout, ESlateVisibility::Collapsed);
    UpdateAttributeFocus();
    RefreshActions();
}

void UMythicLoadoutPage::ReturnToMeasures() {
    LeaveAttributes();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Back);
    AttributesButton->SetUserFocus(GetOwningPlayer());
}

bool UMythicLoadoutPage::TryHandleNestedBackAction() {
    if (AbilityPicker && AbilityPicker->IsOnLayer()) {
        AbilityPicker->Close();
        return true;
    }
    if (!IsReading()) return false;
    ReturnToMeasures();
    return true;
}

FReply UMythicLoadoutPage::NativeOnAnalogValueChanged(const FGeometry &Geometry, const FAnalogInputEvent &Event) {
    const auto &Style = FMythicUIStyle::Get();
    const float Speed = Event.GetAnalogValue();
    if (IsReading() && Event.GetKey() == EKeys::Gamepad_RightY && FMath::Abs(Speed) >= Style.DetailStickThreshold
        && StatPanel->ScrollBy(-Speed * Style.DetailScrollSpeed * float(FApp::GetDeltaTime()))) {
        return FReply::Handled();
    }
    return Super::NativeOnAnalogValueChanged(Geometry, Event);
}

void UMythicLoadoutPage::BuildSockets() {
    if (!SocketStrip || Sockets.Num() > 0 || !GetOwningPlayer()) {
        return;
    }
    if (!SocketClass) {
        UE_LOG(Myth, Warning, TEXT("Runes: %s has no SocketClass; the socket strip stays empty."), *GetName());
        return;
    }
    for (int32 i = 0; i < FMath::Clamp(SocketCount, 1, 8); ++i) {
        UMythicRuneSocketWidget *Widget = CharacterPool.GetOrCreateInstance<UMythicRuneSocketWidget>(SocketClass);
        if (!Widget) {
            continue;
        }
        FMythicRuneSocket Socket;
        Socket.SlotIndex = i;
        Socket.Widget = Widget;
        Widget->SetSlotIndex(i);
        Widget->SetInteractive(true);
        Widget->OnPressed.AddUniqueDynamic(this, &UMythicLoadoutPage::HandleSocketPressed);
        Widget->OnAltPressed.AddUniqueDynamic(this, &UMythicLoadoutPage::HandleSocketAltPressed);
        Widget->OnFocusChanged.AddUniqueDynamic(this, &UMythicLoadoutPage::PreviewRune);

        if (UVerticalBoxSlot *CellSlot = Cast<UVerticalBoxSlot>(SocketStrip->AddChild(Widget))) {
            // Keep the carved stones at their designed size. The strip scales as a whole on short screens.
            CellSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
            CellSlot->SetHorizontalAlignment(HAlign_Center);
            CellSlot->SetVerticalAlignment(VAlign_Center);
        }
        Sockets.Add(Socket);
    }
    bSocketsDrawn = false;
    RefreshSockets();
}

void UMythicLoadoutPage::RefreshSockets() {
    const UMythicRuneComponent *Runes = FindRuneComponent();

    for (FMythicRuneSocket &Socket : Sockets) {
        if (!Socket.Widget) {
            continue;
        }
        const bool bUnlocked = Runes && Runes->IsSlotUnlocked(Socket.SlotIndex);
        const UMythicRuneDefinition *Worn = Runes ? Runes->GetRuneInSlot(Socket.SlotIndex) : nullptr;
        Socket.Widget->PresentBinding(bUnlocked, Worn, Worn ? ResolveRuneIcon(Worn) : nullptr, RuneCategoryColour(Worn),
                                      bSocketsDrawn && bPresented && !HasPicker() && Runes);
    }
    bSocketsDrawn = Sockets.Num() > 0;

    if (FocusedSocket != INDEX_NONE) UpdatePreview();
}

bool UMythicLoadoutPage::IsPreviewing() const {
    return bPresented && !IsReading() && !HasPicker() && (FocusedSocket != INDEX_NONE || BindingSlot != INDEX_NONE);
}

void UMythicLoadoutPage::DismissPreview() {
    FocusedSocket = BindingSlot = INDEX_NONE;
    UMythicUIManagerSubsystem::Transition(KitPreview, ESlateVisibility::Collapsed);
}

void UMythicLoadoutPage::SetPreview(const UMythicRuneSocketWidget &Mark, const FText &Title,
                                   const FText &Text, const FText &Level) {
    KitSymbol->SetBrush(Mark.PreviewBrush());
    KitTitle->SetText(Title);
    KitLevel->SetText(Level);
    KitLevel->SetVisibility(Level.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    const auto *Settings = UMythicUserSettings::Get();
    KitEffect->SetText(FMythicItemFacts::FormatEffect(Text, Settings && Settings->GetShowItemRollRanges()));
    KitEffect->SetVisibility(Text.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    UMythicUIManagerSubsystem::Transition(KitPreview, ESlateVisibility::HitTestInvisible);
}

void UMythicLoadoutPage::UpdatePreview() {
    if (!IsPreviewing()) {
        UMythicUIManagerSubsystem::Transition(KitPreview, ESlateVisibility::Collapsed);
        return;
    }
    if (BindingSlot != INDEX_NONE) return ReadAbility(BindingSlot);
    const auto *Socket = GetSocketWidget(FocusedSocket);
    if (!Socket) return DismissPreview();
    if (Socket->GetState() == EMythicRuneSocketState::Sealed) {
        FText Deed;
        const FText Requirement = SealedSocketLine(FocusedSocket, Deed);
        SetPreview(*Socket, NSLOCTEXT("MythicLoadout", "UnlockRune", "Locked rune slot"), Requirement);
        return;
    }
    const auto *Runes = FindRuneComponent();
    const auto *Worn = Runes ? Runes->GetRuneInSlot(FocusedSocket) : nullptr;
    if (Worn) SetPreview(*Socket, Worn->Name, UMythicRuneDescriber::DescribeBehaviour(Worn, Runes));
    else UMythicUIManagerSubsystem::Transition(KitPreview, ESlateVisibility::Collapsed);
}

FText UMythicLoadoutPage::SealedSocketLine(int32 SlotIndex, FText &OutDeedName) const {
    const UMythicValuesSettings *Settings = GetDefault<UMythicValuesSettings>();
    const UMythicUnlockRuleSet *Rules = Settings ? Settings->DefaultUnlockRuleSet.LoadSynchronous() : nullptr;
    const UMythicAchievementSet *Deeds = Settings ? Settings->DefaultAchievementSet.LoadSynchronous() : nullptr;
    return UMythicRuneDescriber::DescribeSealedSocket(SlotIndex, Rules, Deeds, OutDeedName);
}

UTexture2D *UMythicLoadoutPage::ResolveRuneIcon(const UMythicRuneDefinition *Rune) const {
    if (!Rune) {
        return nullptr;
    }
    if (RunePicker) {
        if (UTexture2D *Preloaded = RunePicker->FindPreloadedIcon(Rune)) {
            return Preloaded;
        }
    }
    return Rune->Icon.LoadSynchronous();
}

void UMythicLoadoutPage::ShowRuneNote(const FText &Trailing) {
    if (!Trailing.IsEmpty()) RuneNote->SetText(Trailing);
    UMythicUIManagerSubsystem::Transition(RuneNote,
        Trailing.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}

void UMythicLoadoutPage::ClearRuneNote() {
    if (const UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(RefusalNoticeTimer);
    }
    ShowRuneNote(FText::GetEmpty());
}

FLinearColor UMythicLoadoutPage::RuneCategoryColour(const UMythicRuneDefinition *Rune) const {
    if (Rune) {
        for (const FMythicRuneCategoryColour &Entry : RuneCategoryColours) {
            if (Entry.Category.IsValid() && Rune->CategoryTags.HasTag(Entry.Category)) {
                return Entry.Colour;
            }
        }
    }
    return FLinearColor::White;
}

UMythicRuneSocketWidget *UMythicLoadoutPage::GetSocketWidget(int32 SlotIndex) const {
    return Sockets.IsValidIndex(SlotIndex) ? Sockets[SlotIndex].Widget.Get() : nullptr;
}

UMythicRuneComponent *UMythicLoadoutPage::FindRuneComponent() const {
    const APlayerController *PC = GetOwningPlayer();
    const AMythicPlayerState *PS = PC ? PC->GetPlayerState<AMythicPlayerState>() : nullptr;
    return PS ? PS->GetRuneComponent() : nullptr;
}

void UMythicLoadoutPage::BindRunes() {
    UMythicRuneComponent *Runes = FindRuneComponent();
    if (!Runes) {
        return;
    }
    if (BoundRunes.IsValid() && BoundRunes.Get() != Runes) {
        UnbindRunes();
    }
    Runes->OnRunesChanged.AddUniqueDynamic(this, &UMythicLoadoutPage::HandleRunesChanged);
    Runes->OnRuneRefused.AddUniqueDynamic(this, &UMythicLoadoutPage::HandleRuneRefused);
    BoundRunes = Runes;
}

void UMythicLoadoutPage::UnbindRunes() {
    if (UMythicRuneComponent *Runes = BoundRunes.Get()) {
        Runes->OnRunesChanged.RemoveDynamic(this, &UMythicLoadoutPage::HandleRunesChanged);
        Runes->OnRuneRefused.RemoveDynamic(this, &UMythicLoadoutPage::HandleRuneRefused);
    }
    BoundRunes.Reset();
    if (const UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(RefusalNoticeTimer);
    }
}

void UMythicLoadoutPage::HandleRunesChanged() {
    RefreshSockets();
    RefreshActions();
}

void UMythicLoadoutPage::HandleRuneRefused(int32 SlotIndex, EMythicRuneRefusal Reason) {
    if (UMythicRuneSocketWidget *Socket = GetSocketWidget(SlotIndex)) {
        Socket->PlayRefuse();
    }
    ShowRuneNote(UMythicRuneComponent::DescribeRefusal(Reason, INDEX_NONE));
    if (const UWorld *World = GetWorld()) {
        World->GetTimerManager().SetTimer(
            RefusalNoticeTimer,
            FTimerDelegate::CreateUObject(this, &UMythicLoadoutPage::ClearRuneNote),
            RefusalNoticeSeconds, false);
    }
}

void UMythicLoadoutPage::HandleSocketPressed(int32 SlotIndex) {
    UMythicRuneSocketWidget *Socket = GetSocketWidget(SlotIndex);
    if (!Socket) {
        return;
    }
    if (Socket->GetState() == EMythicRuneSocketState::Sealed) {
        Socket->PlayRefuse();
        PreviewRune(SlotIndex, true);
        return;
    }
    LastOpenedSocket = SlotIndex;
    OpenSocketPicker(SlotIndex);
}

void UMythicLoadoutPage::HandleSocketAltPressed(int32 SlotIndex) {
    UMythicRuneSocketWidget *Socket = GetSocketWidget(SlotIndex);
    UMythicRuneComponent *Runes = FindRuneComponent();
    if (!Socket || !Runes || Socket->GetState() != EMythicRuneSocketState::Filled) {
        return;
    }
    // Wait for replication so a refused removal leaves the worn rune in place.
    Runes->ServerUnequipRune(SlotIndex);
}

void UMythicLoadoutPage::PreviewRune(int32 SlotIndex, bool bOn) {
    const auto *Socket = GetSocketWidget(SlotIndex);
    if (!Socket || !bPresented || HasPicker()) return;
    if (!bOn && SlotIndex != FocusedSocket) return;
    FocusedSocket = bOn ? SlotIndex : INDEX_NONE;
    if (bOn) {
        BindingSlot = INDEX_NONE;
        LeaveAttributes();
    }
    UpdatePreview();
    RefreshActions();
}
void UMythicLoadoutPage::OpenSocketPicker(int32 SlotIndex) {
    LastOpenedAbilitySocket=INDEX_NONE;
    if (!RunePicker) {
        UE_LOG(Myth, Warning, TEXT("Runes: socket %d has no rune picker to open."), SlotIndex);
        return;
    }
    RunePicker->ConfigureMenuDismissAction();
    RunePicker->OpenForSlot(SlotIndex, this);
}
