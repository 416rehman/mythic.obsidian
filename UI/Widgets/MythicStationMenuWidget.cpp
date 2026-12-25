#include "UI/Widgets/MythicStationMenuWidget.h"

#include "Components/DynamicEntryBox.h"
#include "Components/Image.h"
#include "Components/ListView.h"
#include "Components/TextBlock.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "GAS/MythicTagComponent.h"
#include "Itemization/Conversion/ConversionRecipe.h"
#include "Itemization/Conversion/ConversionSubsystem.h"
#include "Itemization/Conversion/MythicCraftingOrder.h"
#include "Itemization/Conversion/MythicStationInventory.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Player/MythicPlayerController.h"
#include "TimerManager.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicBarWidget.h"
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
    Img_Icon->SetBrushFromTexture(Row.Icon);
    Img_Icon->SetVisibility(Row.Icon ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Txt_Name->SetText(Row.Name);
    Txt_Name->SetColorAndOpacity(Row.NameColor);
    Txt_Detail->SetText(Row.Detail);
    Txt_Detail->SetColorAndOpacity(Row.DetailColor);
    Bar_Progress->SetVisibility(Row.Progress < 0.f ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    Bar_Progress->SetPercent(Row.Progress);
}

void UMythicStationRowWidget::NativeOnListItemObjectSet(UObject *ListItemObject) {
    IUserObjectListEntry::NativeOnListItemObjectSet(ListItemObject);
    Show(CastChecked<UMythicStationLine>(ListItemObject)->Row);
}

void UMythicStationMenuWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    TrayList->OnItemClicked().AddUObject(this, &ThisClass::HandleItemClicked);
    // Whoever comes back for finished goods starts on them.
    SetLists({TrayList, RecipeList, OrderList});
    // The other lists are short, so most recipes have nothing at their own height to move to.
    FCustomWidgetNavigationDelegate Beside;
    Beside.BindDynamic(this, &ThisClass::FindListBesideRecipes);
    RecipeList->SetNavigationRuleCustom(EUINavigation::Right, Beside);
}

void UMythicStationMenuWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    if (!GetContainer()) return;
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
    Super::NativeOnDeactivated();
}

const UMythicStationInventory &UMythicStationMenuWidget::GetStation() const {
    return *CastChecked<UMythicStationInventory>(GetContainer());
}

const UMythicStationLine *UMythicStationMenuWidget::GetSelectedLine() const {
    return Cast<UMythicStationLine>(GetSelectedRow());
}

void UMythicStationMenuWidget::Refresh() {
    Txt_StationName->SetText(GetStation().GetPlaceName());
    if (Recipes.IsEmpty()) {
        ListRecipes();
    } else {
        const auto Pack = FMythicCraftingOrder::FindStacks(*GetPatron());
        for (UMythicStationLine *Line : Recipes) CountPieces(*Line, Pack);
    }
    ListOrders();
    ListTray();
    ShowRows(*RecipeList, *Txt_RecipesEmpty, Recipes);
    ShowRows(*OrderList, *Txt_OrdersEmpty, Orders);
    ShowRows(*TrayList, *Txt_TrayEmpty, Tray);
    for (const UListView *List : {RecipeList.Get(), OrderList.Get(), TrayList.Get()}) RedrawLines(*List);
    ShowSelection();
}

void UMythicStationMenuWidget::ListRecipes() {
    TArray<UConversionRecipe *> Offered;
    GetGameInstance()->GetSubsystem<UConversionSubsystem>()->GetRecipesForStation(GetStation().GetStationTags(), Offered);
    const auto Pack = FMythicCraftingOrder::FindStacks(*GetPatron());
    for (const UConversionRecipe *Recipe : Offered) {
        auto *Line = NewObject<UMythicStationLine>(this);
        Line->Recipe = Recipe;
        Line->Row.Name = Recipe->DisplayName;
        auto Icon = Recipe->Icon;
        for (int32 Index = 0; Icon.IsNull() && Index < Recipe->Products.Num(); ++Index) {
            if (const auto *Product = Recipe->Products[Index].GetDefinition()) Icon = Product->Icon2d;
        }
        Line->Row.Icon = Icon.LoadSynchronous();
        CountPieces(*Line, Pack);
        Recipes.Add(Line);
    }
    Recipes.Sort([](const UMythicStationLine &A, const UMythicStationLine &B) {
        const auto Rank = [](const UMythicStationLine &Line) { return Line.Affordable ? 0 : Line.Lock.IsEmpty() ? 1 : 2; };
        return Rank(A) != Rank(B) ? Rank(A) < Rank(B) : A.Row.Name.CompareTo(B.Row.Name) < 0;
    });
}

void UMythicStationMenuWidget::CountPieces(UMythicStationLine &Line, TConstArrayView<UMythicItemInstance *> Pack) const {
    Line.Lock = FText::GetEmpty();
    const bool bAvailable = Line.Recipe->IsAvailableTo(
        UMythicTagComponent::Read(GetPatron()->GetSchematicsASC()), *GetWorld(), GetStation().GetStationTags(), Line.Lock);
    Line.Affordable = bAvailable ? FMythicCraftingOrder::CountAffordable(*Line.Recipe, Pack) : 0;
    const auto &Style = FMythicUIStyle::Get();
    Line.Row.NameColor = Line.Affordable ? Style.Ink : Style.InkLabel;
    Line.Row.Detail = Line.Affordable ? FText::Format(LOCTEXT("Pieces", "×{0}"), Line.Affordable)
        : bAvailable ? FText::GetEmpty() : LOCTEXT("Locked", "Locked");
    Line.Row.DetailColor = Style.InkSubtle;
}

void UMythicStationMenuWidget::ListOrders() {
    const auto &Station = GetStation();
    const auto Previous = MoveTemp(Orders);
    Orders.Reset();
    for (const FMythicCraftingJob &Job : Station.GetJobs()) {
        // A row keeps its object, so the selected order stays selected when an earlier one is done.
        const auto *Kept = Previous.FindByPredicate([&Job](const auto &Line) { return Line->Order == Job.Number; });
        UMythicStationLine *Line = Kept ? Kept->Get() : NewObject<UMythicStationLine>(this);
        Line->Order = Job.Number;
        ShowOrder(*Line, Job, Orders.IsEmpty());
        Orders.Add(Line);
    }
    auto &Timers = GetWorld()->GetTimerManager();
    if (Orders.IsEmpty() || Orders[0]->Row.Progress < 0.f) {
        Timers.ClearTimer(ProgressTimer);
    } else if (!Timers.IsTimerActive(ProgressTimer)) {
        Timers.SetTimer(ProgressTimer, this, &ThisClass::ShowProgress, ProgressInterval, true);
    }
}

void UMythicStationMenuWidget::ShowOrder(UMythicStationLine &Line, const FMythicCraftingJob &Job, bool bFirst) const {
    const auto &Style = FMythicUIStyle::Get();
    const auto *Known = Recipes.FindByPredicate([&Job](const auto &Offer) { return Offer->Recipe->RecipeId == Job.Recipe; });
    if (Known) {
        Line.Row.Icon = (*Known)->Row.Icon;
        Line.Row.Name = (*Known)->Row.Name;
    }
    Line.Row.NameColor = Style.Ink;
    Line.Row.DetailColor = Style.InkSubtle;
    const bool bRunning = Job.Started >= 0.;
    const double Worked = bRunning ? FMath::Clamp(UMythicClockSubsystem::Now(*GetWorld()) - Job.Started, 0., Job.Seconds) : 0.;
    Line.Row.Progress = bRunning && Job.Seconds > 0.f ? static_cast<float>(Worked / Job.Seconds) : -1.f;
    if (bFirst && GetStation().IsTrayFull()) {
        Line.Row.Detail = LOCTEXT("NoRoom", "Waiting for room");
        Line.Row.DetailColor = Style.Negative;
        return;
    }
    const FText Time = DescribeSeconds(static_cast<double>(Job.Seconds) * Job.Left - Worked);
    Line.Row.Detail = Job.Left > 1 ? FText::Format(LOCTEXT("OrderLeft", "{0} left, {1}"), Job.Left, Time) : Time;
}

void UMythicStationMenuWidget::ShowProgress() {
    const auto Jobs = GetContainer() ? GetStation().GetJobs() : TConstArrayView<FMythicCraftingJob>();
    if (Jobs.IsEmpty() || Orders.IsEmpty() || Orders[0]->Order != Jobs[0].Number) return;
    ShowOrder(*Orders[0], Jobs[0], true);
    if (auto *Row = OrderList->GetEntryWidgetFromItem<UMythicStationRowWidget>(Orders[0])) Row->Show(Orders[0]->Row);
}

void UMythicStationMenuWidget::ListTray() {
    TArray<UItemSlotVM *> Stacks;
    CollectStacks(GetContainer(), Stacks);
    const auto Previous = MoveTemp(Tray);
    Tray.Reset();
    for (UItemSlotVM *Stack : Stacks) {
        const auto *Kept = Previous.FindByPredicate([Stack](const auto &Line) { return Line->Stack == Stack; });
        UMythicStationLine *Line = Kept ? Kept->Get() : NewObject<UMythicStationLine>(this);
        Line->Stack = Stack;
        Line->Row.Icon = Stack->GetIcon();
        Line->Row.Name = Stack->GetItemName();
        Line->Row.NameColor = UItemDefinition::GetRarityColor(Stack->GetRarity());
        Line->Row.Detail = Stack->GetQuantityText();
        Line->Row.DetailColor = FMythicUIStyle::Get().InkSubtle;
        Tray.Add(Line);
    }
}

void UMythicStationMenuWidget::ShowDetails() {
    const auto *Selected = GetSelectedLine();
    if (Selected && Selected->Recipe) Shown = Selected;
    if (!Shown && !Recipes.IsEmpty()) Shown = Recipes[0];
    if (!Shown) return;

    const auto &Recipe = *Shown->Recipe;
    Txt_RecipeName->SetText(Shown->Row.Name);
    const FText Time = Recipe.Process.Duration > 0.f
        ? FText::Format(LOCTEXT("TimeEach", "{0} each"), DescribeSeconds(Recipe.Process.Duration)) : LOCTEXT("AtOnce", "Made at once");
    const FText Products = DescribeProducts(Recipe);
    Txt_RecipeFacts->SetText(Products.IsEmpty() ? Time : FText::Format(LOCTEXT("Facts", "Makes {0}. {1}"), Products, Time));

    const auto &Style = FMythicUIStyle::Get();
    const FMythicCraftingOrder Order(Recipe, FMythicCraftingOrder::FindStacks(*GetPatron()), 1);
    IngredientBox->Reset();
    for (int32 Index = 0; Index < Order.Needs.Num(); ++Index) {
        const auto &Need = Order.Needs[Index];
        const auto *Exact = Need.What->ExactItem.Get();
        FMythicStationRow Row;
        Row.Icon = Exact ? Exact->Icon2d.LoadSynchronous() : nullptr;
        Row.Name = Exact ? Exact->Name : Need.What->Name;
        if (Index == Recipe.Inputs.Num()) {
            Row.Name = FText::Format(LOCTEXT("Fuel", "{0} (fuel)"), Row.Name);
        } else if (!Need.What->bConsumed) {
            Row.Name = FText::Format(LOCTEXT("Tool", "{0} (kept)"), Row.Name);
        }
        Row.NameColor = Style.Ink;
        Row.Detail = FText::Format(LOCTEXT("HaveNeed", "{0} / {1}"), Need.Have, Need.Need);
        Row.DetailColor = Need.Have >= Need.Need ? Style.Positive : Style.Negative;
        IngredientBox->CreateEntry<UMythicStationRowWidget>()->Show(Row);
    }

    FText Lacking = Shown->Lock;
    if (Lacking.IsEmpty() && !Shown->Affordable) Lacking = LOCTEXT("Materials", "You do not have all the materials.");
    else if (Lacking.IsEmpty() && !HasRoomFor(*Shown)) Lacking = LOCTEXT("Orders", "Wait for an order to finish, or cancel one.");
    Txt_Lacking->SetText(Lacking);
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
    return Line && (Line->Order || Line->Stack || (Line->Affordable > 1 && HasRoomFor(*Line)));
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

UWidget *UMythicStationMenuWidget::FindListBesideRecipes(EUINavigation) {
    if (!Orders.IsEmpty()) return OrderList;
    return Tray.IsEmpty() ? nullptr : TrayList;
}

void UMythicStationMenuWidget::HandleItemClicked(UObject *Item) {
    if (const auto *Line = Cast<UMythicStationLine>(Item); Line && Line->Stack) Move(*Line->Stack);
}

#undef LOCTEXT_NAMESPACE
