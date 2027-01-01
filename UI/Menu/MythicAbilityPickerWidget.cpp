#include "MythicAbilityPickerWidget.h"
#include "UI/Inventory/MythicItemComparisonPresentation.h"
#include "UI/Settings/MythicUserSettings.h"
#include "MythicLoadoutPage.h"
#include "Animation/WidgetAnimation.h"
#include "CommonButtonBase.h"
#include "CommonTextBlock.h"
#include "Components/Button.h"
#include "Components/ListView.h"
#include "Components/PanelWidget.h"
#include "Components/RichTextBlock.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "InputAction.h"
#include "Player/MythicPlayerState.h"
#include "Progression/Skills/MythicAbilityCatalog.h"
#include "System/MythicAssetManager.h"
#include "TimerManager.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicCollectionBar.h"
#include "UI/Widgets/MythicSectionHeader.h"

namespace {
EMythicAbilityAction Placement(const UMythicSkillComponent &Skills, int32 Target, const UMythicSkillDefinition *Skill) {
    const int32 From = Skills.FindEquippedSlot(Skill);
    if (From == Target) return EMythicAbilityAction::Unequip;
    return From == INDEX_NONE ? EMythicAbilityAction::Equip : EMythicAbilityAction::Move;
}

bool AbilityHasFocus(const UWidget* Widget) {
    auto* Player=Widget ? Widget->GetOwningPlayer() : nullptr;
    return Player && (Widget->HasUserFocus(Player) || Widget->HasUserFocusedDescendants(Player));
}
}
void UMythicAbilityListEntry::NativeOnInitialized() {
    Super::NativeOnInitialized();
    OnPressed.AddUniqueDynamic(this,&ThisClass::Pressed);
    OnFocusChanged.AddUniqueDynamic(this,&ThisClass::Noticed);
}
void UMythicAbilityListEntry::NativeOnListItemObjectSet(UObject* Object) {
    IUserObjectListEntry::NativeOnListItemObjectSet(Object);
    Item = Cast<UMythicAbilityListItem>(Object);
    Refresh();
}
void UMythicAbilityListEntry::NativeOnEntryReleased() {
    Item.Reset();
    Super::NativeOnEntryReleased();
}
void UMythicAbilityListEntry::Refresh() {
    if (Item.IsValid() && Item->Picker.IsValid()) { SetCellIndex(Item->Index); SetCellState(Item->Picker->DescribeCell(Item->Index)); }
}
void UMythicAbilityListEntry::Pressed(int32 Index) {
    if (Item.IsValid() && Item->Picker.IsValid()) Item->Picker->ActivateAbility(Index);
}

void UMythicAbilityListEntry::Noticed(int32 Index, bool bOn) {
    if (bOn && Item.IsValid() && Item->Picker.IsValid()) Item->Picker->SelectAbility(Index);
}

UMythicSkillComponent* UMythicAbilityPickerWidget::FindSkills() const {
    const auto* PS=GetOwningPlayer() ? GetOwningPlayer()->GetPlayerState<AMythicPlayerState>() : nullptr;
    return PS ? PS->GetSkillComponent() : nullptr;
}
UMythicSkillDefinition* UMythicAbilityPickerWidget::SelectedDefinition() const { return Library.IsValidIndex(SelectedIndex) ? Library[SelectedIndex]->Definition.Get() : nullptr; }
void UMythicAbilityPickerWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    EntryPool.ReleaseAllSlateResources();
}

void UMythicAbilityPickerWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    if (AbilityList) {
        AbilityList->OnItemSelectionChanged().AddWeakLambda(this,[this](UObject* Object) {
            if (const auto* Item=Cast<UMythicAbilityListItem>(Object)) SelectAbility(Item->Index);
        });
        CollectionBar->Connect(*AbilityList);
        CollectionBar->OnFilterChanged.BindUObject(this, &ThisClass::FilterAbilities);
        CollectionBar->OnControlsFocusChanged.BindUObject(this, &ThisClass::RefreshDetail);
        AbilityList->OnItemScrolledIntoView().AddWeakLambda(this,[this](UObject* Item,UUserWidget& Entry) {
            if (IsActivated() && !bClosing && PendingFocusItem.Get()==Item && AbilityHasFocus(AbilityList)) {
                PendingFocusItem.Reset();
                if (auto* Cell=Cast<UMythicAbilityListEntry>(&Entry)) if (auto* Focus=Cell->GetFocusWidget()) Focus->SetUserFocus(GetOwningPlayer());
            }
        });
    }
    if (SocketClass && SocketStrip) {
        for (int32 Index = 0; Index < UMythicSkillComponent::SlotCount; ++Index) {
            auto *Socket = EntryPool.GetOrCreateInstance<UMythicRuneSocketWidget>(SocketClass);
            Socket->SetSlotIndex(Index);
            Socket->SetInteractive(true);
            Socket->BindAbilityKey();
            Socket->OnPressed.AddUniqueDynamic(this, &ThisClass::SelectSocket);
            Socket->OnFocusChanged.AddUniqueDynamic(this, &ThisClass::OnSocketFocus);
            SocketStrip->AddChild(Socket);
            StripSockets.Add(Socket);
        }
    }
    if (DetailSocket) DetailSocket->SetInteractive(false);
    if (Dismiss) Dismiss->OnClicked.AddUniqueDynamic(this,&ThisClass::Close);
    if (OpenAnim) { FWidgetAnimationDynamicEvent Event; Event.BindDynamic(this,&ThisClass::FinishOpenAnimation); BindToAnimationFinished(OpenAnim,Event); }
    if (CloseAnim) { FWidgetAnimationDynamicEvent Event; Event.BindDynamic(this,&ThisClass::FinishClose); BindToAnimationFinished(CloseAnim,Event); }
    if (auto* GI=GetGameInstance()) if (auto* Catalog=GI->GetSubsystem<UMythicAbilityCatalog>()) {
        if (Catalog->IsReady()) BuildLibrary();
        else Catalog->OnReady.AddWeakLambda(this,[this](){ BuildLibrary(); });
    }
}
void UMythicAbilityPickerWidget::BuildLibrary() {
    auto* Catalog=GetGameInstance() ? GetGameInstance()->GetSubsystem<UMythicAbilityCatalog>() : nullptr;
    if (!Catalog || !Catalog->IsReady() || !Library.IsEmpty()) return;
    int32 MaximumModifiers=0;
    for (const auto& Definition:Catalog->GetDefinitions()) {
        auto* Item=NewObject<UMythicAbilityListItem>(this); Item->Definition=Definition; Item->Picker=this; Item->Index=Library.Num(); Library.Add(Item);
        MaximumModifiers=FMath::Max(MaximumModifiers,Definition->Modifiers.Num());
    }
    // Detail rows are pooled once when metadata becomes ready; selection only retexts them.
    if (ModifierRowClass && ModifierHost) for (int32 i=0;i<MaximumModifiers;++i) {
        auto *Row = EntryPool.GetOrCreateInstance(ModifierRowClass);
        ModifierHost->AddChild(Row);
        ModifierRows.Add(Row);
        auto* Button=Cast<UCommonButtonBase>(Row->GetWidgetFromName(TEXT("RowButton"))); ModifierButtons.Add(Button);
        if (Button) {
            Button->OnClicked().AddWeakLambda(this, [this, i]() { ToggleModifier(i); });
            Button->OnHovered().AddUObject(this, &ThisClass::RefreshDetail);
            Button->OnUnhovered().AddUObject(this, &ThisClass::RefreshDetail);
        }
    }
    if (SelectedIndex==INDEX_NONE && !Library.IsEmpty()) SelectedIndex=0;
    Refresh();
}
UTexture2D* UMythicAbilityPickerWidget::FindPreloadedIcon(const UMythicSkillDefinition* Definition) {
    if (!Definition || Definition->Icon.IsNull()) return nullptr;
    const auto Path = Definition->Icon.ToSoftObjectPath();
    if (const auto *Found = IconCache.Find(Path)) return Found->Get();
    if (auto *Loaded = Definition->Icon.Get()) return Loaded;
    if (PendingIcons.Contains(Path)) return nullptr;
    PendingIcons.Add(Path);
    UMythicAssetManager::LoadAsync(this, Definition->Icon, [this, Path](UTexture2D *Texture) {
        PendingIcons.Remove(Path);
        IconCache.Add(Path, Texture);
        IconOrder.AddUnique(Path);
        while (IconOrder.Num() > 64) {
            IconCache.Remove(IconOrder[0]);
            IconOrder.RemoveAt(0);
        }
        if (IsActivated() && !bClosing) RefreshVisible();
        if (Page.IsValid()) Page->RefreshAbilitySockets();
    });
    return Definition->Icon.Get();
}
FMythicRuneCellState UMythicAbilityPickerWidget::DescribeCell(int32 Index) {
    FMythicRuneCellState State;
    if (!Library.IsValidIndex(Index)) return State;
    auto* Definition=Library[Index]->Definition.Get(); auto* Skills=FindSkills();
    State.Name=Definition->Name; State.Icon=FindPreloadedIcon(Definition); State.bUnlocked=Skills && Skills->IsSkillUnlocked(Definition);
    if (Skills) for (int32 SocketIndex=0;SocketIndex<UMythicSkillComponent::SlotCount;++SocketIndex) if (Skills->GetSkillInSlot(SocketIndex)==Definition) { State.Worn=SocketIndex==SelectedSlot ? EMythicRuneWorn::Here:EMythicRuneWorn::Elsewhere; State.WornSlot=SocketIndex; }
    return State;
}
void UMythicAbilityPickerWidget::BindSkills() {
    auto* Skills=FindSkills(); if (BoundSkills.Get()==Skills) return;
    UnbindSkills(); BoundSkills=Skills;
    if (Skills) { Skills->OnSkillsChanged.AddUniqueDynamic(this,&ThisClass::Refresh); Skills->OnActionResult.AddUniqueDynamic(this,&ThisClass::HandleResult); }
}
void UMythicAbilityPickerWidget::UnbindSkills() {
    if (BoundSkills.IsValid()) { BoundSkills->OnSkillsChanged.RemoveDynamic(this,&ThisClass::Refresh); BoundSkills->OnActionResult.RemoveDynamic(this,&ThisClass::HandleResult); }
    BoundSkills.Reset();
}
void UMythicAbilityPickerWidget::SetCharacterPage(UMythicLoadoutPage* InPage) {
    if (InPage && InPage->GetOwningPlayer()==GetOwningPlayer()) Page=InPage;
}
void UMythicAbilityPickerWidget::OpenForSlot(int32 Index,UMythicLoadoutPage* InPage) {
    if (Index < 0 || Index >= UMythicSkillComponent::SlotCount) return;
    bStripDrawn = false;
    CollectionBar->Reset();
    Page=InPage; ReturnSlot=Index; SelectedSlot=ReturnSlot; Notice=FText::GetEmpty(); bClosing=false; BindSkills();
    if (auto* Skills=FindSkills()) {
        const auto *Equipped = Skills->GetSkillInSlot(SelectedSlot);
        SelectedIndex = Library.IndexOfByPredicate([&](const auto &Choice) {
            const auto *Skill = Choice->Definition.Get();
            if (Equipped) return Skill == Equipped;
            return Skill && Skills->IsSkillUnlocked(Skill) && Skills->FindEquippedSlot(Skill) == INDEX_NONE;
        });
    }
    if (!bOnLayer && PickerLayerTag.IsValid()) {
        UGameInstance *Instance = GetGameInstance();
        UMythicUIManagerSubsystem *Manager = Instance ? Instance->GetSubsystem<UMythicUIManagerSubsystem>() : nullptr;
        TWeakObjectPtr<UCommonActivatableWidgetContainerBase> Layer;
        bOnLayer = Manager && Manager->TryAddWidgetInstanceToPlayerLayer(PickerLayerTag, GetOwningPlayer(), this, Layer);
        if (!bOnLayer) {
            if (!PendingRequest.IsValid()) {
                UnbindSkills();
            }
            return;
        }
    }
    if (!IsActivated()) ActivateWidget();
    else Refresh();
}
void UMythicAbilityPickerWidget::NativeOnActivated() {
    Super::NativeOnActivated(); BindSkills(); bClosing=false;
    auto Bind = [this](UInputAction *Action, FName Method, FInputActionBindingHandle &Binding) {
        if (!Action) return;
        FInputActionExecutedDelegate Callback;
        Callback.BindUFunction(this, Method);
        RegisterInputActionBinding(Action, IE_Pressed, Callback, true, Binding);
    };
    Bind(PrimaryAction.LoadSynchronous(), GET_FUNCTION_NAME_CHECKED(ThisClass, HandlePrimary), PrimaryBinding);
    Bind(ActionsAction.LoadSynchronous(), GET_FUNCTION_NAME_CHECKED(ThisClass, UnequipCurrent), ActionsBinding);
    Refresh();
    if (OpenAnim) { if (Card) Card->ForceVolatile(true); PlayAnimation(OpenAnim); }
}
void UMythicAbilityPickerWidget::NativeOnDeactivated() {
    PendingFocusItem.Reset();
    bClosing=false; if (!PendingRequest.IsValid()) UnbindSkills(); UnregisterAllBindings(); PrimaryBinding={}; ActionsBinding={};
    if (Card) Card->ForceVolatile(false); Super::NativeOnDeactivated();
}
void UMythicAbilityPickerWidget::NativeDestruct() {
    bOnLayer=false;
    UnbindSkills();
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(PendingTimer);
    PendingRequest.Invalidate(); PendingRevision=INDEX_NONE;
    Super::NativeDestruct();
}
FReply UMythicAbilityPickerWidget::NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) {
    if (CollectionBar && CollectionBar->PreviewShortcut(Event)) return FReply::Handled();
    return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

bool UMythicAbilityPickerWidget::NativeOnHandleBackAction() {
    if (!CollectionBar->HandleBack()) Close();
    return true;
}
void UMythicAbilityPickerWidget::FinishOpenAnimation() { if (Card) Card->ForceVolatile(false); }
void UMythicAbilityPickerWidget::Close() {
    if (bClosing) return; bClosing=true;
    if (CloseAnim && IsActivated() && GetCachedWidget().IsValid()) { if (Card) Card->ForceVolatile(true); PlayAnimation(CloseAnim); }
    else FinishClose();
}
void UMythicAbilityPickerWidget::FinishClose() {
    const bool bWasShown=bOnLayer || IsActivated(); FinishOpenAnimation();
    if (bOnLayer) if (auto* GI=GetGameInstance()) if (auto* Manager=GI->GetSubsystem<UMythicUIManagerSubsystem>()) Manager->RemoveWidgetInstanceFromLayer(PickerLayerTag,GetOwningPlayer(),this);
    bOnLayer=false; bClosing=false; if (IsActivated()) DeactivateWidget();
    if (bWasShown) {
        UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this, SocketIndex = ReturnSlot]() {
            if (!IsActivated() && !bOnLayer && Page.IsValid()) Page->FocusAbilitySocket(SocketIndex);
        }));
    }
}
UWidget* UMythicAbilityPickerWidget::NativeGetDesiredFocusTarget() const {
    if (CollectionBar) {
        if (UWidget *Control = CollectionBar->FocusedControl()) return Control;
    }
    if (Library.IsValidIndex(SelectedIndex)) {
        if (auto* Entry = AbilityList->GetEntryWidgetFromItem<UMythicAbilityListEntry>(Library[SelectedIndex])) return Entry->GetFocusWidget();
        return AbilityList;
    }
    return StripSockets.IsValidIndex(SelectedSlot) ? StripSockets[SelectedSlot]->GetFocusWidget() : Super::NativeGetDesiredFocusTarget();
}
void UMythicAbilityPickerWidget::SelectSocket(int32 Index) {
    if (!StripSockets.IsValidIndex(Index) || PendingRequest.IsValid()) return;
    if (StripSockets[Index]->GetState() == EMythicRuneSocketState::Sealed) {
        StripSockets[Index]->PlayRefuse();
        return;
    }
    SelectedSlot = Index;
    Notice = FText::GetEmpty();
    Refresh();
}
void UMythicAbilityPickerWidget::BrowseAbilities() {
    TArray<FMythicCollectionChoice> Choices;
    Choices.Reserve(Library.Num());
    for (const auto& Item : Library) {
        const auto* Definition = Item->Definition.Get();
        if (!Definition) continue;
        auto& Choice = Choices.Emplace_GetRef(Item.Get(), Definition->Name);
        Choice.Tags = Definition->ClassificationTags;
        Choice.Tags.AppendTags(Definition->BehaviorFlags);
        Choice.Include(Definition->Description);
        for (const auto& Modifier : Definition->Modifiers) Choice.Include(Modifier.Name);
    }
    CollectionBar->Present(MoveTemp(Choices));
    FilterAbilities();
}

void UMythicAbilityPickerWidget::FilterAbilities() {
    const auto& Choices = CollectionBar->Matches();
    auto* Keep = Library.IsValidIndex(SelectedIndex) ? Library[SelectedIndex].Get() : nullptr;
    if (!Choices.Contains(Keep)) {
        Keep = Cast<UMythicAbilityListItem>(CollectionBar->PreviousChoice());
        if (!Keep && !Choices.IsEmpty()) Keep = CastChecked<UMythicAbilityListItem>(Choices[0]);
        Notice = FText::GetEmpty();
    }
    PendingFocusItem.Reset();
    AbilityList->SetListItems(Choices);
    NoChoices->SetVisibility(Keep ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    SelectedIndex = Keep ? Keep->Index : INDEX_NONE;
    if (Keep) {
        CollectionBar->Reveal(Keep);
    } else {
        AbilityList->ClearSelection();
    }
    RefreshDetail();
}

void UMythicAbilityPickerWidget::SelectAbility(int32 Index) {
    if (!Library.IsValidIndex(Index) || !CollectionBar->Matches().Contains(Library[Index].Get())) return;
    const bool Changed=SelectedIndex!=Index;
    SelectedIndex=Index;
    if (AbilityList && AbilityList->GetSelectedItem()!=Library[Index]) AbilityList->SetSelectedItem(Library[Index]);
    if (Changed) { Notice=FText::GetEmpty(); RefreshDetail(); }
}
void UMythicAbilityPickerWidget::SetNotice(const FText& Text) { Notice=Text; RefreshDetail(); }
void UMythicAbilityPickerWidget::Refresh() {
    BrowseAbilities();
    RefreshVisible();
    if (!IsActivated() && !bOnLayer && !PendingRequest.IsValid()) UnbindSkills();
}

void UMythicAbilityPickerWidget::RefreshVisible() {
    auto* Skills=FindSkills();
    if (PendingRequest.IsValid() && PendingRevision!=INDEX_NONE && Skills && Skills->GetRevision()>=PendingRevision) { PendingRequest.Invalidate(); PendingRevision=INDEX_NONE; Notice=FText::GetEmpty(); if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(PendingTimer); }
    for (int32 i=0;i<StripSockets.Num();++i) {
        auto* Definition=Skills ? Skills->GetSkillInSlot(i):nullptr; const bool Unlocked=Skills && Skills->IsSlotUnlocked(i);
        StripSockets[i]->PresentBinding(Unlocked, Definition, FindPreloadedIcon(Definition), FLinearColor::White,
                                        bStripDrawn && !bClosing && IsActivated() && Skills);
        StripSockets[i]->SetSelected(i==SelectedSlot);
    }
    bStripDrawn = Skills && !StripSockets.IsEmpty();
    if (AbilityList) for (auto* Entry:AbilityList->GetDisplayedEntryWidgets()) if (auto* AbilityEntry=Cast<UMythicAbilityListEntry>(Entry)) AbilityEntry->Refresh();
    if (TitleHeader) {
        TitleHeader->SetHeader(NSLOCTEXT("Mythic", "AbilityLibraryTitle", "Abilities"),
            FText::Format(NSLOCTEXT("Mythic", "AbilityTarget", "Slot {0}"), FText::AsNumber(SelectedSlot + 1)));
    }
    RefreshDetail();
}
void UMythicAbilityPickerWidget::RefreshDetail() {
    auto* Definition=SelectedDefinition(); auto* Skills=FindSkills(); const bool Learned=Definition && Skills && Skills->IsSkillUnlocked(Definition);
    DetailCard->SetVisibility(Definition ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    if (DetailName) DetailName->SetText(Definition ? Definition->Name:FText::GetEmpty());
    const auto *Settings = UMythicUserSettings::Get();
    const bool bRanges = Settings && Settings->GetShowItemRollRanges();
    if (DetailDescription) DetailDescription->SetText(Definition
        ? FMythicItemFacts::FormatEffect(Definition->Description, bRanges) : FText());
    if (DetailSocket) DetailSocket->SetState(Learned ? EMythicRuneSocketState::Filled:EMythicRuneSocketState::Sealed,FindPreloadedIcon(Definition),FLinearColor::White);
    const auto Action = Skills ? Placement(*Skills, SelectedSlot, Definition) : EMythicAbilityAction::Equip;
    const auto EquipResult = Skills ? Skills->Preflight(Action, SelectedSlot, Definition, NAME_None, false)
                                    : EMythicAbilityResult::NotReady;
    if (DetailCategory) {
        FText Subheading = NSLOCTEXT("Mythic", "AbilityNotLearned", "Not yet learned");
        if (Learned) {
            Subheading = FText::Format(NSLOCTEXT("Mythic", "AbilityLevel", "Level {0}"),
                FText::AsNumber(Skills->GetSkillLevel(Definition)));
            if (EquipResult == EMythicAbilityResult::Success) {
                const auto *Current = Skills->GetSkillInSlot(SelectedSlot);
                const FText Change = UMythicLoadoutPage::DescribePlacement(Skills->FindEquippedSlot(Definition),
                    SelectedSlot, Current ? Current->Name : FText());
                if (!Change.IsEmpty()) {
                    Subheading = FText::Format(NSLOCTEXT("MythicLoadout", "AbilityPlacement", "{0}   ·   {1}"), Subheading, Change);
                }
            }
        }
        DetailCategory->SetText(Subheading);
    }
    FText Hint=Notice;
    if (PendingRequest.IsValid()) Hint=NSLOCTEXT("Mythic","UpdatingBinding","Updating…");
    else if (Hint.IsEmpty()) Hint=!Learned && Definition ? Definition->Hint : UMythicSkillComponent::DescribeResult(EquipResult);
    if (DetailHint) {
        DetailHint->SetText(Hint);
        DetailHint->SetVisibility(Hint.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    }

    const bool bFilled = Skills && Skills->GetSkillInSlot(SelectedSlot);
    const bool bEquippedHere = bFilled && Skills->GetSkillInSlot(SelectedSlot) == Definition;
    const bool bReady = !PendingRequest.IsValid();
    const bool bCanRemove = bFilled && bReady && Skills->Preflight(
        EMythicAbilityAction::Unequip, SelectedSlot, nullptr, NAME_None, false) == EMythicAbilityResult::Success;
    const bool bCanEquip = bReady && !bEquippedHere && EquipResult == EMythicAbilityResult::Success;
    const auto &Style = FMythicUIStyle::Get();
    const auto *Target = StripSockets.FindByPredicate([](const auto &Socket) {
        return Socket && AbilityHasFocus(Socket);
    });
    const bool bSocket = Target != nullptr;
    const bool bCanChoose = bSocket && (*Target)->GetState() != EMythicRuneSocketState::Sealed;
    const bool bModifier = ModifierButtons.ContainsByPredicate([](const auto &Button) { return AbilityHasFocus(Button); });
    if (PrimaryBinding.Handle.IsValid() && !CollectionBar->PresentControlAction(PrimaryBinding.Handle)) {
        FText Verb = bEquippedHere ? Style.UnequipLabel : Style.EquipLabel;
        if (bSocket || bModifier) Verb = Style.SelectLabel;
        else if (Action == EMythicAbilityAction::Move) {
            Verb = bFilled ? NSLOCTEXT("MythicLoadout", "SwapAbility", "Swap") : NSLOCTEXT("MythicLoadout", "MoveAbility", "Move");
        }
        PrimaryBinding.Handle.SetDisplayName(Verb);
        PrimaryBinding.Handle.SetDisplayInActionBar(bSocket ? bCanChoose : bModifier || bCanEquip || (bEquippedHere && bCanRemove));
    }
    if (ActionsBinding.Handle.IsValid()) {
        ActionsBinding.Handle.SetDisplayName(NSLOCTEXT("MythicLoadout", "ClearAbility", "Clear slot"));
        ActionsBinding.Handle.SetDisplayInActionBar(!CollectionBar->HasControlsFocus() && bCanRemove && (!bEquippedHere || bSocket || bModifier));
    }
    if (ModifierTitle) {
        ModifierTitle->SetVisibility(Definition && !Definition->Modifiers.IsEmpty()
            ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    if (DetailProgress) {
        FText ProgressText;
        if (Learned && (Definition->bHasMasteryTrack || Definition->bUseLegacyModifierProgression)) {
            const int32 Next=Skills->GetUsesForNextLevel(Definition);
            ProgressText=Next>0 ? FText::Format(NSLOCTEXT("Mythic","AbilityIndependentPractice","Rank {0} · {1} / {2} practice"),Skills->GetSkillLevel(Definition),Skills->GetSkillUses(Definition),Next)
                : FText::Format(NSLOCTEXT("Mythic","AbilityMastered","Mastered · {0} casts"),Skills->GetSkillUses(Definition));
        }
        DetailProgress->SetText(ProgressText);
        DetailProgress->SetVisibility(ProgressText.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    }
    for (int32 i=0;i<ModifierRows.Num();++i) {
        auto* Row=ModifierRows[i].Get(); const bool Exists=Definition && Definition->Modifiers.IsValidIndex(i);
        if (!Exists || PendingRequest.IsValid()) FocusBeforeDisabling(Row);
        Row->SetVisibility(Exists ? ESlateVisibility::SelfHitTestInvisible:ESlateVisibility::Collapsed); if (!Exists) continue;
        const auto& Modifier=Definition->Modifiers[i]; const bool Active=Skills && Skills->IsModifierActive(Definition,i);
        const auto Result=Skills ? Skills->Preflight(EMythicAbilityAction::Modifier,INDEX_NONE,Definition,Modifier.ModifierId,!Active):EMythicAbilityResult::NotReady;
        if (auto* Text=Cast<UCommonTextBlock>(Row->GetWidgetFromName(TEXT("NameText")))) Text->SetText(Modifier.Name);
        if (auto* Text=Cast<URichTextBlock>(Row->GetWidgetFromName(TEXT("DescriptionText")))) Text->SetText(Modifier.Description);
        if (auto* Text=Cast<UCommonTextBlock>(Row->GetWidgetFromName(TEXT("HintText")))) Text->SetText(Result!=EMythicAbilityResult::Success ? UMythicSkillComponent::DescribeResult(Result):Active ? NSLOCTEXT("Mythic","AbilityModifierRemove","Active · Remove"):Definition->bUseLegacyModifierProgression ? FText::Format(NSLOCTEXT("Mythic","AbilityModifierChoose","Choose · {0} points"),Modifier.PointCost):NSLOCTEXT("Mythic","AbilityRefinementChoose","Choose"));
        // Keep refusal rows reachable for gamepad inspection; submission re-runs the same preflight.
        if (ModifierButtons[i]) ModifierButtons[i]->SetIsEnabled(!PendingRequest.IsValid());
    }
    RefreshNavigation();
}

void UMythicAbilityPickerWidget::FocusBeforeDisabling(UWidget* Widget) {
    if (IsActivated() && !bClosing && AbilityHasFocus(Widget)) {
        if (auto* Target=NavigateSocket(EUINavigation::Up)) Target->SetUserFocus(GetOwningPlayer());
    }
}

UWidget* UMythicAbilityPickerWidget::NavigateSocket(EUINavigation Direction) {
    return StripSockets.IsValidIndex(SelectedSlot) ? StripSockets[SelectedSlot]->GetFocusWidget() : nullptr;
}

UWidget* UMythicAbilityPickerWidget::NavigateLibrary(EUINavigation Direction) {
    if (!AbilityList || !Library.IsValidIndex(SelectedIndex)) return NavigateSocket(Direction);
    if (auto* Entry=AbilityList->GetEntryWidgetFromItem<UMythicAbilityListEntry>(Library[SelectedIndex])) return Entry->GetFocusWidget();
    // The selected row can be outside the virtualized pool. Keep focus in this region
    // until the requested row materializes; a subsequent move out cancels the handoff.
    PendingFocusItem=Library[SelectedIndex];
    AbilityList->RequestScrollItemIntoView(Library[SelectedIndex]);
    return AbilityList;
}

UWidget* UMythicAbilityPickerWidget::NavigateDetail(EUINavigation Direction) {
    auto* Definition=SelectedDefinition();
    if (Definition && !PendingRequest.IsValid()) for (int32 i=0;i<FMath::Min(Definition->Modifiers.Num(),ModifierButtons.Num());++i) if (ModifierButtons[i]) return ModifierButtons[i];
    return nullptr;
}

void UMythicAbilityPickerWidget::RefreshNavigation() {
    FCustomWidgetNavigationDelegate LibraryNav; LibraryNav.BindDynamic(this,&ThisClass::NavigateLibrary);
    FCustomWidgetNavigationDelegate DetailNav; DetailNav.BindDynamic(this,&ThisClass::NavigateDetail);
    AbilityList->SetNavigationRuleCustom(EUINavigation::Down, DetailNav);
    for (int32 i=0;i<StripSockets.Num();++i) if (auto* Focus=StripSockets[i]->GetFocusWidget()) {
        Focus->SetNavigationRuleCustom(EUINavigation::Down,LibraryNav);
        if (i>0) Focus->SetNavigationRuleExplicit(EUINavigation::Left,StripSockets[i-1]->GetFocusWidget());
        if (i+1<StripSockets.Num()) Focus->SetNavigationRuleExplicit(EUINavigation::Right,StripSockets[i+1]->GetFocusWidget());
        else Focus->SetNavigationRuleCustom(EUINavigation::Right,DetailNav);
    }
    TArray<UWidget*,TInlineAllocator<16>> DetailControls;
    auto* Definition=SelectedDefinition();
    if (Definition && !PendingRequest.IsValid()) for (int32 i=0;i<FMath::Min(Definition->Modifiers.Num(),ModifierButtons.Num());++i) if (ModifierButtons[i]) DetailControls.Add(ModifierButtons[i]);
    for (int32 i=0;i<DetailControls.Num();++i) {
        auto* Control=DetailControls[i];
        Control->SetNavigationRuleCustom(EUINavigation::Left,LibraryNav);
        Control->SetNavigationRuleExplicit(EUINavigation::Up,DetailControls[(i+DetailControls.Num()-1)%DetailControls.Num()]);
        Control->SetNavigationRuleExplicit(EUINavigation::Down,DetailControls[(i+1)%DetailControls.Num()]);
        Control->SetNavigationRuleBase(EUINavigation::Right,EUINavigationRule::Stop);
    }
}
void UMythicAbilityPickerWidget::HandlePrimary() {
    if (!IsActivated() || bClosing || CollectionBar->HandleAccept()) return;
    for (int32 i=0;i<ModifierButtons.Num();++i) if (AbilityHasFocus(ModifierButtons[i])) { ToggleModifier(i); return; }
    for (int32 i = 0; i < StripSockets.Num(); ++i) {
        if (AbilityHasFocus(StripSockets[i])) {
            SelectSocket(i);
            return;
        }
    }
    if (Library.IsValidIndex(SelectedIndex) && UMythicCollectionBar::IsInView(*AbilityList, Library[SelectedIndex])) {
        ActivateAbility(SelectedIndex);
    }
}

void UMythicAbilityPickerWidget::OnSocketFocus(int32 Index, bool bOn) {
    if (IsActivated() && !bClosing) RefreshDetail();
}

void UMythicAbilityPickerWidget::ActivateAbility(int32 Index) {
    if (!IsActivated() || bClosing || !Library.IsValidIndex(Index) || PendingRequest.IsValid()) return;
    if (!CollectionBar->Matches().Contains(Library[Index].Get())) return;
    SelectAbility(Index);
    const auto *Skills = FindSkills();
    if (!Skills || !SelectedDefinition() || !Skills->IsSkillUnlocked(SelectedDefinition())) {
        if (AbilityList) {
            if (auto *Entry = AbilityList->GetEntryWidgetFromItem<UMythicAbilityListEntry>(Library[Index])) Entry->PlayRefuse();
        }
        return;
    }
    Submit(Placement(*Skills, SelectedSlot, SelectedDefinition()));
}
void UMythicAbilityPickerWidget::UnequipCurrent() {
    if (!CollectionBar->HasControlsFocus()) Submit(EMythicAbilityAction::Unequip);
}
void UMythicAbilityPickerWidget::ToggleModifier(int32 Index) {
    auto* Definition=SelectedDefinition(); auto* Skills=FindSkills();
    if (Definition && Skills && Definition->Modifiers.IsValidIndex(Index)) Submit(EMythicAbilityAction::Modifier,Definition->Modifiers[Index].ModifierId,!Skills->IsModifierActive(Definition,Index));
}
void UMythicAbilityPickerWidget::Submit(EMythicAbilityAction Action,FName Id,bool bActive) {
    if (PendingRequest.IsValid() || bClosing) return;
    auto* Skills=FindSkills(); auto* Definition=Action==EMythicAbilityAction::Unequip ? nullptr:SelectedDefinition();
    const auto Result=Skills ? Skills->Preflight(Action,SelectedSlot,Definition,Id,bActive):EMythicAbilityResult::NotReady;
    if (Result != EMythicAbilityResult::Success) {
        if (StripSockets.IsValidIndex(SelectedSlot)) StripSockets[SelectedSlot]->PlayRefuse();
        SetNotice(UMythicSkillComponent::DescribeResult(Result));
        return;
    }
    BindSkills(); PendingRequest=FGuid::NewGuid(); PendingRevision=INDEX_NONE; RefreshDetail();
    if (GetWorld()) GetWorld()->GetTimerManager().SetTimer(PendingTimer,FTimerDelegate::CreateWeakLambda(this,[this](){
        PendingRequest.Invalidate(); PendingRevision=INDEX_NONE; SetNotice(NSLOCTEXT("Mythic","AbilityRequestTimeout","The loadout update has not arrived. Check your connection and try again."));
        if (!IsActivated() && !bOnLayer) UnbindSkills();
    }),10.0f,false);
    Skills->ServerRequestAbilityAction(PendingRequest, Action, SelectedSlot, Definition, Id, bActive, Skills->GetRevision());
}
void UMythicAbilityPickerWidget::HandleResult(FGuid Id,EMythicAbilityResult Result,int32 Revision) {
    if (Id!=PendingRequest) return;
    if (Result==EMythicAbilityResult::Success) { PendingRevision=Revision; Refresh(); }
    else {
        PendingRequest.Invalidate();
        PendingRevision = INDEX_NONE;
        if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(PendingTimer);
        if (IsActivated() && !bClosing && StripSockets.IsValidIndex(SelectedSlot)) StripSockets[SelectedSlot]->PlayRefuse();
        SetNotice(UMythicSkillComponent::DescribeResult(Result));
        if (!IsActivated() && !bOnLayer) UnbindSkills();
    }
}
