#include "UI/Widgets/MythicStationMenuWidget.h"
#include "UI/MythicSignalPalette.h"

#include "CommonTextBlock.h"
#include "Components/RichTextBlock.h"
#include "Components/DynamicEntryBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/ListView.h"
#include "Components/TextBlock.h"
#include "Components/PanelWidget.h"
#include "Components/WrapBox.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "GAS/MythicTagComponent.h"
#include "Itemization/Affixes/MythicAffixCompiler.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Conversion/ConversionRecipe.h"
#include "Itemization/Conversion/ConversionSubsystem.h"
#include "Itemization/Conversion/MythicCraftingOrder.h"
#include "Itemization/Conversion/MythicStationInventory.h"
#include "Itemization/Inventory/Fragments/Passive/AffixesFragment.h"
#include "Itemization/Inventory/Fragments/Passive/HarvestToolFragment.h"
#include "Itemization/Inventory/Fragments/Passive/MythicGemFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Player/MythicLocalPlayer.h"
#include "Player/MythicPlayerController.h"
#include "TimerManager.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Inventory/MythicAffixRowWidget.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/ViewModels/MythicAffixViewData.h"
#include "UI/Widgets/MythicBarWidget.h"
#include "UI/Widgets/MythicCollectionBar.h"
#include "UI/Widgets/MythicIllustration.h"
#include "World/Clock/MythicClockSubsystem.h"

#define LOCTEXT_NAMESPACE "MythicStation"

namespace {
FText DescribeSeconds(double Seconds) {
    const int32 Whole = FMath::CeilToInt32(FMath::Max(Seconds, 0.));
    if (Whole < FTimespan::FromMinutes(1.).GetTotalSeconds()) return FText::Format(LOCTEXT("Seconds", "{0} s"), Whole);
    return FText::AsTimespan(FTimespan::FromSeconds(Whole));
}

FText DescribeProducts(const UConversionRecipe &Recipe) {
    TArray<FText> Parts;
    for (const FConversionProduct &Product : Recipe.Products) {
        const auto *Definition = Product.GetDefinition();
        if (!Definition) continue;
        const bool bCertain = Product.Mode == EConversionProductMode::Transform || Product.Probability >= 1.f;
        const FText Amount = Product.Mode == EConversionProductMode::Create && Product.Quantity > 1
            ? FText::Format(LOCTEXT("Amount", "{0} {1}"), Product.Quantity, Definition->Name) : Definition->Name;
        Parts.Add(bCertain ? Amount
            : FText::Format(LOCTEXT("Chance", "{0} ({1} chance)"), Amount, FText::AsPercent(Product.Probability)));
    }
    return FText::Join(LOCTEXT("ProductDelimiter", ", "), Parts);
}

void RedrawLines(const UListView &List) {
    // Slate only assigns new objects, so redraw the rows that stay.
    for (UUserWidget *Entry : List.GetDisplayedEntryWidgets()) {
        auto *Row = CastChecked<UMythicStationRowWidget>(Entry);
        if (const auto *Line = Row->GetListItem<UMythicStationLine>()) Row->Show(Line->Row);
    }
}
}

void UMythicStationRowWidget::Show(const FMythicStationRow &Row) {
    const bool bPainted = UMythicIllustration::Paint(Img_Icon, Row.Portrait);
    if (!bPainted) Img_Icon->SetIcon(Row.Icon);
    Img_Icon->SetVisibility(bPainted || !Row.Icon.IsNull() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (Pocket && TierMarks) {
        const auto Ink = UItemDefinition::GetRarityColor(static_cast<EItemRarity>(Row.Tier));
        PaintPocket(*Pocket, *TierMarks, FMythicSignalPalette::Rank(Row.Tier, Ink),
                    Row.Tier, Row.Slot);
        Img_Icon->SetRenderOpacity(Row.bAvailable ? 1.f : UnavailableOpacity);
#if WITH_ACCESSIBILITY
        if (auto Cell = GetCachedWidget()) {
            Cell->SetAccessibleBehavior(EAccessibleBehavior::Custom, FText::Format(
                LOCTEXT("ReadChoice", "{0} {1} {2} {3}"), Row.Place, Row.Name, Row.Detail, Row.LockReason));
        }
#endif
    }
    if (Txt_Position) Txt_Position->SetText(Row.bLoneOrder ? FText::GetEmpty() : Row.Place);
    if (Txt_Name) {
        Txt_Name->SetText(Row.Name);
        Txt_Name->SetColorAndOpacity(Row.NameColor);
    }
    LockMark->SetVisibility(Row.LockReason.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
#if WITH_ACCESSIBILITY
    if (const auto Mark = LockMark->GetCachedWidget()) {
        Mark->SetAccessibleBehavior(EAccessibleBehavior::Custom, Row.LockReason);
        Mark->SetAccessibleBehavior(EAccessibleBehavior::Custom, Row.LockReason, EAccessibleType::Summary);
    }
#endif
    const FText &Detail = Pocket && !Row.Place.IsEmpty() ? Row.Batch : Row.Detail;
    Txt_Detail->SetVisibility(Detail.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    Txt_Detail->SetText(Detail);
    Txt_Detail->SetColorAndOpacity(Row.DetailColor);
    if (Bar_Progress) ShowProgress(Row.Progress);
}

void UMythicStationRowWidget::UseTilePortrait() {
    Box_Icon->SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicStationRowWidget::ShowProgress(float Progress) {
    Bar_Progress->SetVisibility(Progress < 0.f ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    if (Progress >= 0.f) Bar_Progress->SetPercent(Progress);
}

void UMythicStationRowWidget::NativeOnListItemObjectSet(UObject *ListItemObject) {
    Super::NativeOnListItemObjectSet(ListItemObject);
    Show(CastChecked<UMythicStationLine>(ListItemObject)->Row);
}

void UMythicStationMenuWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    ForecastPool.ReleaseAllSlateResources();
}

void UMythicStationMenuWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    TrayList->OnItemClicked().AddUObject(this, &ThisClass::HandleItemClicked);
    // Whoever comes back for finished goods starts on them.
    SetLists({TrayList, RecipeList, OrderList});
    InlineWork->UseTilePortrait();
    ConnectCollection(*RecipeList, *Txt_RecipesEmpty);
    ForecastWindow->OnReflow.BindUObject(this, &ThisClass::FitForecast);
    FCustomWidgetNavigationDelegate Return;
    Return.BindDynamic(this, &ThisClass::ReturnToRecipe);
    OrderList->SetNavigationRuleCustom(EUINavigation::Up, Return);
    TrayList->SetNavigationRuleCustom(EUINavigation::Up, Return);

    FCustomWidgetNavigationDelegate Work;
    Work.BindDynamic(this, &ThisClass::VisitWork);
    RecipeList->SetNavigationRuleCustom(EUINavigation::Right, Work);
    RecipeList->SetNavigationRuleCustom(EUINavigation::Down, Work);

    FCustomWidgetNavigationDelegate Finished;
    Finished.BindDynamic(this, &ThisClass::VisitTray);
    OrderList->SetNavigationRuleCustom(EUINavigation::Right, Finished);
    OrderList->SetNavigationRuleCustom(EUINavigation::Down, Finished);
    TrayList->SetNavigationRuleBase(EUINavigation::Down, EUINavigationRule::Stop);
}

void UMythicStationMenuWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    if (!GetContainer()) return;
    OrderList->SetScrollbarVisibility(ESlateVisibility::Collapsed);
    TrayList->SetScrollbarVisibility(ESlateVisibility::Collapsed);
    CastChecked<UMythicStationInventory>(GetContainer())->OnJobsChanged.AddUObject(this, &ThisClass::RefreshSoon);
    // The text style puts its own colour back each time the window is built.
    Txt_Lacking->SetColorAndOpacity(FMythicUIStyle::Get().Negative);
}

void UMythicStationMenuWidget::NativeOnDeactivated() {
    if (auto *Station = Cast<UMythicStationInventory>(GetContainer())) Station->OnJobsChanged.RemoveAll(this);
    if (UWorld *World = GetWorld()) World->GetTimerManager().ClearTimer(ProgressTimer);
    Recipes.Reset();
    Orders.Reset();
    Tray.Reset();
    Shown = nullptr;
    LastOrder = nullptr;
    LastStack = nullptr;
    Super::NativeOnDeactivated();
}

const UMythicStationInventory &UMythicStationMenuWidget::GetStation() const {
    return *CastChecked<UMythicStationInventory>(GetContainer());
}

UMythicStationLine *UMythicStationMenuWidget::GetSelectedLine() const {
    return Cast<UMythicStationLine>(GetSelectedRow());
}

void UMythicStationMenuWidget::Refresh() {
    Txt_StationName->SetText(GetStation().GetPlaceName());
    const bool bOpening = Recipes.IsEmpty();
    if (bOpening) {
        ListRecipes();
        const auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer());
        if (Local && Local->LastRecipe.IsValid()) {
            for (const auto &Line : Recipes) {
                if (Line->Recipe == Local->LastRecipe.Get() && Line->Row.LockReason.IsEmpty()) {
                    Shown = Line;
                    break;
                }
            }
        }
    } else {
        const auto Pack = FMythicCraftingOrder::FindStacks(*GetPatron());
        for (UMythicStationLine *Line : Recipes) CountPieces(*Line, Pack);
    }
    Recipes.StableSort([](const UMythicStationLine &A, const UMythicStationLine &B) {
        const auto Rank = [](const UMythicStationLine &Line) { return Line.Row.bAvailable ? 0 : Line.Row.LockReason.IsEmpty() ? 1 : 2; };
        return Rank(A) != Rank(B) ? Rank(A) < Rank(B) : A.Row.Name.CompareTo(B.Row.Name) < 0;
    });
    const bool bInTray = IsIn(*TrayList);
    const bool bInWork = IsIn(*OrderList);
    ListTray();
    ListOrders();
    const bool bEmptied = (bInTray && Tray.IsEmpty()) || (bInWork && Orders.IsEmpty());
    if (Orders.IsEmpty()) LastOrder = nullptr;
    if (Tray.IsEmpty()) LastStack = nullptr;
    BrowseRecipes();
    ShowRows(*OrderList, *Txt_OrdersEmpty, Orders);
    ShowRows(*TrayList, *Txt_TrayEmpty, Tray);
    for (const UListView *List : {RecipeList.Get(), OrderList.Get(), TrayList.Get()}) RedrawLines(*List);
    if (bEmptied && !CollectionBar->HasControlsFocus()) {
        if (!Tray.IsEmpty()) VisitTray(EUINavigation::Down);
        else if (RecipeList->GetNumItems()) ReturnToRecipe(EUINavigation::Up);
        else if (!Orders.IsEmpty()) VisitWork(EUINavigation::Left);
        else CollectionBar->EmptyTarget()->SetUserFocus(GetOwningPlayer());
        ProtectReplacement();
    } else if (bOpening && Shown && Tray.IsEmpty()) {
        ReturnToRecipe(EUINavigation::Up);
    }
    ShowSelection();
}

void UMythicStationMenuWidget::BrowseRecipes() {
    TArray<FMythicCollectionChoice> Choices;
    Choices.Reserve(Recipes.Num());
    for (UMythicStationLine *Line : Recipes) {
        const auto &Recipe = *Line->Recipe;
        auto &Choice = Choices.Emplace_GetRef(Line, Line->Row.Name);
        Choice.Tags.AddTag(Recipe.ProcessCategory);
        for (const auto &Output : Recipe.Products) {
            if (const auto *Item = Output.GetDefinition()) {
                Choice.Include(Item->Name);
                Choice.Tags.AddTag(Item->ItemType);
            }
        }
        for (const auto &Need : Recipe.Inputs) {
            const auto *Item = Need.ExactItem.Get();
            Choice.Include(Item ? Item->Name : Need.Name);
        }
    }
    CollectionBar->Present(MoveTemp(Choices));
    const int32 Before = RecipeList->GetIndexForItem(Shown.Get());
    ShowCollection(*RecipeList, *Txt_RecipesEmpty);
    const int32 After = RecipeList->GetIndexForItem(Shown.Get());
    if (IsIn(*RecipeList) && Before != INDEX_NONE && After != INDEX_NONE && Before != After) {
        RecipeList->ScrollIndexIntoView(After);
        if (!CollectionBar->HasControlsFocus()) RecipeList->NavigateToIndex(After);
    }
}

void UMythicStationMenuWidget::ListRecipes() {
    TArray<UConversionRecipe *> Offered;
    GetGameInstance()->GetSubsystem<UConversionSubsystem>()->GetRecipesForStation(GetStation().GetStationTags(), Offered);
    const auto Pack = FMythicCraftingOrder::FindStacks(*GetPatron());
    for (const UConversionRecipe *Recipe : Offered) {
        auto *Line = NewObject<UMythicStationLine>(this);
        Line->Recipe = Recipe;
        Line->Row.Name = Recipe->DisplayName;
        Line->Row.Icon = Recipe->Icon;
        Line->Row.Slot = Recipes.Num();
        for (const FConversionProduct &Product : Recipe->Products) {
            if (const auto *Item = Product.GetDefinition()) {
                Line->Row.Portrait = FSoftObjectPath(Item);
                if (Line->Row.Icon.IsNull()) Line->Row.Icon = Item->Icon2d;
                Line->Row.Tier = Item->Rarity;
                break;
            }
        }
        CountPieces(*Line, Pack);
        Recipes.Add(Line);
    }
}

void UMythicStationMenuWidget::CountPieces(UMythicStationLine &Line, TConstArrayView<UMythicItemInstance *> Pack) const {
    Line.Row.LockReason = FText::GetEmpty();
    const bool bAvailable = Line.Recipe->IsAvailableTo(
        UMythicTagComponent::Read(GetPatron()->GetSchematicsASC()), *GetWorld(), GetStation().GetStationTags(), Line.Row.LockReason);
    if (!bAvailable && Line.Row.LockReason.IsEmpty()) Line.Row.LockReason = LOCTEXT("NotHere", "Use a different station");
    Line.Affordable = bAvailable ? FMythicCraftingOrder::CountAffordable(*Line.Recipe, Pack) : 0;
    const auto &Style = FMythicUIStyle::Get();
    Line.Row.bAvailable = Line.Affordable > 0 && HasRoomFor(Line);
    Line.Row.NameColor = Line.Row.bAvailable ? Style.Ink : Style.InkLabel;
    Line.Row.Detail = Line.Row.bAvailable ? FText::Format(LOCTEXT("Pieces", "×{0}"), Line.Affordable) : FText::GetEmpty();
    Line.Row.DetailColor = Style.InkSubtle;
}

UMythicStationRowWidget &UMythicStationMenuWidget::WorkReading() const {
    return !Orders.IsEmpty() && Orders[0]->Row.bLoneOrder ? *InlineWork : *ActiveWork;
}

void UMythicStationMenuWidget::ListOrders() {
    const auto &Station = GetStation();
    const auto Previous = MoveTemp(Orders);
    Orders.Reset();
    const auto Jobs = Station.GetJobs();
    double Due = Jobs.IsEmpty() || Station.IsTrayFull() ? -1. : Jobs[0].Started;
    const auto &Style = FMythicUIStyle::Get();
    for (const FMythicCraftingJob &Job : Jobs) {
        // A row keeps its object, so the selected order stays selected when an earlier one is done.
        const auto *Kept = Previous.FindByPredicate([&Job](const auto &Line) { return Line->Order == Job.Number; });
        UMythicStationLine *Line = Kept ? Kept->Get() : NewObject<UMythicStationLine>(this);
        Line->Order = Job.Number;
        Line->Row.Slot = Orders.Num();
        Line->Row.Place = FText::AsNumber(Orders.Num() + 1);
        Line->Row.bLoneOrder = Jobs.Num() == 1 && Tray.IsEmpty();
        if (!Kept) {
            const auto *Known = Recipes.FindByPredicate([&Job](const auto &Offer) { return Offer->Recipe->RecipeId == Job.Recipe; });
            if (Known) {
                Line->Row.Icon = (*Known)->Row.Icon;
                Line->Row.Portrait = (*Known)->Row.Portrait;
                Line->Row.Tier = (*Known)->Row.Tier;
                Line->Row.Name = (*Known)->Row.Name;
            }
        }
        if (Due >= 0.) Due += static_cast<double>(Job.Seconds) * Job.Left;
        Line->Due = Due;
        Line->LastSecond = INDEX_NONE;
        Line->Row.Batch = Job.Left > 1 ? FText::Format(LOCTEXT("Pieces", "×{0}"), Job.Left) : FText();
        Line->Row.NameColor = Style.Ink;
        Line->Row.DetailColor = Style.InkSubtle;
        Orders.Add(Line);
    }
    const bool bInline = &WorkReading() == InlineWork;
    CastChecked<UHorizontalBoxSlot>(OrderWindow->Slot)->SetSize(FSlateChildSize(bInline ? ESlateSizeRule::Automatic : ESlateSizeRule::Fill));
    if (bInline) OrderWindow->SetWidthOverride(OrderWindow->GetHeightOverride());
    else OrderWindow->ClearWidthOverride();
    InlineWork->SetVisibility(bInline ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    ActiveWork->SetVisibility(!Orders.IsEmpty() && !bInline ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Txt_OrdersHeader->SetVisibility(bInline ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    if (!Orders.IsEmpty()) {
        ReadOrder(*Orders[0], Jobs[0], WorkReading(), UMythicClockSubsystem::Now(*GetWorld()));
        Txt_OrdersHeader->SetText(FText::Format(LOCTEXT("QueueSize", "Work   {0} / {1}"), Orders.Num(), Station.GetMaxOrders()));
    }
    auto &Timers = GetWorld()->GetTimerManager();
    if (Orders.IsEmpty() || Orders[0]->Row.Progress < 0.f) {
        Timers.ClearTimer(ProgressTimer);
    } else if (!Timers.IsTimerActive(ProgressTimer)) {
        Timers.SetTimer(ProgressTimer, this, &ThisClass::ShowProgress, ProgressInterval, true);
    }
}

void UMythicStationMenuWidget::ReadOrder(UMythicStationLine &Line, const FMythicCraftingJob &Job,
    UMythicStationRowWidget &View, double Now) {
    const bool bActive = &View == &WorkReading();
    auto &Row = Line.Row;
    Row.Progress = bActive && Line.Due >= 0. && Job.Seconds > 0.f
        ? FMath::Clamp(static_cast<float>((Now - Job.Started) / Job.Seconds), 0.f, 1.f) : -1.f;
    const int32 Remaining = FMath::CeilToInt32(FMath::Max(0., Line.Due - Now));
    if (Line.LastSecond == Remaining) {
        if (bActive) View.ShowProgress(Row.Progress);
        return;
    }
    Line.LastSecond = Remaining;
    if (Line.Due < 0.) {
        Row.Detail = LOCTEXT("FullTray", "Tray full");
        Row.DetailColor = FMythicUIStyle::Get().Negative;
    } else {
        const FText Time = DescribeSeconds(Remaining);
        Row.Detail = bActive ? Time : FText::Format(LOCTEXT("Due", "In {0}"), Time);
    }
    if (Job.Left > 1) Row.Detail = FText::Format(LOCTEXT("OrderLeft", "{0} left, {1}"), Job.Left, Row.Detail);
    if (bActive) {
        View.Show(Row);
    } else {
        auto ReadingRow = Row;
        ReadingRow.Name = FText::Format(LOCTEXT("OrderName", "{0}. {1}"), Row.Place, Row.Name);
        View.Show(ReadingRow);
    }
}

void UMythicStationMenuWidget::ShowProgress() {
    const auto Jobs = GetContainer() ? GetStation().GetJobs() : TConstArrayView<FMythicCraftingJob>();
    if (Jobs.IsEmpty() || Orders.IsEmpty() || Orders[0]->Order != Jobs[0].Number) return;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    ReadOrder(*Orders[0], Jobs[0], WorkReading(), Now);
    auto *Line = GetSelectedLine();
    if (Line && Line->Order && Line != Orders[0] && Jobs.IsValidIndex(Line->Row.Slot)) {
        const auto &Job = Jobs[Line->Row.Slot];
        if (Job.Number == Line->Order) ReadOrder(*Line, Job, *Reading, Now);
    }
}

void UMythicStationMenuWidget::ListTray() {
    TArray<UItemSlotVM *> Stacks;
    CollectStacks(GetContainer(), Stacks);
    const auto Previous = MoveTemp(Tray);
    Tray.Reset();
    const auto &Style = FMythicUIStyle::Get();
    for (UItemSlotVM *Stack : Stacks) {
        const auto *Kept = Previous.FindByPredicate([Stack](const auto &Line) { return Line->Stack == Stack; });
        UMythicStationLine *Line = Kept ? Kept->Get() : NewObject<UMythicStationLine>(this);
        Line->Stack = Stack;
        Line->Row.Slot = Tray.Num();
        Line->Row.Tier = Stack->GetRarity();
        Line->Row.Icon = Stack->GetIcon();
        const auto *Item = Stack->TryGetItemInstance();
        Line->Row.Portrait = Item ? FSoftObjectPath(Item->GetItemDefinition()) : FSoftObjectPath();
        Line->Row.Name = Stack->GetItemName();
        const auto StackRarity = Stack->GetRarity();
        Line->Row.NameColor = FMath::Lerp(Style.Ink,
            FMythicSignalPalette::Rank(StackRarity, UItemDefinition::GetRarityColor(StackRarity)), Style.RarityInkMix);
        Line->Row.Detail = Stack->GetQuantityText();
        Line->Row.DetailColor = Style.InkSubtle;
        Tray.Add(Line);
    }
}

void UMythicStationMenuWidget::DescribeOutcome(const UConversionRecipe &Recipe) {
    const auto &Style = FMythicUIStyle::Get();
    const FText Products = DescribeProducts(Recipe);
    Txt_RecipeName->SetText(Products.IsEmpty() ? Recipe.DisplayName : Products);
    Txt_RecipeFacts->SetText(Recipe.Process.Duration > 0.f
        ? DescribeSeconds(Recipe.Process.Duration) : LOCTEXT("Instant", "Instant"));

    // A list of possible products cannot inherit the properties of just the first one.
    const auto *Product = Recipe.Products.Num() == 1 ? &Recipe.Products[0] : nullptr;
    const auto *Item = Product ? Product->GetDefinition() : nullptr;
    Txt_RecipeName->SetColorAndOpacity(Item ? UMythicItemIdentity::TitleInk(*Item) : Style.Ink);
    FText Kind = Item ? UMythicItemIdentity::Category(*Item) : FText();
    struct FBenefit {
        FText Reading;
        FGameplayTag Stat;
    };
    TArray<FBenefit, TInlineAllocator<4>> Benefits;
    if (Item && Product->Mode == EConversionProductMode::Create) {
        const auto *Settings = UMythicUserSettings::Get();
        const auto *Registry = GetGameInstance()->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
        const FGameplayTagContainer Type(Item->ItemType);
        const int32 Level = Product->LevelMode == EProductLevelMode::FixedLevel ? Product->FixedLevel : INDEX_NONE;
        const auto Show = [&](const auto &Grant, bool bPredictable) {
            const auto Trait = UMythicAffixViewDataLibrary::Forecast(Grant.Affix, Grant.Spec, *Registry, Type,
                bPredictable ? Level : INDEX_NONE, Settings && Settings->GetShowItemRollRanges());
            if (!Trait.IsEmpty()) Benefits.Add({Trait, Grant.Affix.Definition.TargetStatTag});
        };
        if (const auto *Gear = UItemDefinition::GetFragment<UAffixesFragment>(Item); Gear && Registry) {
            const auto Profile = Registry->FindCompiledProfile(Gear->AffixesConfig.AffixProfile.GetPrimaryAssetId());
            const auto *Budget = Profile ? Profile->Policy.Budgets.Find(Item->Rarity) : nullptr;
            if (Budget) {
                // A preceding draw can change eligibility when guaranteed grants spend a finite budget.
                const bool bIndependent = Budget->bUnlimitedMagnitudeBudget || !Profile->Policy.bGuaranteedConsumesMagnitudeBudget;
                for (const auto &Grant : Profile->GuaranteedGrants) Show(Grant, bIndependent);
                if (Budget->RandomRollCount > 0 && !Profile->RandomSlices.IsEmpty()) {
                    Kind = FText::Format(LOCTEXT("RandomAffixes", "{0}  ·  Up to {1} extra {1}|plural(one=affix,other=affixes)"),
                        Kind, Budget->RandomRollCount);
                }
            }
        }
        if (const auto *Gem = UItemDefinition::GetFragment<UMythicGemFragment>(Item); Gem && Registry) {
            for (const auto &Spec : Gem->GrantSpecs) {
                if (const auto Grant = Registry->FindCompiledGrant(Spec)) Show(*Grant, true);
            }
        }
        if (const auto *Tool = UItemDefinition::GetFragment<UHarvestToolFragment>(Item)) {
            Benefits.Add({FText::Format(LOCTEXT("ToolForecast", "Tier <Roll>{0}</>  ·  <Roll>{1}</> work per swing"), Tool->ToolTier, Tool->BaseWork), {}});
        }
    }
    FMythicUIStyle::SetOptionalText(Txt_ProductType, Kind, Style.InkSubtle);
    while (ProductTraits->GetChildrenCount() < Benefits.Num()) {
        if (!ensure(BenefitClass)) break;
        auto *Row = ForecastPool.GetOrCreateInstance<UMythicProductBenefit>(BenefitClass);
        ProductTraits->AddChildToWrapBox(Row);
    }
    for (int32 Index = 0; Index < ProductTraits->GetChildrenCount(); ++Index) {
        auto *Row = CastChecked<UMythicProductBenefit>(ProductTraits->GetChildAt(Index));
        const bool bShown = Benefits.IsValidIndex(Index);
        Row->SetVisibility(bShown ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
        if (bShown) Row->Present(Benefits[Index].Reading, Benefits[Index].Stat);
    }
    ForecastWindow->SetVisibility(Benefits.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    FitForecast();
}

void UMythicStationMenuWidget::FitForecast() {
    const float Width = FMath::FloorToFloat(ForecastWindow->GetCachedGeometry().GetLocalSize().X);
    if (Width <= 0.f || !ForecastWindow->IsVisible()) return;
    for (auto *Child : ForecastPool.GetActiveWidgets()) {
        if (Child->IsVisible()) CastChecked<UMythicProductBenefit>(Child)->Fit(Width);
    }
}

void UMythicProductBenefit::Present(const FText &Reading, FGameplayTag Stat) {
    Description->SetText(Reading);
    const bool bShowIcon = !Stat.IsValid() || Sign->SetStat(Stat);
    if (!Stat.IsValid()) Sign->SetBrush(ToolMark);
    SignBox->SetVisibility(bShowIcon ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicProductBenefit::Fit(float Width) {
    // Auto-wrap would carry a short benefit's measured width into the next recipe.
    const float Limit = FMath::Max(1.f, Width - (SignBox->IsVisible() ? SignBox->GetWidthOverride() : 0.f));
    if (Limit != Description->GetWrapTextAt()) Description->SetWrapTextAt(Limit);
}

void UMythicStationMenuWidget::ShowDetails() {
    auto *Selected = GetSelectedLine();
    if (Selected && Selected->Recipe && IsIn(*RecipeList)) {
        Shown = Selected;
        if (auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) Local->LastRecipe = Selected->Recipe.Get();
    }
    if (Selected && IsIn(*OrderList)) LastOrder = Selected;
    if (Selected && IsIn(*TrayList)) LastStack = Selected;
    auto Reveal = [](UWidget *Pane, bool bShow) {
        UMythicUIManagerSubsystem::Transition(Pane, bShow ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    };
    Reveal(Pane_Orders, !Orders.IsEmpty());
    Reveal(Pane_Tray, !Tray.IsEmpty());
    const bool bShowRecipe = Selected && Selected->Recipe && IsIn(*RecipeList);
    const bool bQueued = Selected && Selected->Order && Selected->Row.Slot > 0;
    const bool bReading = Selected && (bQueued || Selected->Stack);
    Reveal(Pane_Recipe, bShowRecipe);
    Reveal(Reading, bReading);
    if (bQueued) {
        Selected->LastSecond = INDEX_NONE;
        ShowProgress();
    } else if (bReading) {
        Reading->Show(Selected->Row);
    }
    if (!bShowRecipe) return;

    const auto &Recipe = *Shown->Recipe;
    DescribeOutcome(Recipe);

    const auto &Style = FMythicUIStyle::Get();
    const FMythicCraftingOrder Order(Recipe, FMythicCraftingOrder::FindStacks(*GetPatron()), 1);
    IngredientBox->Reset();
    for (int32 Index = 0; Index < Order.Needs.Num(); ++Index) {
        const auto &Need = Order.Needs[Index];
        const auto *Exact = Need.What->ExactItem.Get();
        FMythicStationRow Row;
        if (Exact) {
            Row.Portrait = FSoftObjectPath(Exact);
            Row.Icon = Exact->Icon2d;
        }
        Row.Name = Exact ? Exact->Name : Need.What->Name;
        if (Index == Recipe.Inputs.Num()) {
            Row.Name = FText::Format(LOCTEXT("Fuel", "{0} (fuel)"), Row.Name);
        } else if (!Need.What->bConsumed) {
            Row.Name = FText::Format(LOCTEXT("Tool", "{0} (kept)"), Row.Name);
        }
        Row.NameColor = Style.Ink;
        Row.Detail = FText::Format(LOCTEXT("HaveNeed", "{0} / {1}"), Need.Have, Need.Need);
        Row.DetailColor = Need.Have >= Need.Need ? Style.Positive : Style.Negative;
        auto *Material = IngredientBox->CreateEntry<UMythicStationRowWidget>();
        Material->SetVisibility(ESlateVisibility::HitTestInvisible);
        Material->Show(Row);
    }

    FText Lacking = Shown->Row.LockReason;
    if (Lacking.IsEmpty() && !HasRoomFor(*Shown)) Lacking = LOCTEXT("Orders", "Wait for an order to finish, or cancel one.");
    Txt_Lacking->SetText(Lacking);
    Txt_Lacking->SetVisibility(Lacking.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}

bool UMythicStationMenuWidget::HasRoomFor(const UMythicStationLine &Line) const {
    return GetStation().HasRoomFor(Line.Recipe->RecipeId);
}

FText UMythicStationMenuWidget::GetAcceptLabel() const {
    return IsIn(*TrayList) ? LOCTEXT("Take", "Take") : LOCTEXT("Craft", "Craft");
}

FText UMythicStationMenuWidget::GetInteractLabel() const {
    if (IsIn(*TrayList)) return LOCTEXT("TakeAll", "Take all");
    if (IsIn(*OrderList)) return LOCTEXT("Cancel", "Cancel order");
    const auto *Line = GetSelectedLine();
    return FText::Format(LOCTEXT("CraftAll", "Craft all {0}"), Line ? Line->Affordable : 0);
}

bool UMythicStationMenuWidget::CanAccept() const {
    const auto *Line = GetSelectedLine();
    if (!Line || Line->Order) return false;
    return Line->Stack || (Line->Affordable && HasRoomFor(*Line));
}

bool UMythicStationMenuWidget::CanInteract() const {
    const auto *Line = GetSelectedLine();
    return Line && (Line->Order || (Line->Stack && Tray.Num() > 1) || (Line->Affordable > 1 && HasRoomFor(*Line)));
}

void UMythicStationMenuWidget::Accept() {
    if (!CanAccept()) return;
    const auto *Line = GetSelectedLine();
    if (Line->Stack) {
        Move(*Line->Stack);
    } else {
        GetPatron()->ServerStartCrafting(Line->Recipe->RecipeId, 1);
    }
}

void UMythicStationMenuWidget::Interact() {
    if (!CanInteract()) return;
    const auto *Line = GetSelectedLine();
    if (Line->Order) {
        GetPatron()->ServerCancelCrafting(Line->Order);
    } else if (Line->Stack) {
        TakeAll();
    } else {
        GetPatron()->ServerStartCrafting(Line->Recipe->RecipeId, Line->Affordable);
    }
}

UWidget *UMythicStationMenuWidget::ResumeLine(UListView &List, UMythicStationLine *Line) {
    const int32 Count = List.GetNumItems();
    if (!Count) return nullptr;
    const int32 Index = Line ? FMath::Clamp(Line->Row.Slot, 0, Count - 1) : 0;
    SelectListRow(List, Index);
    return &List;
}

UWidget *UMythicStationMenuWidget::VisitPockets(EUINavigation Direction) {
    if (IsIn(*TrayList) && !Orders.IsEmpty()) return VisitWork(Direction);
    return Super::VisitPockets(Direction);
}

UWidget *UMythicStationMenuWidget::VisitWork(EUINavigation Direction) {
    if (!Orders.IsEmpty()) return ResumeLine(*OrderList, LastOrder);
    return VisitTray(Direction);
}

UWidget *UMythicStationMenuWidget::VisitTray(EUINavigation) {
    return ResumeLine(*TrayList, LastStack);
}

UWidget *UMythicStationMenuWidget::ReturnToRecipe(EUINavigation) {
    if (!RecipeList->GetNumItems()) return CollectionBar->EmptyTarget();
    SelectListRow(*RecipeList, FMath::Max(0, RecipeList->GetIndexForItem(Shown.Get())));
    return RecipeList;
}

void UMythicStationMenuWidget::HandleItemClicked(UObject *Item) {
    if (IsActivated() && CanConfirm() && Item == GetSelectedRow() && CanAccept()) Accept();
}

#undef LOCTEXT_NAMESPACE
