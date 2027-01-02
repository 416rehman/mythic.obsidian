// Copyright Stellar Games. All Rights Reserved.

#include "UI/Inventory/MythicItemDetailsWidget.h"
#include "CommonTextBlock.h"
#include "Components/GridPanel.h"
#include "Components/GridSlot.h"
#include "Components/ScaleBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/UserInterfaceSettings.h"
#include "UnrealClient.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ViewModels/ItemTooltipVM.h"
#include "UI/Inventory/MythicAffixRowWidget.h"
#include "UI/Inventory/MythicItemComparisonPresentation.h"
#include "UI/Inventory/MythicSocketRowWidget.h"
#include "UI/Settings/MythicUserSettings.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/OverlaySlot.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

#define LOCTEXT_NAMESPACE "MythicItemDetails"

void UMythicItemDetailsWidget::NativeConstruct() {
    Super::NativeConstruct();
    FViewport::ViewportResizedEvent.AddUObject(this, &ThisClass::OnViewportResized);
    if (auto *Settings = UMythicUserSettings::Get()) {
        Settings->OnInterfaceChanged.AddUObject(this, &ThisClass::RefreshReadingPreferences);
    }
    if (SocketRow) SocketRow->OnLastSocketFilled.BindWeakLambda(this, [this] {
        OnLastSocketFilled.ExecuteIfBound();
    });
    UpdateComparisonContextPresentation();
}

void UMythicItemDetailsWidget::PresentItemStatSections(
    UMythicItemInstance *CandidateItem,
    const FMythicItemDetailsComparisonContext &ComparisonContext) {
    CancelPendingAffixRefresh();
    const uint32 RequestSerial = AffixRefreshSerial;
    ClearAffixPanels();
    if (RequestSerial != AffixRefreshSerial) {
        return;
    }

    const bool bNewSelection = CandidateItem != RequestedCandidateItem.Get()
        || ComparisonContext.FittingHost != RequestedHost
        || ComparisonContext.TargetSlotIndex != RequestedTargetSlotIndex;
    if (bNewSelection && DetailsScrollBox) DetailsScrollBox->ScrollToStart();
    RequestedCandidateItem = CandidateItem;
    RequestedHost = ComparisonContext.FittingHost;
    RequestedCandidateGuid = CandidateItem
        ? CandidateItem->GetItemInstanceGuid()
        : FGuid();
    RequestedTargetLabel = ComparisonContext.TargetLabel;
    RequestedTargetSlotIndex = ComparisonContext.TargetSlotIndex;
    bRequestedTargetEmpty = ComparisonContext.bTargetEmpty;
    bRequestedCanCycleTarget = ComparisonContext.bCanCycleTarget;
    bRequestedComparisonActive = false;
    RequestedBaselineItem.Reset();
    RequestedBaselineGuid.Invalidate();

    UMythicItemInstance *BaselineItem = ComparisonContext.BaselineItem.Get();
    const bool bValidOccupiedComparison = CandidateItem
        && RequestedCandidateGuid.IsValid()
        && ComparisonContext.bComparisonActive
        && !ComparisonContext.bTargetEmpty
        && ComparisonContext.TargetSlotIndex != INDEX_NONE
        && !ComparisonContext.TargetLabel.IsEmpty()
        && BaselineItem
        && BaselineItem != CandidateItem
        && ComparisonContext.ExpectedBaselineGuid.IsValid()
        && BaselineItem->GetItemInstanceGuid() == ComparisonContext.ExpectedBaselineGuid
        && BaselineItem->GetItemInstanceGuid() != RequestedCandidateGuid;
    if (bValidOccupiedComparison) {
        bRequestedComparisonActive = true;
        RequestedBaselineItem = BaselineItem;
        RequestedBaselineGuid = ComparisonContext.ExpectedBaselineGuid;
    }
    UpdateComparisonContextPresentation();
    if (RequestSerial != AffixRefreshSerial) {
        return;
    }

    if (bNewSelection && CandidateItem && Reveal) {
        const auto *Settings = UMythicUserSettings::Get();
        if (!Settings || !Settings->GetReducedInterfaceMotion()) PlayAnimation(Reveal);
    }
    if (!CandidateItem) {
        UnbindItemizationRegistry();
        SetAffixSectionState(
            EMythicAffixSectionState::Empty,
            NSLOCTEXT("MythicItemDetails", "NoItemStats", "No item stats"));
        return;
    }
    if (!RequestedCandidateGuid.IsValid()) {
        UnbindItemizationRegistry();
        SetAffixSectionState(
            EMythicAffixSectionState::Error,
            NSLOCTEXT("MythicItemDetails", "MissingItemIdentity",
                      "Item identity is unavailable"));
        return;
    }

    UGameInstance *GameInstance = GetGameInstance();
    UMythicItemizationDataRegistrySubsystem *Registry = GameInstance
        ? GameInstance->GetSubsystem<UMythicItemizationDataRegistrySubsystem>()
        : nullptr;
    if (!Registry) {
        UnbindItemizationRegistry();
        SetAffixSectionState(
            EMythicAffixSectionState::Error,
            NSLOCTEXT("MythicItemDetails", "MissingItemStatRegistry",
                      "Item stat data is unavailable"));
        return;
    }

    BindItemizationRegistry(Registry);
    BeginSemanticReadyPresentation();
}

void UMythicItemDetailsWidget::ClearPresentedItem() {
    CancelPendingAffixRefresh();
    const uint32 RequestSerial = AffixRefreshSerial;
    UnbindItemizationRegistry();
    RequestedCandidateItem.Reset();
    RequestedHost.Reset();
    RequestedBaselineItem.Reset();
    RequestedCandidateGuid.Invalidate();
    RequestedBaselineGuid.Invalidate();
    RequestedTargetLabel = FText::GetEmpty();
    RequestedTargetSlotIndex = INDEX_NONE;
    bRequestedComparisonActive = false;
    bRequestedTargetEmpty = true;
    bRequestedCanCycleTarget = false;
    ClearAffixPanels();
    if (RequestSerial != AffixRefreshSerial) {
        return;
    }
    UpdateComparisonContextPresentation();
    if (RequestSerial != AffixRefreshSerial) {
        return;
    }
    SetAffixSectionState(
        EMythicAffixSectionState::Empty,
        NSLOCTEXT("MythicItemDetails", "NoPresentedItem", "No item stats"));
}

void UMythicItemDetailsWidget::ChooseSocket() {
    if (SocketRow) SocketRow->ConfirmFocused();
}

UMythicBoundActionButton *UMythicItemDetailsWidget::GetSocketButton() const {
    return SocketRow ? SocketRow->GetSocketButton() : nullptr;
}

void UMythicItemDetailsWidget::StartSocketSelection() {
    if (SocketRow) SocketRow->StartSelection();
}

UWidget *UMythicItemDetailsWidget::FirstSocket() const {
    return SocketRow ? SocketRow->FirstAction() : nullptr;
}

bool UMythicItemDetailsWidget::ScrollDetailsBy(const float SlateUnits) {
    if (!DetailsScrollBox || !FMath::IsFinite(SlateUnits)
        || FMath::IsNearlyZero(SlateUnits)) {
        return false;
    }
    if (!IsVisible()) return false;
    const float End = DetailsScrollBox->GetScrollOffsetOfEnd();
    if (End <= 0.0f) return false;
    DetailsScrollBox->SetScrollOffset(FMath::Clamp(DetailsScrollBox->GetScrollOffset() + SlateUnits, 0.0f, End));
    return true;
}

void UMythicItemDetailsWidget::RefreshAffixSection(UMythicItemInstance *Item) {
    PresentItemStatSections(Item, FMythicItemDetailsComparisonContext());
}

void UMythicItemDetailsWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    ReadingPool.ReleaseAllSlateResources();
}

void UMythicItemDetailsWidget::NativeDestruct() {
    FViewport::ViewportResizedEvent.RemoveAll(this);
    if (auto *Settings = UMythicUserSettings::Get()) Settings->OnInterfaceChanged.RemoveAll(this);
    CancelPendingAffixRefresh();
    UnbindItemizationRegistry();
    RequestedCandidateItem.Reset();
    RequestedHost.Reset();
    RequestedBaselineItem.Reset();
    RequestedCandidateGuid.Invalidate();
    RequestedBaselineGuid.Invalidate();
    RequestedTargetLabel = FText::GetEmpty();
    RequestedTargetSlotIndex = INDEX_NONE;
    bRequestedComparisonActive = false;
    bRequestedTargetEmpty = true;
    bRequestedCanCycleTarget = false;
    ClearAffixPanels();
    AffixSectionState = EMythicAffixSectionState::Empty;
    if (SocketRow) SocketRow->OnLastSocketFilled.Unbind();
    Super::NativeDestruct();
}

void UMythicItemDetailsWidget::BindItemizationRegistry(
    UMythicItemizationDataRegistrySubsystem *Registry) {
    if (BoundItemizationRegistry.Get() == Registry && SemanticDataChangedHandle.IsValid()) {
        return;
    }

    UnbindItemizationRegistry();
    if (!Registry) {
        return;
    }

    BoundItemizationRegistry = Registry;
    SemanticDataChangedHandle = Registry->OnSemanticDataChanged().AddUObject(
        this, &ThisClass::HandleSemanticDataChanged);
}

void UMythicItemDetailsWidget::UnbindItemizationRegistry() {
    if (UMythicItemizationDataRegistrySubsystem *Registry = BoundItemizationRegistry.Get();
        Registry && SemanticDataChangedHandle.IsValid()) {
        Registry->OnSemanticDataChanged().Remove(SemanticDataChangedHandle);
    }
    SemanticDataChangedHandle.Reset();
    BoundItemizationRegistry.Reset();
}

bool UMythicItemDetailsWidget::ContainsPointer(const FVector2D &ScreenPoint) const {
    return IsVisible() && FitPlate && FitPlate->GetCachedGeometry().IsUnderLocation(ScreenPoint);
}

bool UMythicItemDetailsWidget::OnSocketPath(const FGeometry &From, const FVector2D &Point) const {
    if (!IsVisible() || !FitPlate || !FirstSocket()) return false;
    // Players can cross other cells on their way from a stack to the near edge of its card.
    const FSlateRect Cell = From.GetLayoutBoundingRect();
    const FSlateRect Card = FitPlate->GetCachedGeometry().GetLayoutBoundingRect();
    if (Point.X <= Cell.Right || Point.X >= Card.Left) return false;
    const double Fraction = (Point.X - Cell.Left) / (Card.Left - Cell.Left);
    return Point.Y >= FMath::Lerp(Cell.Top, FMath::Min(Cell.Top, Card.Top), Fraction)
        && Point.Y <= FMath::Lerp(Cell.Bottom, FMath::Max(Cell.Bottom, Card.Bottom), Fraction);
}

float UMythicItemDetailsWidget::MeasureColumn() const {
    if (!TooltipLimit || (!bRequestedComparisonActive && !RequestedHost.IsValid())) return ColumnWidth;
    const auto *Player = GetOwningLocalPlayer();
    const auto *Client = Player ? Player->ViewportClient.Get() : nullptr;
    if (!Client || !Client->Viewport) return ColumnWidth;
    const auto Size = Client->Viewport->GetSizeXY();
    const double Width = Size.X * Player->Size.X;
    const double Height = Size.Y * Player->Size.Y;
    if (Width <= 0. || Height <= 0.) return ColumnWidth;
    const float Scale = GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(Size);
    if (Scale <= 0.f) return ColumnWidth;

    // Split the reading side between the two cards before allowing the text to shrink.
    const double Side = Width * FMythicUIStyle::ReadingFraction(Width / Height, FMythicUIStyle::SafeFraction()) * .5 / Scale;
    const float PerItem = FMath::FloorToFloat(Side * .5);
    const auto NeedsRoom = [](const UMythicItemInstance *Item) {
        const auto *Sockets = Item ? Item->GetFragment<USocketsFragment>() : nullptr;
        return Sockets && (Sockets->GetSocketCount() > 1 || Sockets->GetFilledSocketCount() > 0);
    };
    const auto *Host = RequestedHost.Get();
    const bool bInlaid = NeedsRoom(Host ? Host : RequestedCandidateItem.Get()) || NeedsRoom(RequestedBaselineItem.Get());
    const float Minimum = bInlaid ? InlaidColumnWidth : TooltipLimit->GetMinDesiredWidth();
    return FMath::Clamp(PerItem, Minimum, ColumnWidth);
}

void UMythicItemDetailsWidget::OnViewportResized(FViewport *Viewport, uint32) {
    const auto *Player = GetOwningLocalPlayer();
    if (Player && Player->ViewportClient && Player->ViewportClient->Viewport == Viewport
        && ReadingWidth != MeasureColumn()) RefreshReadingPreferences();
}

void UMythicItemDetailsWidget::RefreshReadingPreferences() {
    if (auto *Item = RequestedCandidateItem.Get()) {
        PresentItemStatSections(Item, MakeCurrentComparisonContext());
    }
}

void UMythicItemDetailsWidget::HandleSemanticDataChanged(const uint64 SemanticRevision) {
    (void)SemanticRevision;
    CancelPendingAffixRefresh();
    const uint32 RequestSerial = AffixRefreshSerial;
    ClearAffixPanels();
    if (RequestSerial != AffixRefreshSerial) {
        return;
    }

    if (!RequestedCandidateItem.IsValid()) {
        SetAffixSectionState(
            EMythicAffixSectionState::Empty,
            NSLOCTEXT("MythicItemDetails", "NoItemAfterSemanticRefresh", "No item stats"));
        return;
    }
    BeginSemanticReadyPresentation();
}

void UMythicItemDetailsWidget::BeginSemanticReadyPresentation() {
    UMythicItemInstance *CandidateItem = RequestedCandidateItem.Get();
    UMythicItemInstance *BaselineItem = bRequestedComparisonActive
        ? RequestedBaselineItem.Get()
        : nullptr;
    if (bRequestedComparisonActive
        && (!BaselineItem
            || !RequestedBaselineGuid.IsValid()
            || BaselineItem->GetItemInstanceGuid() != RequestedBaselineGuid
            || BaselineItem->GetItemInstanceGuid() == RequestedCandidateGuid)) {
        bRequestedComparisonActive = false;
        RequestedBaselineItem.Reset();
        RequestedBaselineGuid.Invalidate();
        BaselineItem = nullptr;
        UpdateComparisonContextPresentation();
    }
    UMythicItemizationDataRegistrySubsystem *Registry = BoundItemizationRegistry.Get();
    const uint32 RequestSerial = AffixRefreshSerial;
    if (!CandidateItem || !Registry
        || !IsPresentationRequestCurrent(CandidateItem, BaselineItem, RequestSerial)) {
        return;
    }

    if (Registry->IsCoreSemanticReady()) {
        const uint64 SemanticRevision = Registry->GetSemanticDataRevision();
        RebuildItemStatSections(
            CandidateItem, BaselineItem, Registry, RequestSerial, SemanticRevision);
        return;
    }

    SetAffixSectionState(
        EMythicAffixSectionState::Loading,
        NSLOCTEXT("MythicItemDetails", "LoadingItemStats", "Loading item stats..."));

    const TWeakObjectPtr<UMythicItemDetailsWidget> WeakThis(this);
    const TWeakObjectPtr<UMythicItemInstance> WeakCandidate(CandidateItem);
    const TWeakObjectPtr<UMythicItemInstance> WeakBaseline(BaselineItem);
    Registry->RequestCoreSemanticDataAsync(FOnMythicItemizationDataReady::CreateLambda(
        [WeakThis, WeakCandidate, WeakBaseline, RequestSerial](const bool bReady) {
            UMythicItemDetailsWidget *Self = WeakThis.Get();
            UMythicItemInstance *Candidate = WeakCandidate.Get();
            UMythicItemInstance *Baseline = WeakBaseline.Get();
            if (!Self || RequestSerial != Self->AffixRefreshSerial) {
                return;
            }
            if (!Candidate) {
                Self->ClearPresentedItem();
                return;
            }
            if (Self->RequestedCandidateItem.Get() != Candidate
                || !Self->RequestedCandidateGuid.IsValid()
                || Candidate->GetItemInstanceGuid() != Self->RequestedCandidateGuid) {
                return;
            }

            if (Self->bRequestedComparisonActive
                && (!Baseline
                    || !Self->RequestedBaselineGuid.IsValid()
                    || Baseline->GetItemInstanceGuid() != Self->RequestedBaselineGuid
                    || Baseline->GetItemInstanceGuid() == Self->RequestedCandidateGuid)) {
                Self->bRequestedComparisonActive = false;
                Self->RequestedBaselineItem.Reset();
                Self->RequestedBaselineGuid.Invalidate();
                Baseline = nullptr;
                Self->UpdateComparisonContextPresentation();
            }
            if (!Self->IsPresentationRequestCurrent(
                    Candidate, Baseline, RequestSerial)) {
                return;
            }

            UMythicItemizationDataRegistrySubsystem *ReadyRegistry =
                Self->BoundItemizationRegistry.Get();
            if (!bReady || !ReadyRegistry || !ReadyRegistry->IsCoreSemanticReady()) {
                Self->SetAffixSectionState(
                    EMythicAffixSectionState::Error,
                    NSLOCTEXT("MythicItemDetails", "ItemStatReadinessFailed",
                              "Item stat data failed to load"));
                return;
            }

            const uint64 SemanticRevision = ReadyRegistry->GetSemanticDataRevision();
            Self->RebuildItemStatSections(
                Candidate, Baseline, ReadyRegistry, RequestSerial, SemanticRevision);
        }));
}

bool UMythicItemDetailsWidget::IsPresentationRequestCurrent(
    const UMythicItemInstance *CandidateItem,
    const UMythicItemInstance *BaselineItem,
    const uint32 RequestSerial) const {
    if (RequestSerial != AffixRefreshSerial
        || !CandidateItem
        || RequestedCandidateItem.Get() != CandidateItem
        || !RequestedCandidateGuid.IsValid()
        || CandidateItem->GetItemInstanceGuid() != RequestedCandidateGuid) {
        return false;
    }
    if (!bRequestedComparisonActive) {
        return BaselineItem == nullptr;
    }
    return BaselineItem
        && RequestedBaselineItem.Get() == BaselineItem
        && RequestedBaselineGuid.IsValid()
        && BaselineItem->GetItemInstanceGuid() == RequestedBaselineGuid
        && BaselineItem->GetItemInstanceGuid() != RequestedCandidateGuid;
}

FMythicItemDetailsComparisonContext
UMythicItemDetailsWidget::MakeCurrentComparisonContext() const {
    FMythicItemDetailsComparisonContext Context;
    Context.FittingHost = RequestedHost;
    Context.bComparisonActive = bRequestedComparisonActive;
    Context.TargetLabel = RequestedTargetLabel;
    Context.bTargetEmpty = bRequestedTargetEmpty;
    Context.BaselineItem = bRequestedComparisonActive
        ? RequestedBaselineItem.Get()
        : nullptr;
    Context.ExpectedBaselineGuid = bRequestedComparisonActive
        ? RequestedBaselineGuid
        : FGuid();
    Context.TargetSlotIndex = RequestedTargetSlotIndex;
    Context.bCanCycleTarget = bRequestedCanCycleTarget;
    return Context;
}

void UMythicItemDetailsWidget::UpdateComparisonContextPresentation() {
    const auto Context = MakeCurrentComparisonContext();
    auto *Candidate = RequestedCandidateItem.Get();
    const bool bWorn = Candidate && Candidate->IsEquipped();
    const auto Location = InspectionSource.IsSet() ? InspectionSource.GetValue()
        : bWorn ? LOCTEXT("Worn", "Equipped") : FText();
    const auto WornLabel = Context.bCanCycleTarget && !Context.TargetLabel.IsEmpty()
        ? FText::Format(LOCTEXT("Position", "Equipped · {0}"), Context.TargetLabel) : LOCTEXT("Worn", "Equipped");

    ReadingWidth = MeasureColumn();
    const float Width = ReadingWidth * (Context.bComparisonActive ? 2.f : 1.f);
    if (TooltipLimit) TooltipLimit->SetWidthOverride(Width);
    if (FitPlate) {
        FitPlate->SetWidthOverride(Width);
        if (auto *Scale = Cast<UScaleBoxSlot>(FitPlate->Slot)) {
            Scale->SetHorizontalAlignment(InspectionSource.IsSet() ? HAlign_Right : HAlign_Left);
        }
    }
    if (SelectedIdentity) SelectedIdentity->Present(Candidate, Location, Context.bComparisonActive);
    if (EquippedIdentity) EquippedIdentity->Present(Context.BaselineItem, WornLabel);
    const auto CompanionVisibility = Context.bComparisonActive ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
    if (EquippedColumn) EquippedColumn->SetVisibility(CompanionVisibility);
    if (WornEffects) WornEffects->SetVisibility(CompanionVisibility);
    EquippedConditionCell->SetVisibility(CompanionVisibility);
    auto *Worn = Context.BaselineItem.Get();
    if (!SocketRow || !WornSocketRow || !SelectedCondition || !EquippedCondition) return;
    SocketRow->Present(Candidate, !InspectionSource.IsSet());
    WornSocketRow->Present(Worn, false);
    // An unpriced item at a counter has no offer. Never substitute the handbook value.
    SelectedCondition->Present(Candidate, InspectionSource.IsSet() ? TOptional<int32>(InspectionPrice) : TOptional<int32>(), InspectionStock);
    EquippedCondition->Present(Worn, InspectionSource.IsSet() ? TOptional<int32>(0) : TOptional<int32>());
    OnComparisonContextUpdated(Context);
}

void UMythicItemDetailsWidget::RebuildItemStatSections(
    UMythicItemInstance *CandidateItem,
    UMythicItemInstance *BaselineItem,
    UMythicItemizationDataRegistrySubsystem *Registry,
    const uint32 RequestSerial,
    const uint64 SemanticRevision) {
    const auto IsCommitCurrent = [this, CandidateItem, BaselineItem, Registry,
                                  RequestSerial, SemanticRevision]() {
        return Registry
            && Registry->IsCoreSemanticReady()
            && Registry->GetSemanticDataRevision() == SemanticRevision
            && IsPresentationRequestCurrent(CandidateItem, BaselineItem, RequestSerial);
    };
    const auto FailCurrentPresentation = [this, &IsCommitCurrent](
        const EMythicAffixSectionState FailureState,
        const FText &Message) {
        if (!IsCommitCurrent()) {
            return;
        }
        ClearAffixPanels();
        if (IsCommitCurrent()) {
            SetAffixSectionState(FailureState, Message);
        }
    };

    if (!IsCommitCurrent()) {
        return;
    }

    TArray<FAffixDisplayData> CandidateAffixes;
    if (!UItemTooltipVM::BuildAffixDisplayData(
            CandidateItem, Registry, CandidateAffixes)) {
        FailCurrentPresentation(
            EMythicAffixSectionState::Error,
            NSLOCTEXT("MythicItemDetails", "ItemStatProjectionFailed",
                      "Item stat presentation is unavailable"));
        return;
    }

    const bool bUseCandidateAttackPresentation =
        UItemTooltipVM::ShouldUseWeaponAttackPresentation(CandidateItem);
    FMythicWeaponAttackViewData CandidateAttack;
    if (bUseCandidateAttackPresentation
        && !UItemTooltipVM::BuildWeaponAttackDisplayData(
            CandidateItem, Registry, CandidateAffixes, CandidateAttack)) {
        FailCurrentPresentation(
            EMythicAffixSectionState::Error,
            NSLOCTEXT("MythicItemDetails", "AttackProjectionFailed",
                      "Weapon attack presentation is unavailable"));
        return;
    }

    bool bAffixComparisonReady = bRequestedComparisonActive && BaselineItem;
    bool bBaselineAttackProjectionReady = false;
    TArray<FAffixDisplayData> BaselineAffixes;
    FMythicWeaponAttackViewData BaselineAttack;
    if (bAffixComparisonReady) {
        bAffixComparisonReady = UItemTooltipVM::BuildAffixDisplayData(
            BaselineItem, Registry, BaselineAffixes);
        const bool bUseBaselineAttackPresentation =
            UItemTooltipVM::ShouldUseWeaponAttackPresentation(BaselineItem);
        if (bAffixComparisonReady && bUseBaselineAttackPresentation) {
            bBaselineAttackProjectionReady = UItemTooltipVM::BuildWeaponAttackDisplayData(
                BaselineItem, Registry, BaselineAffixes, BaselineAttack);
        }
    }

    if (!IsCommitCurrent()) {
        return;
    }

    if (bRequestedComparisonActive && (!bAffixComparisonReady ||
        (UItemTooltipVM::ShouldUseWeaponAttackPresentation(BaselineItem) && !bBaselineAttackProjectionReady))) {
        FailCurrentPresentation(EMythicAffixSectionState::Error,
            LOCTEXT("NoPreview", "Equipped stats are unavailable. Select the item again."));
        return;
    }

    const auto *Settings = UMythicUserSettings::Get();
    const bool bRanges = Settings && Settings->GetShowItemRollRanges();
    const bool bAllDeltas = BaselineItem && Settings && Settings->GetCompareAllItemAffixes();
    TArray<FMythicItemFact> Rows;
    FMythicItemFacts::AppendAttacks(CandidateAttack, BaselineAttack, Rows);
    FMythicItemFacts::AppendAffixes(CandidateAffixes, BaselineAffixes, bRanges, bAllDeltas, Rows);
    const auto *Host = RequestedHost.Get();
    FMythicItemFacts::AppendDetails(*CandidateItem, BaselineItem, bRanges, Rows, Registry, bAllDeltas,
        Host == CandidateItem ? nullptr : Host);
    FMythicItemFacts::JoinSocketLabels(Rows);
    if (!IsCommitCurrent()) return;

    ClearAffixPanels();
    using ELine = EMythicItemLine;
    FMythicItemFacts::OrderForComparison(Rows);
    TOptional<ELine> Previous[2];
    const auto AddValue = [&](const FMythicItemFact &Fact, bool bWorn) {
        if (!IsCommitCurrent()) return false;
        auto *Value = AcquireAffixRow(ActiveAffixRowCount);
        if (!IsCommitCurrent() || !Value) return false;
        const bool bBelowSockets = Fact.Kind == ELine::Socket || Fact.Kind == ELine::Description;
        auto *Panel = bBelowSockets ? (bWorn ? EquippedGemRows.Get() : GemRows.Get())
                                    : (bWorn ? EquippedPropertyRows.Get() : PropertyRows.Get());
        UGridSlot *Cell = Panel->AddChildToGrid(Value, Fact.ComparisonRow, 0);
        if (!IsCommitCurrent() || !Cell) return false;
        auto &Last = Previous[bWorn ? 1 : 0];
        const bool bNewSection = Last && Last.GetValue() != Fact.Kind
            && Fact.Kind != ELine::Attack && Fact.Kind != ELine::Socket;
        Last = Fact.Kind;
        Cell->SetPadding(FMargin(Fact.Kind == ELine::Attack ? CoreInset : 0.f, bNewSection ? SectionGap : 0.f, 0.f, 0.f));
        Cell->SetHorizontalAlignment(HAlign_Fill);
        Cell->SetVerticalAlignment(VAlign_Top);
        ++ActiveAffixRowCount;
        const auto *Wells = bWorn ? WornSocketRow.Get() : SocketRow.Get();
        const auto *GemArt = Fact.bSocketBonus && Wells ? Wells->BonusMark(Fact.SocketIndex) : nullptr;
        Value->Present(Fact, bWorn, bRequestedComparisonActive, GemArt, ReadingWidth <= InlaidColumnWidth);
        Value->SetVisibility(ESlateVisibility::HitTestInvisible);
        return true;
    };

    for (const FMythicItemFact &Fact : Rows) {
        if ((Fact.HasInspected() && !AddValue(Fact, false))
            || (bRequestedComparisonActive && Fact.HasEquipped() && !AddValue(Fact, true))) {
            if (IsCommitCurrent()) {
                FailCurrentPresentation(EMythicAffixSectionState::Error,
                    LOCTEXT("RowUnavailable", "Item details could not be displayed."));
            }
            return;
        }
    }
    if (!IsCommitCurrent()) return;
    // The outer card can still be collapsed on the first selection. Measure its live contents directly.
    const auto MeasureCards = [this] {
        SelectedIdentity->GetParent()->ForceLayoutPrepass();
        if (bRequestedComparisonActive) EquippedIdentity->GetParent()->ForceLayoutPrepass();
    };
    MeasureCards();
    const auto LineWidth = [this](const UMythicItemIdentity &Header) {
        const auto *Facts = Header.GetParent();
        const auto *Inset = Cast<UOverlaySlot>(Facts->Slot);
        const auto *Cell = Cast<UHorizontalBoxSlot>(Facts->GetParent()->Slot);
        return ReadingWidth - (Inset ? Inset->GetPadding().GetTotalSpaceAlong<Orient_Horizontal>() : 0.f)
            - (Cell ? Cell->GetPadding().GetTotalSpaceAlong<Orient_Horizontal>() : 0.f);
    };
    const float LeftWidth = LineWidth(*SelectedIdentity);
    const float RightWidth = bRequestedComparisonActive ? LineWidth(*EquippedIdentity) : LeftWidth;
    SelectedIdentity->FitText(LeftWidth);
    if (bRequestedComparisonActive) EquippedIdentity->FitText(RightWidth);
    int32 RowIndex = 0;
    for (const auto &Fact : Rows) {
        auto *Left = Fact.HasInspected() ? AffixRowPool[RowIndex++].Get() : nullptr;
        auto *Right = bRequestedComparisonActive && Fact.HasEquipped() ? AffixRowPool[RowIndex++].Get() : nullptr;
        const float Inset = Fact.Kind == ELine::Attack ? CoreInset : 0.f;
        if ((Left && Left->NeedsOwnLine(LeftWidth - Inset)) || (Right && Right->NeedsOwnLine(RightWidth - Inset))) {
            if (Left) Left->SeparateLabel();
            if (Right) Right->SeparateLabel();
        }
    }
    if (bRequestedComparisonActive) {
        MeasureCards();
        AlignSharedValues(Rows);
    }
    if (DetailsScrollBox && SocketRow && (Host == CandidateItem || SocketRow->OnRecover.IsBound())) {
        DetailsScrollBox->ScrollWidgetIntoView(SocketRow, !Settings || !Settings->GetReducedInterfaceMotion(),
            EDescendantScrollDestination::IntoView);
    }
    SetAffixSectionState(EMythicAffixSectionState::Ready);
    if (IsCommitCurrent()) OnReadingChanged.ExecuteIfBound();
}

void UMythicItemDetailsWidget::SetAffixSectionState(
    const EMythicAffixSectionState NewState,
    const FText &Message) {
    AffixSectionState = NewState;
    if (ReadStatus) {
        const bool bShow = NewState == EMythicAffixSectionState::Loading || NewState == EMythicAffixSectionState::Error;
        ReadStatus->SetText(bShow ? Message : FText());
        ReadStatus->SetVisibility(bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    OnAffixSectionStateChanged(NewState, Message);
}

UMythicItemValue *UMythicItemDetailsWidget::AcquireAffixRow(
    const int32 PoolIndex) {
    const uint32 CreationSerial = AffixRefreshSerial;
    if (PoolIndex < 0 || !ItemValueClass) {
        return nullptr;
    }
    while (AffixRowPool.Num() <= PoolIndex) {
        AffixRowPool.Add(nullptr);
    }

    UMythicItemValue *Row = AffixRowPool[PoolIndex];
    if (Row && !Row->IsA(ItemValueClass.Get())) {
        Row->RemoveFromParent();
        if (CreationSerial != AffixRefreshSerial) {
            return nullptr;
        }
        ReadingPool.Release(Row);
        Row = nullptr;
        AffixRowPool[PoolIndex] = nullptr;
    }
    if (!Row) {
        Row = ReadingPool.GetOrCreateInstance<UMythicItemValue>(ItemValueClass);
        if (CreationSerial != AffixRefreshSerial) {
            ReadingPool.Release(Row);
            return nullptr;
        }
        AffixRowPool[PoolIndex] = Row;
    }
    return Row;
}

void UMythicItemDetailsWidget::ClearAffixPanels() {
    FirstPair = {};
    const uint32 ClearSerial = AffixRefreshSerial;
    const int32 RowsToClear = ActiveAffixRowCount;
    ActiveAffixRowCount = 0;
    for (int32 Index = 0;
         Index < RowsToClear && AffixRowPool.IsValidIndex(Index);
         ++Index) {
        if (ClearSerial != AffixRefreshSerial) {
            return;
        }
        if (UMythicItemValue *Row = AffixRowPool[Index]) {
            Row->RemoveFromParent();
            if (ClearSerial != AffixRefreshSerial) {
                return;
            }
            Row->SetVisibility(ESlateVisibility::Collapsed);
        }
    }
}

// Each card owns its height. Only the next shared stat can consume space on the other card.
void UMythicItemDetailsWidget::AlignSharedValues(TConstArrayView<FMythicItemFact> Facts) {
    float Left = SelectedIdentity->GetDesiredSize().Y;
    float Right = EquippedIdentity->GetDesiredSize().Y;
    const float HeaderDifference = Right - Left;
    int32 Index = 0;
    for (const auto &Fact : Facts) {
        if (Fact.Kind > EMythicItemLine::Modifier) break;
        auto *A = Fact.HasInspected() ? AffixRowPool[Index++].Get() : nullptr;
        auto *B = Fact.HasEquipped() ? AffixRowPool[Index++].Get() : nullptr;
        const auto Start = [](const UMythicItemValue &Value, float Top) {
            return Top + CastChecked<UGridSlot>(Value.Slot)->GetPadding().Top;
        };
        const auto Advance = [](UMythicItemValue *Value, float &Top, float Extra) {
            if (!Value) return;
            auto *Cell = CastChecked<UGridSlot>(Value->Slot);
            auto Margins = Cell->GetPadding();
            if (Extra > 0.f) {
                Margins.Top += Extra;
                Cell->SetPadding(Margins);
            }
            Top += Margins.GetTotalSpaceAlong<Orient_Vertical>() + Value->GetDesiredSize().Y;
        };
        const float Shift = A && B ? Start(*B, Right) - Start(*A, Left) : 0.f;
        if (FirstPair.Index == INDEX_NONE && A && B) FirstPair = {Index - 2, Shift, HeaderDifference};
        Advance(A, Left, Shift);
        Advance(B, Right, -Shift);
    }
}

// The scale box can change the title break several frames after the source item arrived.
int32 UMythicItemDetailsWidget::NativePaint(const FPaintArgs &Args, const FGeometry &Geometry,
    const FSlateRect &CullingRect, FSlateWindowElementList &Elements, int32 Layer, const FWidgetStyle &Style,
    bool bParentEnabled) const {
    Layer = Super::NativePaint(Args, Geometry, CullingRect, Elements, Layer, Style, bParentEnabled);
    if (FirstPair.Index != INDEX_NONE && !FirstPair.bPending) {
        const float Measured = EquippedIdentity->GetDesiredSize().Y - SelectedIdentity->GetDesiredSize().Y;
        if (!FMath::IsNearlyEqual(Measured, FirstPair.HeaderDifference)) {
            FirstPair.bPending = true;
            UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateUObject(
                this, &ThisClass::AlignAfterWrap, AffixRefreshSerial));
        }
    }
    return Layer;
}

void UMythicItemDetailsWidget::AlignAfterWrap(uint32 Serial) const {
    const int32 Index = FirstPair.Index;
    if (Serial != AffixRefreshSerial || Index == INDEX_NONE || Index + 1 >= ActiveAffixRowCount) return;
    FirstPair.bPending = false;
    const float Measured = EquippedIdentity->GetDesiredSize().Y - SelectedIdentity->GetDesiredSize().Y;
    const float Updated = FirstPair.Shift + Measured - FirstPair.HeaderDifference;
    const auto Adjust = [](UMythicItemValue &Value, float Before, float After) {
        auto *Cell = CastChecked<UGridSlot>(Value.Slot);
        auto Padding = Cell->GetPadding();
        Padding.Top += FMath::Max(After, 0.f) - FMath::Max(Before, 0.f);
        Cell->SetPadding(Padding);
    };
    Adjust(*AffixRowPool[Index], FirstPair.Shift, Updated);
    Adjust(*AffixRowPool[Index + 1], -FirstPair.Shift, -Updated);
    FirstPair.HeaderDifference = Measured;
    FirstPair.Shift = Updated;
}

void UMythicItemDetailsWidget::CancelPendingAffixRefresh() {
    ++AffixRefreshSerial;
    if (AffixRefreshSerial == 0) {
        ++AffixRefreshSerial;
    }
}

#undef LOCTEXT_NAMESPACE
