// Copyright Stellar Games. All Rights Reserved.

#include "UI/Widgets/MythicCollectionBar.h"

#include "CommonActionWidget.h"
#include "CommonButtonBase.h"
#include "Components/EditableText.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ListView.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/TileView.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputSubsystems.h"
#include "Input/CommonUIInputTypes.h"
#include "InputAction.h"
#include "Itemization/Inventory/ViewModels/InventoryVM.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "UI/Inventory/MythicBackpackWidget.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "UI/Widgets/MythicListEntry.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

#define LOCTEXT_NAMESPACE "MythicCollection"

namespace {
bool HasCollectionFocus(const UWidget &Widget) {
    return Widget.HasAnyUserFocus() || Widget.HasFocusedDescendants();
}

int32 VisibleChoices(const UListView &List) {
    const auto Size = List.GetCachedGeometry().GetLocalSize();
    if (const auto *Tiles = Cast<UTileView>(&List)) {
        const int32 Across = FMath::FloorToInt(Size.X / FMath::Max(1.f, Tiles->GetEntryWidth() + Tiles->GetHorizontalEntrySpacing()));
        // The stamp extends past the last row. A small inset prevents Slate from drawing a spare row.
        const float Gap = Tiles->GetVerticalEntrySpacing();
        const int32 Down = FMath::RoundToInt((Size.Y + Gap) / FMath::Max(1.f, Tiles->GetEntryHeight() + Gap));
        return FMath::Max(1, Across) * FMath::Max(1, Down);
    }
    int32 Count = 0;
    const auto &Geometry = List.GetCachedGeometry();
    for (const UUserWidget *Entry : List.GetDisplayedEntryWidgets()) {
        const auto &Cell = Entry->GetCachedGeometry();
        const auto Centre = Geometry.AbsoluteToLocal(Cell.LocalToAbsolute(Cell.GetLocalSize() * .5f));
        Count += Centre.X >= 0.f && Centre.X < Size.X && Centre.Y >= 0.f && Centre.Y < Size.Y;
    }
    return FMath::Max(Count, 1);
}
}

FMythicCollectionChoice::FMythicCollectionChoice(UObject *Source, const FText &Name)
    : Item(Source), Search(Name.ToString()) {}

void FMythicCollectionChoice::Include(const FText &Text) {
    if (Text.IsEmpty()) return;
    Search.AppendChar(TEXT(' '));
    Search.Append(Text.ToString());
}

void FMythicCollectionFilter::SetQuery(const FString &Query) {
    Words.Reset();
    Query.ParseIntoArrayWS(Words);
}

bool FMythicCollectionFilter::IsActive() const {
    return !Words.IsEmpty() || Group != INDEX_NONE;
}

bool FMythicCollectionFilter::Accepts(const FMythicCollectionChoice &Choice, TConstArrayView<FMythicCollectionGroup> Groups) const {
    if (Groups.IsValidIndex(Group) && !Choice.Tags.HasAny(Groups[Group].Includes)) return false;
    for (const FString &Word : Words) {
        if (!Choice.Search.Contains(Word, ESearchCase::IgnoreCase)) return false;
    }
    return true;
}

int32 FMythicCollectionFilter::PageTarget(int32 Selected, int32 Count, int32 PageSize, int32 Direction) {
    if (Count <= 0) return INDEX_NONE;
    if (Selected == INDEX_NONE) return Direction < 0 ? Count - 1 : 0;
    const int32 Step = FMath::Max(PageSize, 1);
    return FMath::Clamp(Selected + Direction * Step, 0, Count - 1);
}

void UMythicCollectionBar::NativeOnInitialized() {
    Super::NativeOnInitialized();
    if (bSeparateHeading) {
        HeadingRow->AddChildToHorizontalBox(CategoryLabel)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        HeadingRow->AddChildToHorizontalBox(PageTotals)->SetVerticalAlignment(VAlign_Center);
    }
    GroupSpan = TabRoom->GetWidthOverride();
    Search->OnTextChanged.AddUniqueDynamic(this, &ThisClass::QueryChanged);
    Search->OnTextCommitted.AddUniqueDynamic(this, &ThisClass::QueryCommitted);
    const auto AddTab = [this](const FText &Name, UTexture2D *Mark) {
        auto *Tab = NewObject<UInventoryTabVM>(this);
        Tab->Initialize(Name, Mark, {}, false, false, {});
        Tabs.Add(Tab);
    };
    AddTab(LOCTEXT("All", "All"), AllIcon);
    for (const auto &Group : Groups) AddTab(Group.Name, Group.Icon);
    UMythicPackTab::BindCaption(*GroupTabs, *GroupName, *TabPreview);
    GroupTabs->OnItemSelectionChanged().AddUObject(this, &ThisClass::SelectGroup);
    ClearButton->OnClicked().AddUObject(this, &ThisClass::ClearFilters);
    // Submitting a query can move focus from Search to Clear without leaving this bar.
    ClearButton->OnFocusReceived().AddWeakLambda(this, [this] {
        bPointingAtClear = false;
        ControlsChanged();
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
    });
    ClearButton->OnFocusLost().AddUObject(this, &ThisClass::ControlsChanged);
    ClearButton->OnHovered().AddWeakLambda(this, [this] {
        if (!UMythicUIActionRouter::IsPointerMoving(GetOwningLocalPlayer())) return;
        bPointingAtClear = true;
        LightControls();
        if (!HasCollectionFocus(*ClearButton)) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
    });
    ClearButton->OnUnhovered().AddWeakLambda(this, [this] {
        bPointingAtClear = false;
        LightControls();
    });
    ClearButton->OnPressed().AddWeakLambda(this, [this] {
        LightControls();
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Press);
    });
    ClearButton->OnReleased().AddUObject(this, &ThisClass::LightControls);
    for (auto *Glyph : {PreviousGlyph.Get(), NextGlyph.Get(), BeforeGroup.Get(), AfterGroup.Get(), SearchGlyph.Get()}) {
        FMythicActionRim::Attach(*Glyph);
    }
}

void UMythicCollectionBar::NativeConstruct() {
    Super::NativeConstruct();
    GroupTabs->SetScrollbarVisibility(ESlateVisibility::Collapsed);
    if (Grid.IsValid()) Grid->SetScrollbarVisibility(ESlateVisibility::Collapsed);
    Listen(PreviousPage, *PreviousGlyph, FSimpleDelegate::CreateUObject(this, &ThisClass::Page, -1));
    Listen(NextPage, *NextGlyph, FSimpleDelegate::CreateUObject(this, &ThisClass::Page, 1));
    Listen(PreviousGroup, *BeforeGroup, FSimpleDelegate::CreateUObject(this, &ThisClass::StepGroup, -1));
    Listen(NextGroup, *AfterGroup, FSimpleDelegate::CreateUObject(this, &ThisClass::StepGroup, 1));
    Listen(FindChoice, *SearchGlyph, FSimpleDelegate::CreateUObject(this, &ThisClass::FocusSearch));
    SetUpNavigation();
    UpdatePageHints();
}

void UMythicCollectionBar::Listen(const UInputAction *Action, UCommonActionWidget &Glyph, FSimpleDelegate Callback) {
    if (!Action) return;
    FBindUIActionArgs Args(Action, false, MoveTemp(Callback));
    Args.InputMode = ECommonInputMode::Menu;
    Glyph.SetInputActionBinding(Bindings.Add_GetRef(RegisterUIActionBinding(Args)));
}

void UMythicCollectionBar::NativeDestruct() {
    for (auto &Handle : Bindings) Handle.Unregister();
    Bindings.Reset();
    bSubmitting = false;
    Super::NativeDestruct();
}

void UMythicCollectionBar::Connect(UListView &List) {
    Grid = &List;
    if (auto *Window = Cast<UMythicRowWindow>(List.GetParent())) {
        Window->OnReflow.BindUObject(this, &ThisClass::FitResults);
    }
    List.SetScrollbarVisibility(ESlateVisibility::Collapsed);
    List.OnItemSelectionChanged().AddWeakLambda(this, [this](UObject *Item) {
        // A temporary search result must not replace the place the player left in the full group.
        if (Item && Filter.Words.IsEmpty()) ChoiceByGroup.Add(Filter.Group, Item);
    });
    List.OnItemScrolledIntoView().AddWeakLambda(this, [this](UObject *Item, UUserWidget &) {
        if (Item == PendingReveal) PendingReveal.Reset();
    });
    List.OnListViewScrolled().AddWeakLambda(this, [this, &List](float Offset, float) {
        UpdatePageHints();
        auto *Target = PendingReveal.Get();
        if (!Target || List.GetSelectedItem() != Target) return;
        // A shorter category can reuse the entire last row. No new tile announces the restored end offset.
        if (Offset > List.GetIndexForItem(Target)) {
            PendingReveal.Reset();
            if (auto *Window = Cast<UMythicRowWindow>(List.GetParent())) Window->ReframeSelection();
        }
    });
    List.OnEntryWidgetGenerated().AddWeakLambda(this, [this](UUserWidget &) { UpdatePageHints(); });
    SetUpNavigation();
}

void UMythicCollectionBar::SetUpNavigation() {
    if (!Grid.IsValid()) return;
    UWidget *GroupsOrSearch = Rotation.Num() > 1 ? static_cast<UWidget *>(GroupTabs.Get()) : Search.Get();
    Grid->SetNavigationRuleExplicit(EUINavigation::Up, GroupsOrSearch);
    GroupTabs->SetNavigationRuleExplicit(EUINavigation::Up, Search);
    GroupTabs->SetNavigationRuleExplicit(EUINavigation::Down, Grid.Get());
    UWidget *Below = Rotation.Num() > 1 ? static_cast<UWidget *>(GroupTabs.Get()) : Grid.Get();
    Search->SetNavigationRuleExplicit(EUINavigation::Down, Below);
    ClearButton->SetNavigationRuleExplicit(EUINavigation::Down, Below);
}

void UMythicCollectionBar::Reset() {
    TGuardValue<bool> Guard(bUpdating, true);
    Search->SetText(FText());
    Filter = {};
    LastMatch.Reset();
    ChoiceByGroup.Reset();
    bPointingAtClear = false;
    PendingReveal.Reset();
    bSubmitting = false;
    Results.Reset();
    Source.Reset();
    Rotation.Reset();
}

void UMythicCollectionBar::Present(TArray<FMythicCollectionChoice> Choices) {
    Source = MoveTemp(Choices);
    Rotation.Reset();
    Rotation.Add(INDEX_NONE);
    TArray<TBitArray<>> Sets;
    for (int32 Index = 0; Index < Groups.Num(); ++Index) {
        TBitArray<> Members;
        Members.Reserve(Source.Num());
        for (const auto &Choice : Source) Members.Add(Choice.Tags.HasAny(Groups[Index].Includes));
        // Keep a depleted category visible. A last sale must never arm the next category.
        if (Index != Filter.Group && (!Members.Contains(true) || !Members.Contains(false) || Sets.Contains(Members))) continue;
        Rotation.Add(Index);
        Sets.Add(MoveTemp(Members));
    }
    // A row of filters longer than the library costs more moves than it saves.
    if (Filter.Group == INDEX_NONE && Rotation.Num() >= Source.Num()) Rotation.SetNum(1);
    UpdateTabs();
    Update(false);
}

void UMythicCollectionBar::Update(bool bNotify, bool bContinuingQuery) {
    TGuardValue<bool> Guard(bUpdating, true);
    if (bNotify && !bContinuingQuery && Grid.IsValid() && Grid->GetSelectedItem()) LastMatch = Grid->GetSelectedItem();
    Results.Reset(Source.Num());
    for (const FMythicCollectionChoice &Choice : Source) {
        if (!Filter.Accepts(Choice, Groups)) continue;
        auto *Item = Choice.Item.Get();
        if (Item && (!MatchEntry.IsBound() || MatchEntry.Execute(Item, Filter.Words))) Results.Add(Item);
    }
    auto *Tab = Tabs[Filter.Group + 1].Get();
    GroupName->SetText(Tab->GetTabName());
    if (GroupTabs->GetSelectedItem() != Tab) {
        GroupTabs->SetSelectedItem(Tab);
        GroupTabs->RequestScrollItemIntoView(Tab);
    }
    SetUpNavigation();
    LightControls();
    ClearButton->SetVisibility(Filter.IsActive() ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    ResultCount->SetText(Filter.IsActive()
        ? FText::Format(LOCTEXT("Count", "{0} / {1}"), Results.Num(), Source.Num())
        : FText::AsNumber(Results.Num()));
    if (bNotify) OnFilterChanged.ExecuteIfBound();
    FitResults();
}

void UMythicCollectionBar::FitResults() {
    if (Grid.IsValid()) {
        // Leave the reading at the same height as each new letter changes the matches.
        if (auto *Window = Cast<UMythicRowWindow>(Grid->GetParent())) Window->FitRows(Source.Num());
    }
    UpdatePageHints();
}

void UMythicCollectionBar::UpdateTabs() {
    TGuardValue<bool> Guard(bUpdating, true);
    TArray<UObject *> Items;
    Items.Reserve(Rotation.Num());
    for (int32 Index : Rotation) Items.Add(Tabs[Index + 1]);
    if (GroupTabs->GetListItems() != Items) {
        GroupTabs->SetListItems(Items);
        // A mark needs a full square to stay legible on a narrow shelf.
        TabRoom->SetWidthOverride(FMath::Min(GroupSpan, Items.Num() * TabRoom->GetHeightOverride()));
        if (auto *Current = GroupTabs->GetSelectedItem()) GroupTabs->RequestScrollItemIntoView(Current);
    }
    TabRow->SetVisibility(Rotation.Num() > 1 ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
}

bool UMythicCollectionBar::IsBrowsing() const {
    return IsVisible() && (!PageSource.IsBound() || PageSource.Execute());
}

void UMythicCollectionBar::FocusSearch() {
    if (!IsBrowsing() || IsSearching()) return;
    Search->SetUserFocus(GetOwningPlayer());
}

void UMythicCollectionBar::SelectGroup(UObject *Tab) {
    if (!Tab || bUpdating) return;
    const int32 Index = Tabs.IndexOfByKey(Tab);
    if (Index == INDEX_NONE || Filter.Group == Index - 1) return;
    Filter.Group = Index - 1;
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Page);
    Update(true);
}

void UMythicCollectionBar::StepGroup(int32 Direction) {
    if (!IsBrowsing() || IsSearching() || Rotation.Num() < 2) return;
    const int32 Next = (Rotation.IndexOfByKey(Filter.Group) + Direction + Rotation.Num()) % Rotation.Num();
    SelectGroup(Tabs[Rotation[Next] + 1]);
    ReturnToChoices();
}

void UMythicCollectionBar::ClearFilters() {
    if (!Filter.IsActive()) return;
    TGuardValue<bool> Guard(bUpdating, true);
    Filter = {};
    Search->SetText(FText());
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Back);
    Update(true);
    ReturnToChoices();
}

void UMythicCollectionBar::QueryChanged(const FText &Value) {
    if (bUpdating) return;
    // A partial word may hide the choice the player expects back after clearing the search.
    const bool bContinuingQuery = !Filter.Words.IsEmpty();
    Filter.SetQuery(Value.ToString());
    Update(true, bContinuingQuery);
}

void UMythicCollectionBar::QueryCommitted(const FText &, ETextCommit::Type Commit) {
    if (bUpdating) return;
    if (Commit == ETextCommit::OnEnter) SubmitSearch();
}

void UMythicCollectionBar::SubmitSearch() {
    // An IME can deliver the final letter with Enter. The same press must never buy, craft or equip.
    if (bSubmitting) return;
    bSubmitting = true;
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this] {
        if (!bSubmitting) return;
        bSubmitting = false;
        if (IsActivated() && IsBrowsing() && IsSearching()) ReturnToChoices();
    }));
}

bool UMythicCollectionBar::IsSearching() const {
    return HasCollectionFocus(*Search);
}

UWidget *UMythicCollectionBar::FocusedControl() const {
    // CommonUI asks for focus again before the first key from a new device reaches the query.
    if (IsSearching()) return Search;
    if (HasCollectionFocus(*ClearButton)) return ClearButton;
    if (HasCollectionFocus(*GroupTabs)) return GroupTabs;
    return nullptr;
}

bool UMythicCollectionBar::HasControlsFocus() const {
    return bSubmitting || HasCollectionFocus(*this);
}

bool UMythicCollectionBar::PresentControlAction(FUIActionBindingHandle Accept) const {
    if (!HasControlsFocus()) return false;
    const bool bClear = !bSubmitting && Filter.IsActive() && HasCollectionFocus(*ClearButton);
    if (bClear) Accept.SetDisplayName(ResetLabel->GetText());
    const bool bBrowse = !bSubmitting && !Results.IsEmpty() && HasCollectionFocus(*GroupTabs);
    if (bBrowse) Accept.SetDisplayName(NSLOCTEXT("MythicPack", "BrowseCategory", "Browse"));
    Accept.SetDisplayInActionBar(bClear || bBrowse);
    return true;
}

void UMythicCollectionBar::NativeOnAddedToFocusPath(const FFocusEvent &Event) {
    Super::NativeOnAddedToFocusPath(Event);
    if (auto *Local = GetOwningLocalPlayer()) {
        if (auto *Router = Local->GetSubsystem<UMythicUIActionRouter>()) Router->SetCollection(this);
    }
    ControlsChanged();
}

void UMythicCollectionBar::NativeOnRemovedFromFocusPath(const FFocusEvent &Event) {
    Super::NativeOnRemovedFromFocusPath(Event);
    ControlsChanged();
}

void UMythicCollectionBar::ControlsChanged() {
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this] {
        LightControls();
        OnControlsFocusChanged.ExecuteIfBound();
    }));
}

bool UMythicCollectionBar::HandleBack() {
    if (IsSearching()) {
        // Escape can restore the edit box's original text before the filter gets a text event.
        if (!Filter.Words.IsEmpty() || !Search->GetText().IsEmpty()) {
            TGuardValue<bool> Guard(bUpdating, true);
            Filter.SetQuery(FString());
            Search->SetText(FText());
            Update(true, true);
        }
        ReturnToChoices();
        return true;
    }
    if (!Filter.IsActive()) return false;
    ClearFilters();
    return true;
}

bool UMythicCollectionBar::HandleAccept() {
    if (!HasControlsFocus()) return false;
    if (bSubmitting) return true;
    if (IsSearching()) SubmitSearch();
    else if (HasCollectionFocus(*GroupTabs)) ReturnToChoices();
    else if (HasCollectionFocus(*ClearButton)) ClearFilters();
    return true;
}

void UMythicCollectionBar::LightControls() {
    const auto &Style = FMythicUIStyle::Get();
    SearchHint->SetVisibility(Search->GetText().IsEmpty() && !IsSearching()
        ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    SearchHint->SetColorAndOpacity(Style.InkLabel);
    const bool bFocused = HasCollectionFocus(*ClearButton);
    const bool bHot = Filter.IsActive() && (bFocused || bPointingAtClear);
    const bool bPressed = ClearButton->IsPressed();
    ResetLabel->SetColorAndOpacity(bFocused || bPressed ? Style.AccentBright : bHot ? Style.Ink : Style.InkLabel);
    UMythicUIManagerSubsystem::Transition(ResetLabel, Filter.IsActive()
        ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed, {}, bPressed ? .72f : 1.f);
    UMythicUIManagerSubsystem::Transition(ClearLight, bHot
        ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed, {}, bPressed ? 1.f : bFocused ? .86f : .63f);
}

UObject *UMythicCollectionBar::PreviousChoice() const {
    if (Filter.Words.IsEmpty()) {
        if (auto *Remembered = ChoiceByGroup.FindRef(Filter.Group).Get(); Remembered && Results.Contains(Remembered)) return Remembered;
    }
    if (Grid.IsValid() && Results.Contains(Grid->GetSelectedItem())) return Grid->GetSelectedItem();
    return Results.Contains(LastMatch.Get()) ? LastMatch.Get() : nullptr;
}

bool UMythicCollectionBar::IsInView(const UListView &List, UObject *Item) {
    // Overscan entries are alive before the player can see them.
    const auto *Entry = Item ? List.GetEntryWidgetFromItem(Item) : nullptr;
    if (!Entry) return false;
    const auto &Bounds = Entry->GetCachedGeometry();
    return !Bounds.GetLocalSize().IsNearlyZero() && List.GetCachedGeometry().IsUnderLocation(
        Bounds.GetAbsolutePositionAtCoordinates(FVector2D(.5, .5)));
}

void UMythicCollectionBar::Reveal(UObject *Item) {
    UListView *List = Grid.Get();
    if (!List || !Item) return;
    const int32 Index = List->GetIndexForItem(Item);
    if (Index == INDEX_NONE) return;
    PendingReveal = Item;
    if (Index == 0) List->ScrollToTop();
    if (List->GetSelectedItem() != Item) List->SetSelectedItem(Item);
    List->RequestScrollItemIntoView(Item);
}

UWidget *UMythicCollectionBar::EmptyTarget() const {
    return Filter.IsActive() ? static_cast<UWidget *>(ClearButton.Get()) : Search.Get();
}

void UMythicCollectionBar::ReturnToChoices() {
    if (auto *List = Grid.Get(); List && List->GetNumItems() > 0) {
        auto *Item = List->GetSelectedItem();
        const int32 Index = FMath::Max(0, List->GetIndexForItem(Item));
        Reveal(List->GetItemAt(Index));
        // Give the list focus while the destination tile is being made.
        if (!HasCollectionFocus(*List)) List->SetUserFocus(GetOwningPlayer());
        List->NavigateToIndex(Index);
    } else {
        EmptyTarget()->SetUserFocus(GetOwningPlayer());
    }
}

bool UMythicCollectionBar::PreviewShortcut(const FKeyEvent &Event) {
    // Slate's page keys count live rows outside the window. Use the player's bindings and visible row count.
    if (!IsBrowsing() || IsSearching() || Event.GetKey().IsGamepadKey()) return false;
    auto *Local = GetOwningLocalPlayer();
    const auto *Input = Local ? Local->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
    if (!Input) return false;
    const auto MatchesKey = [&](const UInputAction *Action) {
        return Action && Input->QueryKeysMappedToAction(Action).Contains(Event.GetKey());
    };
    if (MatchesKey(FindChoice)) FocusSearch();
    else if (MatchesKey(PreviousPage)) Page(-1);
    else if (MatchesKey(NextPage)) Page(1);
    else if (MatchesKey(PreviousGroup)) StepGroup(-1);
    else if (MatchesKey(NextGroup)) StepGroup(1);
    else return false;
    return true;
}

void UMythicCollectionBar::Page(int32 Direction) {
    if (!IsBrowsing() || IsSearching()) return;
    auto *List = PageSource.IsBound() ? PageSource.Execute() : Grid.Get();
    if (!List || !List->IsVisible()) return;
    const int32 Current = List->GetIndexForItem(List->GetSelectedItem());
    const int32 PageSize = VisibleChoices(*List);
    const int32 Next = FMythicCollectionFilter::PageTarget(Current, List->GetNumItems(), PageSize, Direction);
    if (Next == INDEX_NONE || Next == Current) return;
    const int32 Offset = FMath::RoundToInt(List->GetScrollOffset());
    const int32 Start = FMath::Clamp(Offset + Direction * PageSize, FMath::Max(0, Next - PageSize + 1), Next);
    List->SetScrollOffset(Start);
    List->SetSelectedIndex(Next);
    List->NavigateToIndex(Next);
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Page);
}

void UMythicCollectionBar::UpdatePageHints() {
    const auto *List = PageSource.IsBound() ? PageSource.Execute() : Grid.Get();
    const bool bShow = List && List->GetCachedGeometry().GetLocalSize().X > 0 && List->GetNumItems() > VisibleChoices(*List);
    if (bShowingPages == bShow) return;
    bShowingPages = bShow;
    // Reserve the parent's space so hiding a page key never moves the other controls.
    for (auto *Dock : {PreviousGlyphDock.Get(), NextGlyphDock.Get()}) {
        UMythicUIManagerSubsystem::Transition(Dock, bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
}

#undef LOCTEXT_NAMESPACE
