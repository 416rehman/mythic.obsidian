// Copyright Stellar Games. All Rights Reserved.

#include "MythicMenuShell.h"
#include "MythicCharacterPageWidget.h"
#include "Player/MythicLocalPlayer.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "UI/Widgets/MythicHoldIndicator.h"

#include "GAS/MythicCombatComponent.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "Animation/WidgetAnimation.h"
#include "CommonActivatableWidgetSwitcher.h"
#include "CommonTabListWidgetBase.h"
#include "CommonButtonBase.h"
#include "CommonTextBlock.h"
#include "Components/Image.h"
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

static void MenuShell_FocusPage(UMythicMenuShell *Shell, UCommonActivatableWidget *Page) {
    if (!Shell || !Page || !Shell->IsActivated() || Shell->GetPageWidget(Shell->GetActivePageId()) != Page) {
        return;
    }
    if (Page->HasUserFocusedDescendants(Shell->GetOwningPlayer())) return;
    UWidget *Preferred = Page->GetDesiredFocusTarget();
    if (!Preferred) Preferred = FMythicUIStyle::FindFirstFocusable(Page);
    if (Preferred) {
        Preferred->SetUserFocus(Shell->GetOwningPlayer());
    }
    else {
        Shell->RequestRefreshFocus();
    }
}

static void MenuShell_FocusPageNextTick(UMythicMenuShell *Shell, UCommonActivatableWidget *Page) {
    if (!Shell || !Page) {
        return;
    }
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(Shell,
        [Shell, Target = TWeakObjectPtr<UCommonActivatableWidget>(Page)]() {
            MenuShell_FocusPage(Shell, Target.Get());
        }));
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

        UCommonActivatableWidget *PageWidget = CreateWidget<UCommonActivatableWidget>(GetOwningPlayer(), Page.PageClass);
        if (!PageWidget) {
            continue;
        }
        ContentSwitcher->AddChild(PageWidget);
        PageWidgets.Add(Page.PageId, PageWidget);
        OrderedPageIds.Add(Page.PageId);

        TWeakObjectPtr<UMythicMenuShell> WeakThis(this);
        TWeakObjectPtr<UCommonActivatableWidget> WeakPage(PageWidget);
        PageWidget->OnActivated().AddWeakLambda(this, [WeakThis, WeakPage]() {
            MenuShell_FocusPageNextTick(WeakThis.Get(), WeakPage.Get());
        });
    }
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

        const TSubclassOf<UCommonButtonBase> ButtonClass = Page.TabButtonClass ? Page.TabButtonClass : DefaultTabButtonClass;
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
                if (UTexture2D *Icon = Page.TabIcon.LoadSynchronous()) {
                    Emblem->SetBrushFromTexture(Icon, false);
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

void UMythicMenuShell::NativeOnAddedToFocusPath(const FFocusEvent &Event) {
    Super::NativeOnAddedToFocusPath(Event);
    UMythicUIManagerSubsystem::Transition(TabStripRow, ESlateVisibility::SelfHitTestInvisible);
}

void UMythicMenuShell::NativeOnRemovedFromFocusPath(const FFocusEvent &Event) {
    Super::NativeOnRemovedFromFocusPath(Event);
    if (IsActivated()) UMythicUIManagerSubsystem::Transition(TabStripRow, ESlateVisibility::Collapsed);
}

void UMythicMenuShell::NativeOnActivated() {
    Super::NativeOnActivated();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);
    ConfigureMenuDismissAction();
    OpenPage(ActivePageId.IsNone() ? DefaultPageId : ActivePageId);
    if (IntroAnim) {
        PlayAnimation(IntroAnim);
    }
}

void UMythicMenuShell::NativeOnDeactivated() {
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
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Page);
    }
    // Leaving Gear for a sibling tab keeps the shell visible while the camera returns to play.
    if (auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer()); Local && IsActivated()) {
        if (Target->IsA<UMythicCharacterPageWidget>()) Local->FrameCharacter(*this);
        else Local->ReleaseMenuView(*this, true);
    }
    ActivePageId = PageId;
    ContentSwitcher->SetActiveWidget(Target);

    if (IsActivated() && Target->IsActivated()) {
        MenuShell_FocusPageNextTick(this, Target);
    }

    if (TabList) {
        TabList->SelectTabByID(PageId);
    }
    ApplyTabSelectionVisuals();

    if (Txt_ScreenTitle) {
        const FMythicMenuPage *Def = Pages.FindByPredicate([PageId](const FMythicMenuPage &P) { return P.PageId == PageId; });
        Txt_ScreenTitle->SetText(Def ? FText::FromString(Def->TabLabel.ToString().ToUpper()) : FText::GetEmpty());
    }

    OnPageChanged(PageId);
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
        if (UTextBlock *Label = Pair.Value) {
            Label->SetColorAndOpacity(FSlateColor(Pair.Key == ActivePageId ? SelectedTabColor : UnselectedTabColor));
        }
    }
}

void UMythicMenuShell::HandleTabSelected(FName TabId) {
    if (TabId != ActivePageId) {
        OpenPage(TabId);
    }
}
