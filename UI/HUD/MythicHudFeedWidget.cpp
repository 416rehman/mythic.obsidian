// Copyright Stellar Games. All Rights Reserved.

#include "MythicHudFeedWidget.h"

#include "Components/PanelWidget.h"
#include "Components/OverlaySlot.h"
#include "PrimaryGameLayout.h"
#include "UI/Dialogue/MythicSpeakerPage.h"
#include "UI/MythicTags_UI.h"
#include "Widgets/CommonActivatableWidgetContainer.h"
#include "UI/Widgets/MythicGoldAmount.h"
#include "CommonTextBlock.h"
#include "UI/MythicUIStyle.h"
#include "UI/Inventory/MythicAffixRowWidget.h"
#include "UI/Widgets/MythicSignalSample.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Player/MythicPlayerController.h"
#include "TimerManager.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Settings/MythicUserSettings.h"

namespace {
    EMythicHUDMode PickupVisibility() {
        const auto *Settings = UMythicUserSettings::Get();
        return Settings ? Settings->HUDMode(EMythicHUDGroup::Pickups) : EMythicHUDMode::Contextual;
    }
}

void UMythicHudFeedWidget::NativeConstruct() {
    Super::NativeConstruct();

    if (FeedList && LineClass && Entries.Num() < MaxLines) {
        Entries.Reserve(MaxLines);
        for (int32 i = Entries.Num(); i < MaxLines; ++i) {
            FMythicFeedEntry Entry;
            Entry.Row = LinePool.GetOrCreateInstance<UMythicHudFeedLine>(LineClass);
            if (!Entry.Row) break;
            Entry.Row->SetVisibility(ESlateVisibility::Collapsed);
            FeedList->AddChild(Entry.Row);
            Entries.Add(Entry);
        }
    }

    if (!bBound) {
        if (AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer())) {
            PC->OnHudNotice.AddDynamic(this, &UMythicHudFeedWidget::HandleNotice);
            if (auto *Layout = UPrimaryGameLayout::GetPrimaryGameLayout(PC)) {
                Modal = Layout->GetLayerWidget(UI_LAYER_MODAL);
                if (auto *Layer = Modal.Get()) {
                    Layer->OnDisplayedWidgetChanged().AddUObject(this, &ThisClass::ClearReadingArea);
                    ClearReadingArea(Layer->GetActiveWidget());
                }
            }
            if (auto *Settings = UMythicUserSettings::Get()) {
                Settings->OnAccessibilityChanged.AddUObject(this, &ThisClass::ExpireLines);
            }
            bBound = true;
        }
    }
}

void UMythicHudFeedWidget::ClearReadingArea(UCommonActivatableWidget *Page) {
    const auto *Area = Cast<UOverlaySlot>(Slot);
    if (!Area) return;
    const auto Side = Cast<UMythicSpeakerPage>(Page) ? HAlign_Left : HAlign_Right;
    if (Area->GetHorizontalAlignment() == Side) {
        UMythicUIManagerSubsystem::Transition(FeedList, ESlateVisibility::HitTestInvisible);
        return;
    }
    UMythicUIManagerSubsystem::Transition(FeedList, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::MoveReports, Side));
}

void UMythicHudFeedWidget::MoveReports(EHorizontalAlignment Side) {
    if (auto *Area = Cast<UOverlaySlot>(Slot)) Area->SetHorizontalAlignment(Side);
    UMythicUIManagerSubsystem::Transition(FeedList, ESlateVisibility::HitTestInvisible);
}

void UMythicHudFeedWidget::NativeDestruct() {
    if (auto *Layer = Modal.Get()) Layer->OnDisplayedWidgetChanged().RemoveAll(this);
    Modal.Reset();
    UMythicUIManagerSubsystem::CancelTransition(FeedList);
    if (bBound) {
        if (AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer())) {
            PC->OnHudNotice.RemoveDynamic(this, &UMythicHudFeedWidget::HandleNotice);
        }
        if (auto *Settings = UMythicUserSettings::Get()) Settings->OnAccessibilityChanged.RemoveAll(this);
        bBound = false;
        LatestPickup = INDEX_NONE;
    }
    if (const UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(FeedTimer);
    }
    for (auto &Entry : Entries) {
        UMythicUIManagerSubsystem::CancelTransition(Entry.Row);
        Entry.Row->SetVisibility(ESlateVisibility::Collapsed);
        Entry.ExpiresAt = 0.;
        Entry.Notice = {};
    }
    Super::NativeDestruct();
}

void UMythicHudFeedWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    LinePool.ReleaseAllSlateResources();
}

void FMythicFeedEntry::Update(const FMythicHudNotice &Latest, double Now, bool bMerge) {
    const int32 Collected = bMerge && Latest.Kind == EMythicNoticeKind::Loot ? Notice.Count : 0;
    Notice = Latest;
    if (Collected > 0) {
        Notice.Count = int32(FMath::Min<int64>(int64(Collected) + Latest.Count, MAX_int32));
        if (Latest.Gold) Notice.Gold = Notice.Count;
    }
    ExpiresAt = Now + FMythicHudNoticeRules::LifetimeFor(Latest.Kind);
}

void UMythicHudFeedWidget::HandleNotice(const FMythicHudNotice &Notice) {
    if (!FMythicHudNoticeRules::GoesToFeed(Notice.Kind)) {
        return;
    }
    if (Entries.IsEmpty() || !GetWorld()) return;
    const bool bPickup = FMythicFeedEntry::IsPickup(Notice);
    if (bPickup && PickupVisibility() == EMythicHUDMode::Off) return;
    const double Now = GetWorld()->GetTimeSeconds();
    int32 Target = 0;
    bool bMerge = false;
    for (int32 Index = 0; Index < Entries.Num(); ++Index) {
        const auto &Entry = Entries[Index];
        if (Entry.ExpiresAt > Now && FMythicHudNoticeRules::CanMerge(Entry.Notice, Notice)) {
            Target = Index;
            bMerge = true;
            break;
        }
        if (Entry.ExpiresAt < Entries[Target].ExpiresAt) Target = Index;
    }
    if (bPickup) LatestPickup = Target;
    else if (Target == LatestPickup) LatestPickup = INDEX_NONE;
    auto &Line = Entries[Target];
    const bool bReplace = !bMerge || Line.Notice.bTerminal != Notice.bTerminal;
    Line.Update(Notice, Now, bMerge);
    if (bReplace && Line.Row->IsVisible()) {
        UMythicUIManagerSubsystem::Transition(Line.Row, ESlateVisibility::Collapsed,
            FSimpleDelegate::CreateUObject(this, &ThisClass::ShowLine, Target));
    } else {
        ShowLine(Target);
    }
    ExpireLines();
}

void UMythicHudFeedWidget::ShowLine(int32 Index) {
    auto &Entry = Entries[Index];
    if (Entry.ExpiresAt <= 0.) return;
    Entry.Row->Present(Entry.Notice);
    UMythicUIManagerSubsystem::Transition(Entry.Row, ESlateVisibility::HitTestInvisible);
}

void UMythicHudFeedLine::Present(const FMythicHudNotice &Notice) {
    FText Line = Notice.Text;
    const bool bPickup = Notice.Kind == EMythicNoticeKind::Loot;
    if (bPickup && !Notice.bTerminal && !Notice.Gold) {
        Line = FText::Format(NSLOCTEXT("Mythic", "FeedLootQuantity", "+{0} {1}"),
            FText::AsNumber(Notice.Count), Notice.Text);
    }
    const UItemDefinition *Item = Notice.Pickup;
    ItemMark->SetVisibility(Item ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (Item) ItemMark->ShowPickup(*Item);
    const auto Ink = Item ? UMythicItemIdentity::TitleInk(*Item) : Notice.Accent;
    FMythicUIStyle::SetOptionalText(Message, Line, Ink);
    if (Notice.Gold) Coin->SetAmount(Notice.Gold, true,
        bPickup || Notice.Kind == EMythicNoticeKind::Combat || Notice.Kind == EMythicNoticeKind::Receipt);
    else Coin->SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicHudFeedWidget::ExpireLines() {
    UWorld *World = GetWorld();
    if (!World) return;
    const double Now = World->GetTimeSeconds();
    double Next = 0.;
    const auto Mode = PickupVisibility();
    for (int32 Index = 0; Index < Entries.Num(); ++Index) {
        auto &Entry = Entries[Index];
        if (Entry.ExpiresAt <= 0.) continue;
        if (Entry.ShouldRetire(Now, Mode, Index == LatestPickup)) {
            if (Index == LatestPickup) LatestPickup = INDEX_NONE;
            Entry.ExpiresAt = 0.;
            Entry.Notice = {};
            UMythicUIManagerSubsystem::Transition(Entry.Row, ESlateVisibility::Collapsed);
        } else if (Entry.ExpiresAt > Now && (Next == 0. || Entry.ExpiresAt < Next)) {
            Next = Entry.ExpiresAt;
        }
    }
    if (Next <= Now) {
        World->GetTimerManager().ClearTimer(FeedTimer);
    } else {
        World->GetTimerManager().SetTimer(FeedTimer, this, &ThisClass::ExpireLines, float(Next - Now), false);
    }
}
