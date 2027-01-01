// Copyright Stellar Games. All Rights Reserved.

#include "MythicMenuShell.h"
#include "MythicCharacterPageWidget.h"
#include "MythicProficiencyPageWidget.h"
#include "Player/MythicLocalPlayer.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "UI/Widgets/MythicHoldIndicator.h"

#include "GAS/MythicCombatComponent.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "Animation/WidgetAnimation.h"
#include "CommonActivatableWidgetSwitcher.h"
#include "CommonTabListWidgetBase.h"
#include "CommonButtonBase.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "PrimaryGameLayout.h"
#include "Components/TextBlock.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "UI/MythicUIStyle.h"
#include "CommonActionWidget.h"
#include "Input/CommonUIInputTypes.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Mythic/Mythic.h"
#include "HAL/IConsoleManager.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"
#include "GAS/MythicTagComponent.h"

UMythicMenuShell::UMythicMenuShell(const FObjectInitializer &ObjectInitializer)
    : Super(ObjectInitializer) {
    static const ConstructorHelpers::FObjectFinder<UInputMappingContext> TabMapping(
        TEXT("/Game/Mythic/Player/Input/Actions/UI/IMC_UI_Tabs.IMC_UI_Tabs"));
    static const ConstructorHelpers::FObjectFinder<UInputAction> PreviousAction(
        TEXT("/Game/Mythic/Player/Input/Actions/UI/IA_UI_PreviousTab.IA_UI_PreviousTab"));
    static const ConstructorHelpers::FObjectFinder<UInputAction> NextAction(
        TEXT("/Game/Mythic/Player/Input/Actions/UI/IA_UI_NextTab.IA_UI_NextTab"));
    InputMapping = TabMapping.Object;
    PreviousTabInputAction = PreviousAction.Object;
    NextTabInputAction = NextAction.Object;
}

void UMythicMenuShell::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    PagePool.ReleaseAllSlateResources();
}

void UMythicMenuShell::NativeOnInitialized() {
    Super::NativeOnInitialized();


    if (PreviousTabInputAction) {
        PrevTabBinding = RegisterUIActionBinding(
            FBindUIActionArgs(PreviousTabInputAction, false,
                              FSimpleDelegate::CreateWeakLambda(this, [this]() { CyclePage(-1); })));
    }
    if (NextTabInputAction) {
        NextTabBinding = RegisterUIActionBinding(
            FBindUIActionArgs(NextTabInputAction, false,
                              FSimpleDelegate::CreateWeakLambda(this, [this]() { CyclePage(1); })));
    }
}

void UMythicMenuShell::NativeConstruct() {
    Super::NativeConstruct();
    BuildPages();
    RegisterTabs();

    if (Glyph_PrevTab) {
        FMythicActionRim::Attach(*Glyph_PrevTab);
        Glyph_PrevTab->SetInputActionBinding(PrevTabBinding);
    }
    if (Glyph_NextTab) {
        FMythicActionRim::Attach(*Glyph_NextTab);
        Glyph_NextTab->SetInputActionBinding(NextTabBinding);
    }
}

void UMythicMenuShell::BuildPages() {
    if (bPagesBuilt || !ContentSwitcher) {
        return;
    }
    bPagesBuilt = true;
    ContentSwitcher->OnActiveWidgetIndexChanged.AddUObject(this, &ThisClass::ShowPage);

    for (const FMythicMenuPage &Page : Pages) {
        if (Page.PageId.IsNone() || !Page.PageClass) {
            UE_LOG(Myth, Warning, TEXT("MenuShell: page entry with no id or no class; skipped."));
            continue;
        }
        if (PageWidgets.Contains(Page.PageId)) {
            UE_LOG(Myth, Warning, TEXT("MenuShell: duplicate page id '%s'; keeping the first."), *Page.PageId.ToString());
            continue;
        }
        if (!IsPageUnlocked(Page)) {
            continue;
        }

        auto *PageWidget = PagePool.GetOrCreateInstance<UCommonActivatableWidget>(Page.PageClass);
        if (!PageWidget) {
            continue;
        }
        ContentSwitcher->AddChild(PageWidget);
        PageWidgets.Add(Page.PageId, PageWidget);
        OrderedPageIds.Add(Page.PageId);

        PageWidget->OnActivated().AddUObject(this, &ThisClass::FocusPageNextFrame, Page.PageId);
    }
}

TSubclassOf<UCommonButtonBase> UMythicMenuShell::GetTabButtonClass(const FMythicMenuPage &Page) const {
    return Page.TabButtonClass ? Page.TabButtonClass : DefaultTabButtonClass;
}

void UMythicMenuShell::RegisterTabs() {
    if (!TabList) {
        return;
    }

    TabLabels.Reset();

    for (const FMythicMenuPage &Page : Pages) {
        UCommonActivatableWidget *PageWidget = GetPageWidget(Page.PageId);
        if (!PageWidget) {
            continue;
        }

        const auto ButtonClass = GetTabButtonClass(Page);
        if (!ButtonClass) {
            continue;
        }
        if (!TabList->GetTabButtonBaseByID(Page.PageId)) {
            TabList->RegisterTab(Page.PageId, ButtonClass, PageWidget);
        }

        if (UCommonButtonBase *TabButton = TabList->GetTabButtonBaseByID(Page.PageId)) {
            if (UTextBlock *Label = Cast<UTextBlock>(TabButton->GetWidgetFromName(TabLabelWidgetName))) {
                Label->SetText(Page.TabLabel);
                TabLabels.Add(Page.PageId, Label);
            }
            else {
                UE_LOG(Myth, Warning, TEXT("MenuShell: tab button for '%s' has no text widget named '%s'; its label is unset."),
                       *Page.PageId.ToString(), *TabLabelWidgetName.ToString());
            }

            if (UImage *Emblem = Cast<UImage>(TabButton->GetWidgetFromName(TabIconWidgetName))) {
                if (!Page.TabIcon.IsNull()) {
                    Emblem->SetBrushFromSoftTexture(Page.TabIcon, false);
                    Emblem->SetVisibility(ESlateVisibility::HitTestInvisible);
                }
                else {
                    Emblem->SetVisibility(ESlateVisibility::Collapsed);
                }
            }
        }
    }

    TabList->OnTabSelected.AddUniqueDynamic(this, &UMythicMenuShell::HandleTabSelected);
}

static TAutoConsoleVariable<bool> CVarMythicShowUIKitPage(
    TEXT("Mythic.UI.ShowKit"), false,
    TEXT("Show the 'UI Kit' gym page as a tab in the menu shell. Off by default; dev only."));

bool UMythicMenuShell::IsPageUnlocked(const FMythicMenuPage &Page) const {
    if (Page.PageId == FName(TEXT("UIKit")) && !CVarMythicShowUIKitPage.GetValueOnGameThread()) {
        return false;
    }
    if (!Page.RequiredUnlockTag.IsValid()) {
        return true;
    }
    const APlayerController *PC = GetOwningPlayer();
    if (!PC) {
        return false;
    }
    UMythicCombatComponent *ASC = nullptr;
    if (APlayerState *PS = PC->PlayerState) {
        ASC = UMythicCombatComponent::Find(PS);
    }
    return UMythicTagComponent::Has(ASC, Page.RequiredUnlockTag);
}

UWidget *UMythicMenuShell::NativeGetDesiredFocusTarget() const {
    auto *Page = GetPageWidget(ActivePageId);
    if (!Page) return Super::NativeGetDesiredFocusTarget();
    if (auto *Target = Page->GetDesiredFocusTarget()) return Target;
    if (auto *Button = FMythicUIStyle::FindFirstFocusable(Page)) return Button;
    // An empty journal still owns navigation.
    return Page;
}

void UMythicMenuShell::FocusPageNextFrame(FName PageId) {
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this, PageId] {
        if (!IsActivated() || PageId != ActivePageId) return;
        auto *Page = GetPageWidget(PageId);
        if (!Page || !Page->IsActivated() || Page->HasUserFocusedDescendants(GetOwningPlayer())) return;
        if (auto *Control = GetDesiredFocusTarget()) Control->SetUserFocus(GetOwningPlayer());
    }));
}

void UMythicMenuShell::NativeOnActivated() {
    // Super activates the switcher. Choose its page first so the previous page cannot reclaim input.
    if (ContentSwitcher) {
        ContentSwitcher->SetDisableTransitionAnimation(true);
        OpenPage(ActivePageId);
        ContentSwitcher->SetDisableTransitionAnimation(false);
    }
    Super::NativeOnActivated();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);
    ConfigureMenuDismissAction();
    if (IntroAnim) {
        PlayAnimation(IntroAnim);
    }
}

void UMythicMenuShell::NativeOnDeactivated() {
    FinishTurn();
    if (auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) Local->ReleaseMenuView(*this);
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Close);
    Super::NativeOnDeactivated();
}

bool UMythicMenuShell::NativeOnHandleBackAction() {
    // Pages live inside our switcher rather than on their own CommonUI layer. They may dismiss a local modal, but
    // the ordinary browsing Back action belongs to this shell so the whole pushed screen leaves as one unit.
    if (UMythicActivatableWidget *ActivePage = Cast<UMythicActivatableWidget>(GetPageWidget(ActivePageId))) {
        if (ActivePage->TryHandleNestedBackAction()) {
            return true;
        }
    }
    return Super::NativeOnHandleBackAction();
}

UCommonActivatableWidget *UMythicMenuShell::GetPageWidget(FName PageId) const {
    const TObjectPtr<UCommonActivatableWidget> *Found = PageWidgets.Find(PageId);
    return Found ? *Found : nullptr;
}

void UMythicMenuShell::OpenPage(FName PageId) {
    if (!ContentSwitcher) {
        return;
    }

    if (PageId.IsNone()) PageId = DefaultPageId;
    UCommonActivatableWidget *Target = GetPageWidget(PageId);
    if (!Target) {
        // Falling back silently is how a hotkey wired to a page that does not exist reads as a working key that
        // happens to open the wrong screen, which is far harder to notice than a key that says it missed.
        UE_LOG(Myth, Warning, TEXT("MenuShell: no page '%s'; opening the first tab instead."), *PageId.ToString());
        for (const FMythicMenuPage &Page : Pages) {
            if (UCommonActivatableWidget *Fallback = GetPageWidget(Page.PageId)) {
                Target = Fallback;
                PageId = Page.PageId;
                break;
            }
        }
    }
    if (!Target) {
        return;
    }

    if (!ActivePageId.IsNone() && ActivePageId != PageId && IsActivated()) {
        UMythicInterfaceAudioSubsystem::Respond(this, Target->IsA<UMythicProficiencyPageWidget>()
            ? EMythicInterfaceSound::Leaf : EMythicInterfaceSound::Page);
    }
    ActivePageId = PageId;
    // CommonUI has separate outgoing and incoming fades. An empty table between them reads as a flash.
    if (IsActivated() && Target->IsA<UMythicCharacterPageWidget>()) {
        UMythicUIManagerSubsystem::Transition(Table, ESlateVisibility::Collapsed);
    }
    const bool bAlreadyHere = ContentSwitcher->GetActiveWidget() == Target;
    ContentSwitcher->SetActiveWidget(Target);
    if (bAlreadyHere && !ContentSwitcher->IsTransitionPlaying()) ShowPage(Target, ContentSwitcher->GetActiveWidgetIndex());

    if (IsActivated() && Target->IsActivated()) {
        FocusPageNextFrame(PageId);
    }

    if (TabList) {
        TabList->SelectTabByID(PageId);
    }
    ApplyTabSelectionVisuals();

    OnPageChanged(PageId);
}

void UMythicMenuShell::ReleaseWhenHidden(UWidget &Page, FSimpleDelegate Release) {
    // CommonUI stops input at the start of the fade but keeps painting the old page.
    auto *Switcher = Cast<UCommonActivatableWidgetSwitcher>(Page.GetParent());
    auto *Shell = Switcher ? Switcher->GetTypedOuter<UMythicMenuShell>() : nullptr;
    if (Shell && Switcher->IsCurrentlySwitching() && Shell->IsActivated()) {
        Shell->ReleasePage = MoveTemp(Release);
        UMythicUIManagerSubsystem::Transition(Shell->PageActions.Get(), ESlateVisibility::Collapsed);
    } else {
        Release.ExecuteIfBound();
    }
}

void UMythicMenuShell::FinishTurn() {
    if (auto *Dock = PageActions.Get()) {
        UMythicUIManagerSubsystem::CancelTransition(Dock);
        if (auto *Source = ActionSpace.Get()) Source->SetContent(Dock->GetContent());
        Dock->SetRenderOpacity(1.f);
        Dock->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    }
    ActionSpace.Reset();
    PageActions.Reset();
    FSimpleDelegate Release = MoveTemp(ReleasePage);
    Release.ExecuteIfBound();
}

void UMythicMenuShell::ShowPage(UWidget *Target, int32) {
    FinishTurn();
    if (!IsActivated() || !Target) return;
    auto *Page = CastChecked<UUserWidget>(Target);
    auto *Source = Cast<USizeBox>(Page->GetWidgetFromName(PageActionSource));
    auto *Layout = Source && Source->GetContent() ? UPrimaryGameLayout::GetPrimaryGameLayout(GetOwningLocalPlayer()) : nullptr;
    if (auto *Dock = Layout ? Cast<USizeBox>(Layout->GetWidgetFromName(PageActionSlot)) : nullptr) {
        ActionSpace = Source;
        PageActions = Dock;
        Dock->SetContent(Source->GetContent());
        Dock->SetRenderOpacity(0.f);
        UMythicUIManagerSubsystem::Transition(Dock, ESlateVisibility::SelfHitTestInvisible);
    }
    // Keeping the gear view under the table prevents a camera jump on a quick return.
    auto *Gear = Cast<UMythicCharacterPageWidget>(Target);
    UMythicUIManagerSubsystem::Transition(Table, Gear ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    if (Gear) {
        if (auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) {
            Local->FrameCharacter(*this);
            Local->AlignMenuView(*this, Gear->PreparePortrait(), Target, PageActions.Get());
        }
    }
}

FName UMythicMenuShell::GetFirstPageId() const {
    return OrderedPageIds.Num() > 0 ? OrderedPageIds[0] : NAME_None;
}

TSubclassOf<UCommonActivatableWidget> UMythicMenuShell::GetRegisteredPageClass(FName PageId) const {
    const FMythicMenuPage *Found = Pages.FindByPredicate(
        [PageId](const FMythicMenuPage &Page) { return Page.PageId == PageId; });
    return Found ? Found->PageClass : nullptr;
}

void UMythicMenuShell::CyclePage(int32 Delta) {
    const int32 Count = OrderedPageIds.Num();
    if (Count <= 1 || Delta == 0) {
        return;
    }
    int32 Current = OrderedPageIds.IndexOfByKey(ActivePageId);
    if (Current == INDEX_NONE) {
        Current = 0;
    }
    const int32 Next = ((Current + Delta) % Count + Count) % Count;
    OpenPage(OrderedPageIds[Next]);
}

void UMythicMenuShell::ApplyTabSelectionVisuals() {
    for (const TPair<FName, TObjectPtr<UTextBlock>> &Pair : TabLabels) {
        const auto &Ink = Pair.Key == ActivePageId ? SelectedTabColor : UnselectedTabColor;
        Pair.Value->SetColorAndOpacity(FSlateColor(Ink));
        if (auto *Button = TabList->GetTabButtonBaseByID(Pair.Key)) {
            if (auto *Icon = Cast<UImage>(Button->GetWidgetFromName(TabIconWidgetName))) Icon->SetColorAndOpacity(Ink);
        }
    }
}

void UMythicMenuShell::HandleTabSelected(FName TabId) {
    if (IsActivated() && TabId != ActivePageId) {
        OpenPage(TabId);
    }
}
