// Copyright Stellar Games. All Rights Reserved.

#include "UI/Widgets/MythicCollectionBar.h"

#include "Algo/Find.h"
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
#include "Fonts/FontMeasure.h"
#include "Internationalization/Culture.h"
#include "Internationalization/FastDecimalFormat.h"
#include "Internationalization/Internationalization.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/CommonUIInputTypes.h"
#include "InputAction.h"
#include "Layout/WidgetPath.h"
#include "Itemization/Inventory/ViewModels/InventoryVM.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "UI/Inventory/MythicBackpackWidget.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "UI/Widgets/MythicListEntry.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "UI/Widgets/MythicTextEntry.h"

#define LOCTEXT_NAMESPACE "MythicCollection"

namespace {
bool HasCollectionFocus(const UWidget &Widget) {
    return Widget.HasAnyUserFocus() || Widget.HasFocusedDescendants();
}

struct FChoiceWindow {
    int32 Offset;
    int32 Capacity;
    int32 Columns;
};

FChoiceWindow VisibleChoices(const UListView &List) {
    const auto Size = List.GetCachedGeometry().GetLocalSize();
    if (const auto *Tiles = Cast<UTileView>(&List)) {
        const int32 Columns = UMythicRowWindow::TileColumns(*Tiles);
        // The stamp extends past the last row. A small inset prevents Slate from drawing a spare row.
        const float Gap = Tiles->GetVerticalEntrySpacing();
        const int32 Down = FMath::RoundToInt((Size.Y + Gap) / FMath::Max(1.f, Tiles->GetEntryHeight() + Gap));
        return {FMath::RoundToInt(List.GetScrollOffset() / Columns) * Columns, Columns * FMath::Max(1, Down), Columns};
    }
    int32 Count = 0;
    const auto &Geometry = List.GetCachedGeometry();
    for (const UUserWidget *Entry : List.GetDisplayedEntryWidgets()) {
        const auto &Cell = Entry->GetCachedGeometry();
        const auto Centre = Geometry.AbsoluteToLocal(Cell.LocalToAbsolute(Cell.GetLocalSize() * .5f));
        Count += Centre.X >= 0.f && Centre.X < Size.X && Centre.Y >= 0.f && Centre.Y < Size.Y;
    }
    return {FMath::RoundToInt(List.GetScrollOffset()), FMath::Max(Count, 1), 1};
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

bool FMythicCollectionFilter::CanHideShelfControls(int32 Count, int32 Columns, bool bGroups, bool bEditing) const {
    return !IsActive() && !bEditing && !bGroups && Count <= FMath::Max(1, Columns);
}

bool FMythicCollectionFilter::InGroup(const FMythicCollectionChoice &Choice, TConstArrayView<FMythicCollectionGroup> Groups) const {
    return !Groups.IsValidIndex(Group) || Choice.Tags.HasAny(Groups[Group].Includes);
}

bool FMythicCollectionFilter::MatchesText(const FString &Text) const {
    for (const FString &Word : Words) {
        if (!Text.Contains(Word, ESearchCase::IgnoreCase)) return false;
    }
    return true;
}

int32 FMythicCollectionFilter::PageEdge(int32 First, int32 Count, int32 PageSize, int32 Direction) {
    if (Count <= 0) return INDEX_NONE;
    const int32 Top = FMath::Clamp(First, 0, Count - 1);
    return Direction > 0 ? Top : FMath::Min(Top + FMath::Max(1, PageSize), Count) - 1;
}

int32 FMythicCollectionFilter::PageTarget(int32 Selected, int32 Count, int32 PageSize, int32 Direction) {
    if (Count <= 0) return INDEX_NONE;
    if (Selected == INDEX_NONE) return Direction < 0 ? Count - 1 : 0;
    const int32 Step = FMath::Max(PageSize, 1);
    return FMath::Clamp(Selected + Direction * Step, 0, Count - 1);
}

FMythicCollectionPage::FMythicCollectionPage(int32 Offset, int32 Capacity, int32 Found, int32 Available)
    : Matches(Found), Total(Available) {
    if (Capacity <= 0 || Matches <= Capacity) return;
    First = FMythicCollectionFilter::PageEdge(Offset, Matches, Capacity, 1) + 1;
    Last = FMythicCollectionFilter::PageEdge(Offset, Matches, Capacity, -1) + 1;
}

FText FMythicCollectionPage::Caption() const {
    // Page numbers leave room to edit the query, including in locales with wide group separators.
    const auto *Digits = &FNumberFormattingOptions::DefaultNoGrouping();
    const auto Found = FText::AsNumber(Matches, Digits);
    if (!First) {
        return Matches == Total ? Found : FText::Format(LOCTEXT("Count", "{0} / {1}"), Found, FText::AsNumber(Total, Digits));
    }
    return FText::Format(LOCTEXT("PageRange", "{0}–{1} / {2}"),
        FText::AsNumber(First, Digits), FText::AsNumber(Last, Digits), Found);
}

bool FMythicCollectionPage::HasIndex(int32 Index) const {
    return First ? Index >= First - 1 && Index < Last : Index >= 0 && Index < Matches;
}

bool UMythicCollectionBar::SelectionOffPage() const {
    const auto *List = Grid.Get();
    if (!List || !List->GetSelectedItem()) return false;
    const int32 Count = List->GetNumItems();
    const int32 Index = List->GetIndexForItem(List->GetSelectedItem());
    if (DisplayedPage && DisplayedPage->Matches == Count) return !DisplayedPage->HasIndex(Index);

    // Short replies bypass search. Only the list knows which of those entries are in view.
    const auto Window = VisibleChoices(*List);
    return !FMythicCollectionPage(Window.Offset, Window.Capacity, Count, Count).HasIndex(Index);
}

void UMythicCollectionBar::NativeOnInitialized() {
    Super::NativeOnInitialized();
    if (bSeparateHeading) {
        HeadingRow->AddChildToHorizontalBox(CategoryLabel)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        HeadingRow->AddChildToHorizontalBox(PageTotals)->SetVerticalAlignment(VAlign_Center);
    }
    GroupSpan = TabRoom->GetWidthOverride();
    // Keep focus until the IME has finished. SubmitSearch hands it to the actual result next frame.
    SearchField->Editor->SetClearKeyboardFocusOnCommit(false);
    SearchField->Editor->OnTextChanged.AddUniqueDynamic(this, &ThisClass::QueryChanged);
    SearchField->Editor->OnTextCommitted.AddUniqueDynamic(this, &ThisClass::QueryCommitted);
    const auto AddTab = [this](const FText &Name, UTexture2D *Mark) {
        auto *Tab = NewObject<UInventoryTabVM>(this);
        Tab->Initialize(Name, Mark, {}, false, false, {});
        Tabs.Add(Tab);
    };
    AddTab(LOCTEXT("All", "All"), AllIcon);
    for (const auto &Group : Groups) AddTab(Group.Name, Group.Icon);
    UMythicPackTab::BindCaption(*GroupTabs, *GroupName, *TabPreview);
    GroupTabs->OnItemSelectionChanged().AddUObject(this, &ThisClass::SelectGroup);
    ClearButton->OnClicked().AddUObject(this, &ThisClass::ClearSearch);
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
    Listen(PreviousPage, *PreviousGlyph, FSimpleDelegate::CreateUObject(this, &ThisClass::Page, -1));
    Listen(NextPage, *NextGlyph, FSimpleDelegate::CreateUObject(this, &ThisClass::Page, 1));
    Listen(FindChoice, *SearchGlyph, FSimpleDelegate::CreateUObject(this, &ThisClass::FocusSearch));
    BackGroup = Listen(PreviousGroup, *BeforeGroup, FSimpleDelegate::CreateUObject(this, &ThisClass::StepGroup, -1));
    ForwardGroup = Listen(NextGroup, *AfterGroup, FSimpleDelegate::CreateUObject(this, &ThisClass::StepGroup, 1));
    SyncGroupTabs();
}

void UMythicCollectionBar::NativeConstruct() {
    Super::NativeConstruct();
    GroupTabs->SetScrollbarVisibility(ESlateVisibility::Collapsed);
    SetUpNavigation();
    UpdatePageHints();
}

FUIActionBindingHandle UMythicCollectionBar::Listen(const UInputAction *Action, UCommonActionWidget &Glyph,
                                                  FSimpleDelegate Callback) {
    if (!Action) return {};
    FBindUIActionArgs Args(Action, false, MoveTemp(Callback));
    Args.InputMode = ECommonInputMode::Menu;
    const auto Handle = RegisterUIActionBinding(Args);
    Glyph.SetInputActionBinding(Handle);
    return Handle;
}

void UMythicCollectionBar::NativeDestruct() {
    bSubmitting = false;
    Super::NativeDestruct();
}

void UMythicCollectionBar::Connect(UListView &List, UCommonButtonBase *PageClear, bool bShop) {
    bShopShelf = bShop;
    ClearOnPage = PageClear;
    if (PageClear) ClearSize->SetVisibility(ESlateVisibility::Collapsed);
    Grid = &List;
    if (auto *Window = Cast<UMythicRowWindow>(List.GetParent())) {
        Window->OnReflow.AddUObject(this, &ThisClass::FitResults);
    }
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
    UWidget *GroupsOrSearch = HasGroupTabs() ? static_cast<UWidget *>(GroupTabs.Get()) : SearchField->Editor.Get();
    if (bShortShelf) Grid->SetNavigationRuleBase(EUINavigation::Up, EUINavigationRule::Stop);
    else Grid->SetNavigationRuleExplicit(EUINavigation::Up, GroupsOrSearch);
    GroupTabs->SetNavigationRuleExplicit(EUINavigation::Up, SearchField->Editor);
    GroupTabs->SetNavigationRuleExplicit(EUINavigation::Down, Grid.Get());
    UWidget *Below = HasGroupTabs() ? static_cast<UWidget *>(GroupTabs.Get()) : Grid.Get();
    if (!HasGroupTabs() && Results.IsEmpty() && Filter.IsActive() && ClearOnPage.IsValid()) Below = ClearOnPage.Get();
    SearchField->Editor->SetNavigationRuleExplicit(EUINavigation::Down, Below);
    ClearButton->SetNavigationRuleExplicit(EUINavigation::Down, Below);
}

void UMythicCollectionBar::Reset() {
    TGuardValue<bool> Guard(bUpdating, true);
    SearchField->Editor->SetText(FText());
    Filter = {};
    LastMatch.Reset();
    ChoiceByGroup.Reset();
    // A running fade can leave Clear visible on the next page.
    ClearButton->SetVisibility(ESlateVisibility::Collapsed);
    for (UWidget *Part : {static_cast<UWidget *>(ResetLabel.Get()), ClearLight.Get()}) {
        UMythicUIManagerSubsystem::CancelTransition(Part);
        Part->SetVisibility(ESlateVisibility::Collapsed);
    }
    bPointingAtClear = false;
    PendingReveal.Reset();
    bSubmitting = false;
    DisplayedPage.Reset();
    Results.Reset();
    Source.Reset();
    Rotation.Reset();
    SyncGroupTabs();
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
        if (!Filter.InGroup(Choice, Groups)) continue;
        auto *Item = Choice.Item.Get();
        if (!Item) continue;
        if (MatchEntry.IsBound() ? MatchEntry.Execute(Item, Filter.Words) : Filter.MatchesText(Choice.Search)) {
            Results.Add(Item);
        }
    }
    auto *Tab = Tabs[Filter.Group + 1].Get();
    GroupName->SetText(Tab->GetTabName());
    if (GroupTabs->GetSelectedItem() != Tab) {
        GroupTabs->SetSelectedItem(Tab);
        GroupTabs->RequestScrollItemIntoView(Tab);
    }
    SetUpNavigation();
    ClearButton->SetVisibility(!Filter.Words.IsEmpty() && !ClearOnPage.IsValid()
        ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    LightControls();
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
    SyncGroupTabs();
}

void UMythicCollectionBar::BindOrder(UWidget &Controls, UCommonActionWidget &Previous, UCommonActionWidget &Next,
    TDelegate<void(int32)> Step) {
    OrderControls = &Controls;
    OrderStep = MoveTemp(Step);
    FMythicActionRim::Attach(Previous);
    FMythicActionRim::Attach(Next);
    Previous.SetInputActionBinding(BackGroup);
    Next.SetInputActionBinding(ForwardGroup);
    SyncGroupTabs();
}

void UMythicCollectionBar::SyncGroupTabs() {
    // A hidden category row would consume the Journal's page keys and shoulder buttons.
    for (auto Handle : {BackGroup, ForwardGroup}) {
        if (!Handle.IsValid() || GetActionBindings().Contains(Handle) == CanStep()) continue;
        if (CanStep()) AddActionBinding(Handle);
        else RemoveActionBinding(Handle);
    }
    TabRow->SetVisibility(HasGroupTabs() ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
}

bool UMythicCollectionBar::IsBrowsing() const {
    return !bShortShelf && IsVisible() && (!PageSource.IsBound() || PageSource.Execute());
}

void UMythicCollectionBar::FocusSearch() {
    if (!IsBrowsing() || IsSearching()) return;
    SearchField->Editor->SetUserFocus(GetOwningPlayer());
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
    if (!IsBrowsing() || IsSearching()) return;
    if (!HasGroupTabs()) {
        if (CanStep()) OrderStep.Execute(Direction);
        return;
    }
    const int32 Next = (Rotation.IndexOfByKey(Filter.Group) + Direction + Rotation.Num()) % Rotation.Num();
    SelectGroup(Tabs[Rotation[Next] + 1]);
    ReturnToChoices();
}

void UMythicCollectionBar::ClearSearch() {
    TGuardValue<bool> Guard(bUpdating, true);
    Filter.SetQuery(FString());
    SearchField->Editor->SetText(FText());
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Back);
    Update(true, true);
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

FText UMythicCollectionBar::SearchText() const {
    return SearchField->Editor->GetText();
}

void UMythicCollectionBar::RestoreSearch(const FText &Query) {
    if (Query.IsEmpty()) return;
    TGuardValue<bool> Guard(bUpdating, true);
    SearchField->Editor->SetText(Query);
    Filter.SetQuery(Query.ToString());
}

bool UMythicCollectionBar::IsSearching() const {
    return HasCollectionFocus(*SearchField);
}

UWidget *UMythicCollectionBar::FocusedControl(const FWidgetPath *GettingFocus) const {
    // A focus change is announced before Slate has committed its new path.
    const auto Owns = [GettingFocus](const UWidget &Control) {
        return GettingFocus ? GettingFocus->ContainsWidget(Control.GetCachedWidget().Get()) : HasCollectionFocus(Control);
    };
    if (Owns(*SearchField)) return SearchField->Editor;
    if (Owns(*ClearButton)) return ClearButton;
    if (Owns(*GroupTabs)) return GroupTabs;
    return nullptr;
}

bool UMythicCollectionBar::HasControlsFocus() const {
    return bSubmitting || HasCollectionFocus(*this);
}

bool UMythicCollectionBar::PresentControlAction(FUIActionBindingHandle Accept) const {
    if (!HasControlsFocus()) return false;
    const bool bClear = !bSubmitting && ClearButton->IsVisible() && HasCollectionFocus(*ClearButton);
    if (bClear) Accept.SetDisplayName(ClearCaption());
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
        if (bShopShelf) UpdatePageHints();
        OnControlsFocusChanged.ExecuteIfBound();
    }));
}

FText UMythicCollectionBar::ClearCaption() const {
    return ResetLabel->GetText();
}

bool UMythicCollectionBar::HandleBack() {
    // Escape can restore the edit box's original text before the filter gets a text event.
    if (!Filter.Words.IsEmpty() || !SearchField->Editor->GetText().IsEmpty()) {
        ClearSearch();
    } else if (IsSearching()) {
        ReturnToChoices();
    } else if (Filter.Group != INDEX_NONE) {
        SelectGroup(Tabs[0]);
        ReturnToChoices();
    } else {
        return false;
    }
    return true;
}

bool UMythicCollectionBar::HandleAccept() {
    if (!HasControlsFocus()) return false;
    if (bSubmitting) return true;
    if (IsSearching()) SubmitSearch();
    else if (HasCollectionFocus(*GroupTabs)) ReturnToChoices();
    else if (ClearButton->IsVisible() && HasCollectionFocus(*ClearButton)) ClearSearch();
    return true;
}

void UMythicCollectionBar::LightControls() {
    const auto &Style = FMythicUIStyle::Get();
    const bool bFocused = HasCollectionFocus(*ClearButton);
    const bool bHot = ClearButton->IsVisible() && (bFocused || bPointingAtClear);
    const bool bPressed = ClearButton->IsPressed();
    ResetLabel->SetColorAndOpacity(bFocused || bPressed ? Style.AccentBright : bHot ? Style.Ink : Style.InkLabel);
    UMythicUIManagerSubsystem::Transition(ResetLabel, ClearButton->IsVisible()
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
    if (bShortShelf) return nullptr;
    if (Filter.Words.IsEmpty()) {
        if (HasGroupTabs() && Filter.Group != INDEX_NONE) return GroupTabs;
        return SearchField->Editor;
    }
    if (auto *Command = ClearOnPage.Get()) return Command;
    return ClearButton;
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
    if (!IsBrowsing() || IsSearching()) return false;
    // Dragging the thumb keeps the original choice. Pick a visible row only when navigation resumes.
    auto *List = PageSource.IsBound() ? PageSource.Execute() : Grid.Get();
    if (List && List->IsVisible() && HasCollectionFocus(*List) && List->GetNumItems()
        && !IsInView(*List, List->GetSelectedItem())) {
        const auto Move = FSlateApplication::Get().GetNavigationDirectionFromKey(Event);
        if (Move == EUINavigation::Up || Move == EUINavigation::Down) {
            const auto Window = VisibleChoices(*List);
            const int32 Edge = FMythicCollectionFilter::PageEdge(Window.Offset, List->GetNumItems(), Window.Capacity, Move == EUINavigation::Down ? 1 : -1);
            if (IsInView(*List, List->GetItemAt(Edge))) {
                List->SetUserFocus(GetOwningPlayer());
                List->SetSelectedIndex(Edge);
                List->NavigateToIndex(Edge);
                return true;
            }
        }
    }
    if (Event.GetKey().IsGamepadKey()) return false;
    auto *Local = GetOwningLocalPlayer();
    const auto *Input = Local ? Local->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
    if (!Input) return false;
    const auto MatchesKey = [&](const UInputAction *Action) {
        return Action && Input->QueryKeysMappedToAction(Action).Contains(Event.GetKey());
    };
    if (MatchesKey(FindChoice)) FocusSearch();
    else if (MatchesKey(PreviousPage)) Page(-1);
    else if (MatchesKey(NextPage)) Page(1);
    else if (CanStep() && MatchesKey(PreviousGroup)) StepGroup(-1);
    else if (CanStep() && MatchesKey(NextGroup)) StepGroup(1);
    else return false;
    return true;
}

void UMythicCollectionBar::Page(int32 Direction) {
    if (!IsBrowsing() || IsSearching()) return;
    auto *List = PageSource.IsBound() ? PageSource.Execute() : Grid.Get();
    if (!List || !List->IsVisible()) return;
    const auto Window = VisibleChoices(*List);
    const int32 Offset = Window.Offset;
    const int32 PageSize = Window.Capacity;
    auto *Item = List->GetSelectedItem();
    const int32 Current = List->GetIndexForItem(Item);
    const int32 Origin = IsInView(*List, Item) ? Current
        : FMythicCollectionFilter::PageEdge(Offset, List->GetNumItems(), PageSize, Direction);
    const int32 Next = FMythicCollectionFilter::PageTarget(Origin, List->GetNumItems(), PageSize, Direction);
    if (Next == INDEX_NONE || (Next == Current && Origin == Current)) return;
    const int32 Start = FMath::Clamp(Offset + Direction * PageSize, FMath::Max(0, Next - PageSize + 1), Next);
    // Navigation would scroll twice if the row was just beyond the page.
    if (!List->HasAnyUserFocus()) List->SetUserFocus(GetOwningPlayer());
    List->SetSelectedIndex(Next);
    List->SetScrollOffset(Start);
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Page);
}

void UMythicCollectionBar::ShowCount(int32 Offset, int32 Capacity) {
    const FMythicCollectionPage Page(Offset, Capacity, Results.Num(), Source.Num());
    const float Scale = GetCachedGeometry().GetAccumulatedLayoutTransform().GetScale();
    if (DisplayedPage && *DisplayedPage == Page && CountScale == Scale) return;

    if (CountScale != Scale || !DisplayedPage || DisplayedPage->Matches != Page.Matches || DisplayedPage->Total != Page.Total
        || (DisplayedPage->First == 0) != (Page.First == 0)) {
        // The last page need not have the widest digits. Keep the caret still while dragging.
        CountScale = Scale;
        float Width = 0.f;
        if (Page.First && Scale > 0.f) {
            auto End = Page;
            End.First = End.Last = Page.Matches;
            const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
            const auto &Font = ResultCount->GetFont();
            const auto &Digits = FInternationalization::Get().GetCurrentLocale()->GetDecimalNumberFormattingRules().DigitCharacters;
            TCHAR Widest = Digits[0];
            float Advance = 0.f;
            for (const TCHAR Digit : Digits) {
                const float Size = Measure->Measure(FStringView(&Digit, 1), Font, Scale).X;
                if (Size > Advance) {
                    Advance = Size;
                    Widest = Digit;
                }
            }
            FString Sample = End.Caption().ToString();
            for (TCHAR &Character : Sample) {
                if (Algo::Find(Digits, Character)) Character = Widest;
            }
            Width = FMath::CeilToFloat(Measure->Measure(Sample, Font, Scale).X / Scale);
        }
        ResultCount->SetMinDesiredWidth(Width);
    }
    ResultCount->SetText(Page.Caption());
    DisplayedPage = Page;
}

void UMythicCollectionBar::UpdatePageHints() {
    const auto *List = PageSource.IsBound() ? PageSource.Execute() : Grid.Get();
    const auto Window = List && List->GetCachedGeometry().GetLocalSize().X > 0 ? VisibleChoices(*List) : FChoiceWindow{};
    // The recipe count belongs to the search even when paging through work in progress.
    if (List == Grid.Get() || !DisplayedPage || DisplayedPage->Matches != Results.Num() || DisplayedPage->Total != Source.Num()) {
        ShowCount(Window.Offset, List == Grid.Get() ? Window.Capacity : 0);
    }
    const bool bShow = Window.Capacity > 0 && List->GetNumItems() > Window.Capacity;
    if (bShopShelf && List && List == Grid.Get()) {
        const bool bCompact = Filter.CanHideShelfControls(Source.Num(), Window.Columns, HasGroupTabs(), HasControlsFocus());
        if (bShortShelf != bCompact) {
            bShortShelf = bCompact;
            SetUpNavigation();
            UMythicUIManagerSubsystem::Transition(this, bCompact ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
        }
        const auto Thumb = bShow ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
        if (Grid->GetScrollbarVisibility() != Thumb) Grid->SetScrollbarVisibility(Thumb);
    }
    if (bShowingPages == bShow) return;
    bShowingPages = bShow;
    // Reserve the parent's space so hiding a page key never moves the other controls.
    for (auto *Dock : {PreviousGlyphDock.Get(), NextGlyphDock.Get()}) {
        UMythicUIManagerSubsystem::Transition(Dock, bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
}

#undef LOCTEXT_NAMESPACE
