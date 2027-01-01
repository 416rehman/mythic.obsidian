#include "MythicRunePickerWidget.h"

#include "Animation/WidgetAnimation.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "CommonTextBlock.h"
#include "Components/Button.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/PanelWidget.h"
#include "Components/RichTextBlock.h"
#include "Components/ListView.h"
#include "System/MythicAssetManager.h"
#include "UI/Widgets/MythicCollectionBar.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "InputAction.h"
#include "TimerManager.h"

#include "Mythic/Mythic.h"
#include "Player/MythicPlayerState.h"
#include "Progression/MythicAchievementSet.h"
#include "Progression/MythicUnlockRuleSet.h"
#include "Progression/Runes/MythicRuneDefinition.h"
#include "Settings/MythicValuesSettings.h"
#include "UI/Menu/MythicLoadoutPage.h"
#include "UI/Menu/MythicRuneSocketWidget.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/ViewModels/MythicRuneDescriber.h"
#include "UI/Inventory/MythicItemComparisonPresentation.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicSectionHeader.h"

namespace {
FText RunePicker_SocketName(int32 SlotIndex) {
    return FText::Format(NSLOCTEXT("Mythic", "RunePickerSocketName", "Rune {0}"), FText::AsNumber(SlotIndex + 1));
}

FText RunePicker_SealedNotice(const FText &Deed) {
    return Deed.IsEmpty() ? FText() : FText::Format(NSLOCTEXT("Mythic", "RunePickerSealed", "Earn {0}"), Deed);
}

FText RunePicker_SealedLine(int32 SlotIndex, FText &OutDeed) {
    const UMythicValuesSettings *Settings = GetDefault<UMythicValuesSettings>();
    const UMythicUnlockRuleSet *Rules = Settings ? Settings->DefaultUnlockRuleSet.LoadSynchronous() : nullptr;
    const UMythicAchievementSet *Deeds = Settings ? Settings->DefaultAchievementSet.LoadSynchronous() : nullptr;
    return UMythicRuneDescriber::DescribeSealedSocket(SlotIndex, Rules, Deeds, OutDeed);
}
}

void UMythicRunePickerWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    SocketPool.ReleaseAllSlateResources();
}

void UMythicRunePickerWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();

    BuildLibrary();
    BuildStrip();
    PrepareCells();
    CollectionBar->Connect(*RuneList);
    CollectionBar->OnFilterChanged.BindUObject(this, &ThisClass::FilterCells);
    CollectionBar->OnControlsFocusChanged.BindUObject(this, &ThisClass::RefreshPrompts);
    RuneList->OnItemSelectionChanged().AddUObject(this, &ThisClass::SelectRune);
    for (UMythicRuneSocketWidget *Socket : StripSockets) {
        if (auto *Hit = Socket->GetFocusWidget()) Hit->SetNavigationRuleExplicit(EUINavigation::Down, RuneList);
    }

    if (DetailSocket) {
        DetailSocket->SetInteractive(false);
    }
    if (Dismiss) {
        Dismiss->OnClicked.AddUniqueDynamic(this, &UMythicRunePickerWidget::HandleDismissClicked);
    }
    if (OpenAnim) {
        FWidgetAnimationDynamicEvent Finished;
        Finished.BindDynamic(this, &UMythicRunePickerWidget::HandleOpenAnimFinished);
        BindToAnimationFinished(OpenAnim, Finished);
    }
    if (CloseAnim) {
        FWidgetAnimationDynamicEvent Finished;
        Finished.BindDynamic(this, &UMythicRunePickerWidget::HandleCloseAnimFinished);
        BindToAnimationFinished(CloseAnim, Finished);
    }
}

void UMythicRunePickerWidget::BuildLibrary() {
    if (Library.Num() > 0) {
        return;
    }
    FAssetRegistryModule &Module = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
    TArray<FAssetData> Assets;
    Module.Get().GetAssetsByClass(UMythicRuneDefinition::StaticClass()->GetClassPathName(), Assets);

    for (const FAssetData &Asset : Assets) {
        if (UMythicRuneDefinition *Rune = Cast<UMythicRuneDefinition>(Asset.GetAsset())) {
            Library.Add(Rune);
        }
    }
    Library.Sort([](const UMythicRuneDefinition &A, const UMythicRuneDefinition &B) {
        return A.Name.ToString() < B.Name.ToString();
    });

}

void UMythicRunePickerWidget::PrepareCells() {
    CellState.Reserve(Library.Num());
    while (CellState.Num() < Library.Num()) {
        auto *Choice = NewObject<UMythicRuneListItem>(this);
        Choice->Index = CellState.Num();
        CellState.Add(Choice);
    }
}

void UMythicRunePickerWidget::BuildStrip() {
    if (!SocketStrip || !SocketClass || StripSockets.Num() > 0) {
        return;
    }
    const int32 Count = FMath::Clamp(StripSocketCount, 1, 8);
    for (int32 i = 0; i < Count; ++i) {
        auto *Socket = SocketPool.GetOrCreateInstance<UMythicRuneSocketWidget>(SocketClass);
        if (!Socket) {
            continue;
        }
        Socket->SetSlotIndex(i);
        Socket->SetInteractive(true);
        Socket->OnPressed.AddUniqueDynamic(this, &UMythicRunePickerWidget::HandleStripPressed);
        Socket->OnFocusChanged.AddUniqueDynamic(this, &UMythicRunePickerWidget::HandleStripFocusChanged);
        if (UHorizontalBoxSlot *CellSlot = Cast<UHorizontalBoxSlot>(SocketStrip->AddChild(Socket))) {
            CellSlot->SetVerticalAlignment(VAlign_Center);
        }
        StripSockets.Add(Socket);
    }
}

void UMythicRunePickerWidget::OpenForSlot(int32 SlotIndex, UMythicLoadoutPage *InPage) {
    Page = InPage;
    bClosing = false;
    FocusedCell = FocusedStrip = INDEX_NONE;
    CollectionBar->Reset();
    // The first draw after opening records state; only later changes animate the strip.
    bStripDrawn = false;

    SelectSocket(SlotIndex);

    ShowOnLayer();
    if (PickerLayerTag.IsValid() && !bOnLayer) {
        return;
    }
    if (!IsActivated()) {
        ActivateWidget();
    }
}

void UMythicRunePickerWidget::SelectSocket(int32 SlotIndex) {
    SelectedSlot = SlotIndex;
    RuneList->ClearSelection();
    FocusedCell = INDEX_NONE;
    SortCells();
    RefreshAll();
}

void UMythicRunePickerWidget::SetRuneSource(UMythicRuneComponent *Runes) {
    RuneSource = Runes;
}

void UMythicRunePickerWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    bClosing = false;
    BindRunes();

    if (UInputAction *Action = PrimaryAction.LoadSynchronous()) {
        FInputActionExecutedDelegate Callback;
        Callback.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UMythicRunePickerWidget, HandlePrimaryAction));
        RegisterInputActionBinding(Action, IE_Pressed, Callback, true, PrimaryBinding);
    }

    // The dedicated unequip binding belongs to SetActionsBindingActive alone. Registering it here as well would
    // orphan whichever registration the other one overwrote, leaving a prompt no unregister can reach.
    RefreshAll();

    if (OpenAnim) {
        if (Card) {
            Card->ForceVolatile(true);
        }
        PlayAnimation(OpenAnim);
    }
}

void UMythicRunePickerWidget::NativeOnDeactivated() {
    bOnLayer = false;
    bClosing = false;
    UnbindRunes();
    UnregisterAllBindings();
    PrimaryBinding = FInputActionBindingHandle();
    ActionsBinding = FInputActionBindingHandle();
    if (Card) {
        Card->ForceVolatile(false);
    }
    Super::NativeOnDeactivated();
}

FReply UMythicRunePickerWidget::NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) {
    if (CollectionBar && CollectionBar->PreviewShortcut(Event)) return FReply::Handled();
    return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

bool UMythicRunePickerWidget::NativeOnHandleBackAction() {
    if (CollectionBar->HandleBack()) return true;
    Close();
    return true;
}

int32 UMythicRunePickerWidget::OpeningCell() const {
    int32 FirstUnlocked = INDEX_NONE;
    for (int32 Index = 0; Index < CellState.Num(); ++Index) {
        const auto &Entry = *CellState[Index];
        if (!Entry.bUnlocked) continue;
        if (Entry.Worn == EMythicRuneWorn::Here) return Index;
        if (FirstUnlocked == INDEX_NONE) FirstUnlocked = Index;
    }
    return FirstUnlocked;
}

UWidget *UMythicRunePickerWidget::NativeGetDesiredFocusTarget() const {
    if (CollectionBar) {
        if (UWidget *Control = CollectionBar->FocusedControl()) return Control;
    }
    if (FocusedCell != INDEX_NONE) {
        if (const auto *Cell = GetCellWidget(FocusedCell)) {
            if (auto *Hit = Cell->GetFocusWidget()) return Hit;
        }
        return RuneList;
    }
    if (UMythicRuneSocketWidget *Socket = GetStripSocket(SelectedSlot)) {
        if (UWidget *Hit = Socket->GetFocusWidget()) {
            return Hit;
        }
    }
    if (UWidget *First = FMythicUIStyle::FindFirstFocusable(const_cast<UMythicRunePickerWidget *>(this))) {
        return First;
    }
    return Super::NativeGetDesiredFocusTarget();
}

void UMythicRunePickerWidget::Close() {
    if (bClosing) {
        return;
    }
    bClosing = true;
    // Nothing on screen means nothing to animate; a close that waited on an animation no one ticks would strand
    // the modal.
    if (CloseAnim && IsActivated() && GetCachedWidget().IsValid()) {
        if (Card) {
            Card->ForceVolatile(true);
        }
        PlayAnimation(CloseAnim);
        return;
    }
    FinishClose();
}

void UMythicRunePickerWidget::HandleOpenAnimFinished() {
    if (Card) {
        Card->ForceVolatile(false);
    }
}

void UMythicRunePickerWidget::HandleCloseAnimFinished() {
    if (Card) {
        Card->ForceVolatile(false);
    }
    FinishClose();
}

void UMythicRunePickerWidget::FinishClose() {
    const bool bWasShown = bOnLayer || IsActivated();
    bClosing = false;
    HideFromLayer();
    if (IsActivated()) {
        DeactivateWidget();
    }
    if (bWasShown) {
        ReturnFocusToPage();
    }
}

void UMythicRunePickerWidget::ReturnFocusToPage() {
    // One tick late: the page is not back in a visible Slate path on the frame the modal leaves, and SetFocus on a
    // widget without one fails silently.
    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    TWeakObjectPtr<UMythicLoadoutPage> WeakPage = Page;
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [WeakPage]() {
        UMythicLoadoutPage *Owner = WeakPage.Get();
        UMythicRuneSocketWidget *Socket = Owner ? Owner->GetSocketWidget(Owner->LastOpenedSocket) : nullptr;
        UWidget *Hit = Socket ? Socket->GetFocusWidget() : nullptr;
        if (Hit) {
            Hit->SetFocus();
        }
    }));
}

void UMythicRunePickerWidget::HandleDismissClicked() {
    Close();
}

UMythicRunePickerWidget::FChoice UMythicRunePickerWidget::CurrentChoice() const {
    if (FocusedStrip != INDEX_NONE) return {INDEX_NONE, FocusedStrip};
    return {FocusedCell, INDEX_NONE};
}

void UMythicRunePickerWidget::HandlePrimaryAction() {
    if (CollectionBar->HandleAccept()) return;
    const auto [Cell, Strip] = CurrentChoice();
    if (Strip != INDEX_NONE) HandleStripPressed(Strip);
    else if (UMythicCollectionBar::IsInView(*RuneList, ChoiceFor(Cell))) ActivateCell(Cell);
}

void UMythicRunePickerWidget::HandleActionsAction() {
    if (!CollectionBar->HasControlsFocus() && (FocusedStrip == INDEX_NONE || FocusedStrip == SelectedSlot)) UnequipCurrent();
}

void UMythicRunePickerWidget::ShowOnLayer() {
    if (bOnLayer || !PickerLayerTag.IsValid()) {
        return;
    }
    UGameInstance *GI = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
    UMythicUIManagerSubsystem *UIManager = GI ? GI->GetSubsystem<UMythicUIManagerSubsystem>() : nullptr;
    if (!UIManager) {
        return;
    }
    TWeakObjectPtr<UCommonActivatableWidgetContainerBase> Layer;
    bOnLayer = UIManager->TryAddWidgetInstanceToPlayerLayer(PickerLayerTag, GetOwningPlayer(), this, Layer);
}

void UMythicRunePickerWidget::HideFromLayer() {
    if (!bOnLayer) {
        return;
    }
    if (UGameInstance *GI = GetWorld() ? GetWorld()->GetGameInstance() : nullptr) {
        if (UMythicUIManagerSubsystem *UIManager = GI->GetSubsystem<UMythicUIManagerSubsystem>()) {
            UIManager->RemoveWidgetInstanceFromLayer(PickerLayerTag, GetOwningPlayer(), this);
        }
    }
    bOnLayer = false;
}

UMythicRuneComponent *UMythicRunePickerWidget::FindRuneComponent() const {
    if (UMythicRuneComponent *Source = RuneSource.Get()) {
        return Source;
    }
    const APlayerController *PC = GetOwningPlayer();
    const AMythicPlayerState *PS = PC ? PC->GetPlayerState<AMythicPlayerState>() : nullptr;
    return PS ? PS->GetRuneComponent() : nullptr;
}

void UMythicRunePickerWidget::BindRunes() {
    UMythicRuneComponent *Runes = FindRuneComponent();
    if (!Runes) {
        return;
    }
    if (BoundRunes.IsValid() && BoundRunes.Get() != Runes) {
        UnbindRunes();
    }
    Runes->OnRunesChanged.AddUniqueDynamic(this, &UMythicRunePickerWidget::HandleRunesChanged);
    Runes->OnRuneHudStateChanged.AddUniqueDynamic(this, &UMythicRunePickerWidget::HandleRuneStateChanged);
    Runes->OnRuneRefused.AddUniqueDynamic(this, &UMythicRunePickerWidget::HandleRuneRefused);
    BoundRunes = Runes;
}

void UMythicRunePickerWidget::UnbindRunes() {
    if (UMythicRuneComponent *Runes = BoundRunes.Get()) {
        Runes->OnRunesChanged.RemoveDynamic(this, &UMythicRunePickerWidget::HandleRunesChanged);
        Runes->OnRuneHudStateChanged.RemoveDynamic(this, &UMythicRunePickerWidget::HandleRuneStateChanged);
        Runes->OnRuneRefused.RemoveDynamic(this, &UMythicRunePickerWidget::HandleRuneRefused);
    }
    BoundRunes.Reset();
}

void UMythicRunePickerWidget::HandleRunesChanged() {
    RefreshAll();
}

void UMythicRunePickerWidget::HandleRuneStateChanged() {
    RefreshDetail();
    RefreshPrompts();
}

void UMythicRunePickerWidget::HandleRuneRefused(int32 SlotIndex, EMythicRuneRefusal Reason) {
    UMythicRuneSocketWidget *Socket = GetStripSocket(SlotIndex);
    if (!Socket) {
        Socket = GetStripSocket(SelectedSlot);
    }
    if (Socket) {
        Socket->PlayRefuse();
    }
    SetSocketHeaderTrailing(UMythicRuneComponent::DescribeRefusal(Reason, INDEX_NONE));
}

void UMythicRunePickerWidget::RefreshAll() {
    RefreshStrip();
    RefreshCells();
    RefreshHeaders();
    RefreshDetail();
    RefreshPrompts();
}

EMythicRuneRefusal UMythicRunePickerWidget::CheckChoice(const UMythicRuneListItem &Choice) const {
    const auto *Runes = FindRuneComponent();
    if (!Runes) return EMythicRuneRefusal::NoAbilitySystem;
    if (Choice.Worn == EMythicRuneWorn::Here) return Runes->CanRemoveRune(SelectedSlot);
    if (Choice.Worn == EMythicRuneWorn::Elsewhere) return Runes->CanMoveRune(Choice.WornSlot, SelectedSlot);
    int32 Other = INDEX_NONE;
    return Runes->CanEquipRune(SelectedSlot, Choice.Rune, Other);
}

void UMythicRunePickerWidget::RefreshStrip() {
    const UMythicRuneComponent *Runes = FindRuneComponent();
    const UMythicLoadoutPage *Owner = Page.Get();

    for (int32 i = 0; i < StripSockets.Num(); ++i) {
        UMythicRuneSocketWidget *Socket = StripSockets[i];
        if (!Socket) {
            continue;
        }
        const bool bUnlocked = Runes && Runes->IsSlotUnlocked(i);
        const UMythicRuneDefinition *Worn = Runes ? Runes->GetRuneInSlot(i) : nullptr;
        Socket->PresentBinding(bUnlocked, Worn, FindPreloadedIcon(Worn),
            Owner ? Owner->RuneCategoryColour(Worn) : FLinearColor::White, bStripDrawn && !bClosing && IsActivated() && Runes);
        Socket->SetSelected(i == SelectedSlot);
    }
    bStripDrawn = StripSockets.Num() > 0;
}

int32 UMythicRunePickerWidget::CategoryRank(const UMythicRuneDefinition *Rune) const {
    const UMythicLoadoutPage *Owner = Page.Get();
    if (!Owner || !Rune) {
        return MAX_int32;
    }
    const TArray<FMythicRuneCategoryColour> &Order = Owner->GetRuneCategoryColours();
    for (int32 i = 0; i < Order.Num(); ++i) {
        if (Order[i].Category.IsValid() && Rune->CategoryTags.HasTag(Order[i].Category)) {
            return i;
        }
    }
    return MAX_int32;
}

void UMythicRunePickerWidget::SortCells() {
    const UMythicRuneComponent *Runes = FindRuneComponent();

    struct FSortKey {
        int32 LibraryIndex = INDEX_NONE;
        int32 Category = 0;
        int32 Band = 0;
        FString Name;
    };
    TArray<FSortKey> Keys;
    Keys.Reserve(Library.Num());
    for (int32 i = 0; i < Library.Num(); ++i) {
        const UMythicRuneDefinition *Rune = Library[i];
        if (!Rune) {
            continue;
        }
        FSortKey Key;
        Key.LibraryIndex = i;
        Key.Category = CategoryRank(Rune);
        const bool bUnlocked = Runes && Runes->IsRuneUnlocked(Rune);
        Key.Band = Runes && SelectedSlot != INDEX_NONE && Runes->FindSlotOfRune(Rune) == SelectedSlot ? 0 : bUnlocked ? 1 : 2;
        Key.Name = Rune->Name.ToString();
        Keys.Add(MoveTemp(Key));
    }
    Keys.Sort([](const FSortKey &A, const FSortKey &B) {
        if (A.Category != B.Category) {
            return A.Category < B.Category;
        }
        if (A.Band != B.Band) {
            return A.Band < B.Band;
        }
        return A.Name < B.Name;
    });

    for (int32 Index = 0; Index < Keys.Num(); ++Index) {
        CellState[Index]->Rune = Library[Keys[Index].LibraryIndex];
    }
}

UObject *UMythicRunePickerWidget::ChoiceFor(int32 Index) const {
    return CellState.IsValidIndex(Index) ? CellState[Index].Get() : nullptr;
}

int32 UMythicRunePickerWidget::CellFor(const UObject *Choice) const {
    const auto *Row = Cast<UMythicRuneListItem>(Choice);
    return Row && Row->GetOuter() == this ? Row->Index : INDEX_NONE;
}

void UMythicRunePickerWidget::RefreshCells() {
    const auto *Runes = FindRuneComponent();
    TArray<FMythicCollectionChoice> Choices;
    Choices.Reserve(CellState.Num());
    for (int32 Index = 0; Index < CellState.Num(); ++Index) {
        auto &Entry = *CellState[Index];
        auto *Rune = Entry.Rune.Get();
        if (!Rune) continue;
        Entry.bUnlocked = Runes && Runes->IsRuneUnlocked(Rune);
        Entry.WornSlot = Runes ? Runes->FindSlotOfRune(Rune) : INDEX_NONE;
        Entry.Worn = Entry.WornSlot == INDEX_NONE ? EMythicRuneWorn::None
            : Entry.WornSlot == SelectedSlot ? EMythicRuneWorn::Here : EMythicRuneWorn::Elsewhere;
        auto &Choice = Choices.Emplace_GetRef(&Entry, Rune->Name);
        Choice.Tags = Rune->CategoryTags;
        Choice.Include(Rune->Description);
    }
    CollectionBar->Present(MoveTemp(Choices));
    FilterCells();
}

void UMythicRunePickerWidget::FilterCells() {
    const auto &Choices = CollectionBar->Matches();
    UObject *Keep = ChoiceFor(FocusedCell);
    if (!Choices.Contains(Keep)) Keep = CollectionBar->PreviousChoice();
    if (!Keep && !CollectionBar->IsFiltered()) Keep = ChoiceFor(OpeningCell());
    if (!Choices.Contains(Keep)) {
        Keep = nullptr;
        for (auto *Choice : Choices) {
            const int32 Index = CellFor(Choice);
            if (IsCellUnlocked(Index)) { Keep = Choice; break; }
        }
        if (!Keep && CollectionBar->IsFiltered() && !Choices.IsEmpty()) Keep = Choices[0];
    }
    RuneList->SetListItems(Choices);
    NoChoices->SetVisibility(Choices.IsEmpty() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    FocusedCell = CellFor(Keep);
    if (Keep) {
        CollectionBar->Reveal(Keep);
    } else {
        RuneList->ClearSelection();
    }
    for (UUserWidget *Entry : RuneList->GetDisplayedEntryWidgets()) {
        auto *Cell = CastChecked<UMythicRunePickerCellWidget>(Entry);
        PresentCell(*Cell, Cell->GetListItem<UObject>());
    }
    RefreshDetail();
    RefreshPrompts();
}

void UMythicRunePickerWidget::PresentCell(UMythicRunePickerCellWidget &Cell, UObject *Choice) {
    const int32 Index = CellFor(Choice);
    if (!CellState.IsValidIndex(Index)) return;
    const auto &Entry = *CellState[Index];
    Cell.SetCellIndex(Index);
    Cell.OnPressed.AddUniqueDynamic(this, &ThisClass::HandleCellPressed);
    Cell.OnFocusChanged.AddUniqueDynamic(this, &ThisClass::HandleCellFocusChanged);
    FMythicRuneCellState State;
    State.bUnlocked = Entry.bUnlocked;
    State.Worn = Entry.Worn;
    State.WornSlot = Entry.WornSlot;
    State.Name = Entry.Rune->Name;
    State.Icon = FindPreloadedIcon(Entry.Rune);
    State.Tint = Page.IsValid() && Entry.Rune ? Page->RuneCategoryColour(Entry.Rune) : FLinearColor::White;
    Cell.SetCellState(State);
    Cell.SetRenderOpacity(Entry.bUnlocked ? 1.f : LockedCellOpacity);
}

void UMythicRunePickerWidget::SelectRune(UObject *Choice) {
    const int32 Index = CellFor(Choice);
    if (Index != INDEX_NONE) HandleCellFocusChanged(Index, true);
}

FText UMythicRunePickerWidget::SocketCountText(const UMythicRuneComponent *Runes) const {
    const int32 Open = Runes ? Runes->GetUnlockedSlots() : 0;
    int32 WornCount = 0;
    for (int32 SocketIndex = 0; SocketIndex < Open; ++SocketIndex) {
        WornCount += Runes->GetRuneInSlot(SocketIndex) ? 1 : 0;
    }
    return FText::Format(NSLOCTEXT("Mythic", "RunesWorn", "{0} / {1} set"), FText::AsNumber(WornCount),
                         FText::AsNumber(Open));
}

void UMythicRunePickerWidget::RefreshHeaders() {
    const UMythicRuneComponent *Runes = FindRuneComponent();
    SetSocketHeaderTrailing(SocketCountText(Runes));

}

void UMythicRunePickerWidget::SetSocketHeaderTrailing(const FText &Trailing) {
    if (TitleHeader) {
        TitleHeader->SetHeader(NSLOCTEXT("Mythic", "RunePickerTitle", "Runes"), Trailing,
                               TitleEmblem.LoadSynchronous());
    }
}

void UMythicRunePickerWidget::ShowSealedNotice(int32 SlotIndex) {
    FText Deed;
    RunePicker_SealedLine(SlotIndex, Deed);
    SetSocketHeaderTrailing(RunePicker_SealedNotice(Deed));
}

void UMythicRunePickerWidget::RefreshDetail() {
    const auto [Cell, Strip] = CurrentChoice();
    const bool bNoMatches = Strip == INDEX_NONE && CollectionBar->IsFiltered() && CollectionBar->Matches().IsEmpty();
    DetailCard->SetVisibility(bNoMatches ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
    if (bNoMatches) return;
    if (Cell != INDEX_NONE && CellState.IsValidIndex(Cell) && CellState[Cell]->Rune) {
        ShowDetailForRune(CellState[Cell]->Rune, CellState[Cell]->bUnlocked);
        return;
    }
    ShowDetailForSocket(Strip != INDEX_NONE ? Strip : SelectedSlot);
}

void UMythicRunePickerWidget::ShowDetailForRune(const UMythicRuneDefinition *Rune, bool bUnlocked) {
    if (!Rune) {
        return;
    }
    const UMythicLoadoutPage *Owner = Page.Get();
    const FLinearColor Tint = Owner ? Owner->RuneCategoryColour(Rune) : FLinearColor::White;

    if (DetailSocket) {
        DetailSocket->SetState(bUnlocked ? EMythicRuneSocketState::Filled : EMythicRuneSocketState::Sealed,
                               FindPreloadedIcon(Rune), Tint);
    }
    if (DetailName) {
        DetailName->SetText(Rune->Name);
    }
    const auto *Runes = FindRuneComponent();
    if (DetailCategory) {
        FText Placement;
        if (Runes && bUnlocked && FocusedStrip == INDEX_NONE && CellState.IsValidIndex(FocusedCell)
            && CheckChoice(*CellState[FocusedCell]) == EMythicRuneRefusal::None) {
            const auto *Current = Runes->GetRuneInSlot(SelectedSlot);
            Placement = UMythicLoadoutPage::DescribePlacement(Runes->FindSlotOfRune(Rune), SelectedSlot,
                Current ? Current->Name : FText());
        }
        DetailCategory->SetText(Placement);
        DetailCategory->SetVisibility(Placement.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    }
    if (DetailDescription) {
        const auto *Settings = UMythicUserSettings::Get();
        DetailDescription->SetText(FMythicItemFacts::FormatEffect(
            UMythicRuneDescriber::DescribeBehaviour(Rune, Runes),
            Settings && Settings->GetShowItemRollRanges()));
    }
    if (DetailHint) {
        FText Hint;
        if (!bUnlocked) Hint = Rune->Hint;
        else if (FocusedStrip == INDEX_NONE && CellState.IsValidIndex(FocusedCell)) {
            const auto &Choice = *CellState[FocusedCell];
            const auto Reason = CheckChoice(Choice);
            if (Reason != EMythicRuneRefusal::None) Hint = UMythicRuneComponent::DescribeRefusal(Reason, Choice.WornSlot);
        }
        DetailHint->SetText(Hint);
        DetailHint->SetVisibility(Hint.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    }
}

void UMythicRunePickerWidget::ShowDetailForSocket(int32 SlotIndex) {
    const UMythicRuneComponent *Runes = FindRuneComponent();
    const bool bUnlocked = Runes && Runes->IsSlotUnlocked(SlotIndex);
    if (const UMythicRuneDefinition *Worn = bUnlocked ? Runes->GetRuneInSlot(SlotIndex) : nullptr) {
        ShowDetailForRune(Worn, true);
        return;
    }

    FText Deed;
    const FText Body = bUnlocked
        ? FText::Format(NSLOCTEXT("Mythic", "RunePickerChoose", "Choose rune {0}"),
                        FText::AsNumber(SlotIndex + 1))
        : RunePicker_SealedLine(SlotIndex, Deed);

    if (DetailSocket) {
        DetailSocket->SetState(bUnlocked ? EMythicRuneSocketState::Empty : EMythicRuneSocketState::Sealed, nullptr,
                               FLinearColor::White);
    }
    if (DetailName) {
        DetailName->SetText(RunePicker_SocketName(SlotIndex));
    }
    if (DetailCategory) {
        DetailCategory->SetText(bUnlocked ? NSLOCTEXT("Mythic", "RunePickerEmpty", "Empty")
                                          : NSLOCTEXT("Mythic", "RunePickerSealedWord", "Sealed"));
        DetailCategory->SetColorAndOpacity(FSlateColor(FMythicUIStyle::Get().InkLabel));
        DetailCategory->SetVisibility(ESlateVisibility::HitTestInvisible);
    }
    if (DetailDescription) {
        DetailDescription->SetText(Body);
    }
    if (DetailHint) {
        DetailHint->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UMythicRunePickerWidget::SetActionsBindingActive(bool bActive) {
    // OpenForSlot refreshes before it activates, and a binding registered off an inactive widget never reaches the
    // action bar, so hold it until activation puts the refresh back on the same footing.
    const bool bWanted = bActive && IsActivated();
    if (bWanted == ActionsBinding.Handle.IsValid()) {
        return;
    }
    bActive = bWanted;
    if (!bActive) {
        UnregisterInputBinding(ActionsBinding);
        ActionsBinding = FInputActionBindingHandle();
        return;
    }
    UInputAction *Action = ActionsAction.LoadSynchronous();
    if (!Action) {
        return;
    }
    FInputActionExecutedDelegate Callback;
    Callback.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UMythicRunePickerWidget, HandleActionsAction));
    RegisterInputActionBinding(Action, IE_Pressed, Callback, true, ActionsBinding);
}

void UMythicRunePickerWidget::RefreshPrompts() {
    const UMythicRuneComponent *Runes = FindRuneComponent();
    const bool bFilled = Runes && Runes->GetRuneInSlot(SelectedSlot) != nullptr;

    const auto &Style = FMythicUIStyle::Get();
    FText Select = Style.SelectLabel;
    bool bPrimaryUnequips = false;
    const auto [Cell, Strip] = CurrentChoice();
    if (CellState.IsValidIndex(Cell)) {
        switch (CellState[Cell]->Worn) {
        case EMythicRuneWorn::Here:
            Select = Style.UnequipLabel;
            bPrimaryUnequips = true;
            break;
        case EMythicRuneWorn::Elsewhere:
            Select = bFilled ? NSLOCTEXT("MythicLoadout", "SwapRune", "Swap") : NSLOCTEXT("MythicLoadout", "MoveRune", "Move");
            break;
        default:
            Select = Style.EquipLabel;
            break;
        }
    }

    if (PrimaryBinding.Handle.IsValid() && !CollectionBar->PresentControlAction(PrimaryBinding.Handle)) {
        const auto *Target = GetStripSocket(Strip);
        const bool bCanUse = CellState.IsValidIndex(Cell)
            ? CheckChoice(*CellState[Cell]) == EMythicRuneRefusal::None
            : Target && Target->GetState() != EMythicRuneSocketState::Sealed;
        PrimaryBinding.Handle.SetDisplayName(Select);
        PrimaryBinding.Handle.SetDisplayInActionBar(bCanUse);
    }
    const bool bShowClear = !bPrimaryUnequips && !CollectionBar->HasControlsFocus() && bFilled
        && (Strip == INDEX_NONE || Strip == SelectedSlot) && Runes->CanRemoveRune(SelectedSlot) == EMythicRuneRefusal::None;
    SetActionsBindingActive(bShowClear);
    if (ActionsBinding.Handle.IsValid()) {
        ActionsBinding.Handle.SetDisplayName(NSLOCTEXT("MythicLoadout", "ClearRune", "Clear slot"));
    }
}

void UMythicRunePickerWidget::HandleCellPressed(int32 CellIndex) {
    if (CollectionBar->Matches().Contains(ChoiceFor(CellIndex))) ActivateCell(CellIndex);
}

void UMythicRunePickerWidget::HandleCellFocusChanged(int32 CellIndex, bool bOn) {
    if (!bOn) return;
    auto *Choice = ChoiceFor(CellIndex);
    if (!Choice || !CollectionBar->Matches().Contains(Choice)) return;
    FocusedCell = CellIndex;
    FocusedStrip = INDEX_NONE;
    if (RuneList->GetSelectedItem() != Choice) RuneList->SetSelectedItem(Choice);
    RefreshDetail();
    RefreshPrompts();
}

void UMythicRunePickerWidget::HandleStripPressed(int32 SlotIndex) {
    UMythicRuneSocketWidget *Socket = GetStripSocket(SlotIndex);
    if (!Socket) {
        return;
    }
    if (Socket->GetState() == EMythicRuneSocketState::Sealed) {
        Socket->PlayRefuse();
        ShowSealedNotice(SlotIndex);
        return;
    }
    SelectSocket(SlotIndex);
}

void UMythicRunePickerWidget::NoticeStrip(int32 SlotIndex, bool bOn) {
    // Tooltips are mouse-only, so the header trailing is how a pad reads the deed behind a sealed socket.
    UMythicRuneSocketWidget *Socket = GetStripSocket(SlotIndex);
    if (bOn && Socket && Socket->GetState() == EMythicRuneSocketState::Sealed) {
        ShowSealedNotice(SlotIndex);
    }
    else {
        SetSocketHeaderTrailing(SocketCountText(FindRuneComponent()));
    }
    RefreshDetail();
}

void UMythicRunePickerWidget::HandleStripFocusChanged(int32 SlotIndex, bool bOn) {
    if (bOn) {
        FocusedStrip = SlotIndex;
    }
    else if (FocusedStrip == SlotIndex) {
        FocusedStrip = INDEX_NONE;
    }
    NoticeStrip(SlotIndex, bOn);
    RefreshPrompts();
}

void UMythicRunePickerWidget::RefuseLocally(int32 CellIndex, EMythicRuneRefusal Reason, int32 OtherSlot) {
    if (UMythicRunePickerCellWidget *Cell = GetCellWidget(CellIndex)) {
        Cell->PlayRefuse();
    }
    SetSocketHeaderTrailing(UMythicRuneComponent::DescribeRefusal(Reason, OtherSlot));
}

void UMythicRunePickerWidget::ActivateCell(int32 CellIndex) {
    if (!CellState.IsValidIndex(CellIndex)) {
        return;
    }
    if (!CellState[CellIndex]->Rune) {
        return;
    }
    const auto &Entry = *CellState[CellIndex];
    UMythicRuneComponent *Runes = FindRuneComponent();
    if (!Runes) {
        UE_LOG(Myth, Warning, TEXT("Runes: picker has no rune component to equip into."));
        return;
    }
    const auto Reason = CheckChoice(Entry);
    if (Reason != EMythicRuneRefusal::None) {
        RefuseLocally(CellIndex, Reason, Entry.WornSlot);
        ShowDetailForRune(Entry.Rune, Entry.bUnlocked);
        return;
    }

    switch (Entry.Worn) {
    case EMythicRuneWorn::Here:
        Runes->ServerUnequipRune(SelectedSlot);
        break;
    case EMythicRuneWorn::Elsewhere:
        Runes->MoveRune(Entry.WornSlot, SelectedSlot);
        break;
    default:
        Runes->ServerEquipRune(SelectedSlot, Entry.Rune);
        break;
    }
}

void UMythicRunePickerWidget::UnequipCurrent() {
    UMythicRuneComponent *Runes = FindRuneComponent();
    if (Runes && Runes->GetRuneInSlot(SelectedSlot)) {
        Runes->ServerUnequipRune(SelectedSlot);
        return;
    }
    if (UMythicRuneSocketWidget *Socket = GetStripSocket(SelectedSlot)) {
        Socket->PlayRefuse();
    }
}

UTexture2D *UMythicRunePickerWidget::FindPreloadedIcon(const UMythicRuneDefinition *Rune) {
    if (!Rune || Rune->Icon.IsNull()) return nullptr;
    const auto Path = Rune->Icon.ToSoftObjectPath();
    if (const auto *Loaded = IconCache.Find(Path)) return Loaded->Get();
    if (auto *Texture = Rune->Icon.Get()) return Texture;
    if (PendingIcons.Contains(Path)) return nullptr;
    PendingIcons.Add(Path);
    UMythicAssetManager::LoadAsync(this, Rune->Icon, [this, Path](UTexture2D *Texture) {
        PendingIcons.Remove(Path);
        IconCache.Add(Path, Texture);
        if (!IsActivated() || bClosing) return;
        for (UUserWidget *Entry : RuneList->GetDisplayedEntryWidgets()) {
            auto *Cell = CastChecked<UMythicRunePickerCellWidget>(Entry);
            const auto *Rune = GetCellRune(Cell->GetCellIndex());
            if (Rune && Rune->Icon.ToSoftObjectPath() == Path) PresentCell(*Cell, Cell->GetListItem<UObject>());
        }
        RefreshStrip();
        RefreshDetail();
    });
    return nullptr;
}

UMythicRunePickerCellWidget *UMythicRunePickerWidget::GetCellWidget(int32 CellIndex) const {
    auto *Choice = ChoiceFor(CellIndex);
    return Choice ? RuneList->GetEntryWidgetFromItem<UMythicRunePickerCellWidget>(Choice) : nullptr;
}

UMythicRuneSocketWidget *UMythicRunePickerWidget::GetStripSocket(int32 SlotIndex) const {
    return StripSockets.IsValidIndex(SlotIndex) ? StripSockets[SlotIndex].Get() : nullptr;
}

const UMythicRuneDefinition *UMythicRunePickerWidget::GetCellRune(int32 CellIndex) const {
    return CellState.IsValidIndex(CellIndex) ? CellState[CellIndex]->Rune.Get() : nullptr;
}

bool UMythicRunePickerWidget::IsCellUnlocked(int32 CellIndex) const {
    return CellState.IsValidIndex(CellIndex) && CellState[CellIndex]->bUnlocked;
}

EMythicRuneWorn UMythicRunePickerWidget::GetCellWorn(int32 CellIndex) const {
    return CellState.IsValidIndex(CellIndex) ? CellState[CellIndex]->Worn : EMythicRuneWorn::None;
}
