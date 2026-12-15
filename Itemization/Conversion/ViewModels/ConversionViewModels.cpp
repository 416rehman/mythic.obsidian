#include "ConversionViewModels.h"

#include "TimerManager.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "Itemization/Conversion/ConversionRecipe.h"
#include "Itemization/Conversion/ConversionStationComponent.h"
#include "Itemization/Conversion/ConversionSubsystem.h"
#include "Itemization/Conversion/MythicConversionStation.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Player/MythicPlayerController.h"

namespace {
    UTexture2D *LoadIcon(const TSoftObjectPtr<UTexture2D> &Ref) {
        return Ref.IsNull() ? nullptr : Ref.LoadSynchronous();
    }

    FText StationNameFromTag(const FGameplayTag &Tag) {
        const FString Full = Tag.GetTagName().ToString();
        FString Leaf = Full;
        int32 LastDot = INDEX_NONE;
        if (Full.FindLastChar(TEXT('.'), LastDot)) {
            Leaf = Full.Mid(LastDot + 1);
        }

        FString Words;
        Words.Reserve(Leaf.Len() + 4);
        for (int32 i = 0; i < Leaf.Len(); ++i) {
            const TCHAR C = Leaf[i];
            if (i > 0 && FChar::IsUpper(C) && !FChar::IsUpper(Leaf[i - 1])) {
                Words.AppendChar(TEXT(' '));
            }
            Words.AppendChar(C);
        }
        return FText::FromString(Words);
    }

    UTexture2D *FirstProductIcon(const UConversionRecipe *Recipe) {
        if (!Recipe) {
            return nullptr;
        }
        for (const FConversionProduct &P : Recipe->Products) {
            if (P.Mode == EConversionProductMode::Create && !P.ItemDefinition.IsNull()) {
                if (UItemDefinition *Def = P.ItemDefinition.LoadSynchronous()) {
                    return LoadIcon(Def->Icon2d);
                }
            }
        }
        return LoadIcon(Recipe->Icon);
    }

    FText StallReasonToText(EConversionStallReason Reason) {
        switch (Reason) {
        case EConversionStallReason::NoFuel:
            return NSLOCTEXT("Conversion", "StallNoFuel", "Out of fuel");
        case EConversionStallReason::OutputFull:
            return NSLOCTEXT("Conversion", "StallOutputFull", "Output full");
        case EConversionStallReason::MissingInput:
            return NSLOCTEXT("Conversion", "StallInput", "Missing input");
        case EConversionStallReason::MissingCatalyst:
            return NSLOCTEXT("Conversion", "StallCatalyst", "Missing tool");
        case EConversionStallReason::NotLoaded:
            return NSLOCTEXT("Conversion", "StallLoading", "Loading...");
        default:
            return FText::GetEmpty();
        }
    }

    void GatherProviderInstances(AActor *Interactor, TArray<UMythicItemInstance *> &Out) {
        if (IInventoryProviderInterface *Prov = Cast<IInventoryProviderInterface>(Interactor)) {
            for (UMythicInventoryComponent *Inv : Prov->GetInventoryView()) {
                if (!Inv) {
                    continue;
                }
                for (const FMythicInventorySlotEntry &Slot : Inv->GetAllSlots()) {
                    if (Slot.SlottedItemInstance) {
                        Out.Add(Slot.SlottedItemInstance);
                    }
                }
            }
        }
    }
}

void UConversionIngredientVM::SetIcon(UTexture2D *In) { if (UE_MVVM_SET_PROPERTY_VALUE(Icon, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Icon); } }
void UConversionIngredientVM::SetHaveCount(int32 In) { if (UE_MVVM_SET_PROPERTY_VALUE(HaveCount, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(HaveCount); } }
void UConversionIngredientVM::SetNeedCount(int32 In) { if (UE_MVVM_SET_PROPERTY_VALUE(NeedCount, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(NeedCount); } }
void UConversionIngredientVM::SetSufficient(bool In) { if (UE_MVVM_SET_PROPERTY_VALUE(Sufficient, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Sufficient); } }
void UConversionIngredientVM::SetConsumed(bool In) { if (UE_MVVM_SET_PROPERTY_VALUE(Consumed, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Consumed); } }

void UConversionIngredientVM::SetTooltipName(FText In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(TooltipName, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(TooltipName); }
}

void UConversionIngredientVM::SetHaveNeedRichText(FText In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(HaveNeedRichText, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(HaveNeedRichText); }
}

void UConversionOutputVM::SetIcon(UTexture2D *In) { if (UE_MVVM_SET_PROPERTY_VALUE(Icon, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Icon); } }
void UConversionOutputVM::SetQuantity(int32 In) { if (UE_MVVM_SET_PROPERTY_VALUE(Quantity, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Quantity); } }
void UConversionOutputVM::SetChanceText(FText In) { if (UE_MVVM_SET_PROPERTY_VALUE(ChanceText, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(ChanceText); } }

void UConversionOutputVM::SetPreservesAffixes(bool In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(PreservesAffixes, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(PreservesAffixes); }
}

void UConversionOutputVM::SetTooltipName(FText In) { if (UE_MVVM_SET_PROPERTY_VALUE(TooltipName, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(TooltipName); } }

void UConversionRecipeVM::SetRecipeId(FGameplayTag In) { if (UE_MVVM_SET_PROPERTY_VALUE(RecipeId, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(RecipeId); } }
void UConversionRecipeVM::SetDisplayName(FText In) { if (UE_MVVM_SET_PROPERTY_VALUE(DisplayName, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(DisplayName); } }

void UConversionRecipeVM::SetResultIcon(UTexture2D *In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(ResultIcon, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(ResultIcon); }
}

void UConversionRecipeVM::SetCanCraft(bool In) { if (UE_MVVM_SET_PROPERTY_VALUE(CanCraft, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(CanCraft); } }

void UConversionRecipeVM::SetIsLockedByTag(bool In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(IsLockedByTag, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(IsLockedByTag); }
}

void UConversionRecipeVM::SetReasonItCant(FText In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(ReasonItCant, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(ReasonItCant); }
}

void UConversionRecipeVM::SetTimePerBatchSeconds(float In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(TimePerBatchSeconds, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(TimePerBatchSeconds); }
}

void UConversionRecipeVM::SetIngredients(TArray<TObjectPtr<UConversionIngredientVM>> In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(Ingredients, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Ingredients); }
}

void UConversionRecipeVM::SetOutputs(TArray<TObjectPtr<UConversionOutputVM>> In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(Outputs, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Outputs); }
}

void UConversionRecipeVM::Initialize(UConversionRecipe &Recipe, UConversionStationComponent &Component, AActor *Interactor) {
    Source = &Recipe;
    SetRecipeId(Recipe.RecipeId);
    SetDisplayName(Recipe.DisplayName);
    SetResultIcon(FirstProductIcon(&Recipe));
    SetTimePerBatchSeconds(Recipe.Process.Duration);

    FText Reason;
    const bool bEligible = Component.EvaluateEligibility(&Recipe, Interactor, Reason);
    SetIsLockedByTag(!bEligible);
    SetReasonItCant(Reason);

    TArray<TObjectPtr<UConversionIngredientVM>> IngVMs;
    for (const FConversionIngredient &Ing : Recipe.Inputs) {
        UConversionIngredientVM *VM = NewObject<UConversionIngredientVM>(this);
        VM->SetNeedCount(Ing.RequiredAmount);
        VM->SetConsumed(Ing.bConsumed);
        if (Ing.MatchMode == EConversionMatchMode::ExactItem && !Ing.ExactItem.IsNull()) {
            if (UItemDefinition *Def = Ing.ExactItem.LoadSynchronous()) {
                VM->SetIcon(LoadIcon(Def->Icon2d));
                VM->SetTooltipName(Def->Name);
            }
        }
        IngVMs.Add(VM);
    }
    SetIngredients(MoveTemp(IngVMs));

    TArray<TObjectPtr<UConversionOutputVM>> OutVMs;
    for (const FConversionProduct &P : Recipe.Products) {
        UConversionOutputVM *VM = NewObject<UConversionOutputVM>(this);
        VM->SetQuantity(P.Mode == EConversionProductMode::Create ? P.Quantity : 1);
        VM->SetPreservesAffixes(P.Mode == EConversionProductMode::Transform);
        if (P.Probability < 1.f) {
            VM->SetChanceText(FText::FromString(FString::Printf(TEXT("~%.0f%%"), P.Probability * 100.f)));
        }
        if (P.Mode == EConversionProductMode::Create && !P.ItemDefinition.IsNull()) {
            if (UItemDefinition *Def = P.ItemDefinition.LoadSynchronous()) {
                VM->SetIcon(LoadIcon(Def->Icon2d));
                VM->SetTooltipName(Def->Name);
            }
        }
        OutVMs.Add(VM);
    }
    SetOutputs(MoveTemp(OutVMs));
}

void UConversionRecipeVM::RefreshCounts(TConstArrayView<UMythicItemInstance *> Owned) {
    bool bAllSufficient = true;
    for (int32 Index = 0; Index < Ingredients.Num(); ++Index) {
        const auto &Ing = Source->Inputs[Index];
        auto *VM = Ingredients[Index].Get();
        int32 Have = 0;
        for (UMythicItemInstance *I : Owned) {
            if (I && Ing.MatchesInstance(I)) {
                Have += I->GetStacks();
            }
        }
        bAllSufficient &= Have >= Ing.RequiredAmount;
        if (Have == VM->GetHaveCount() && !VM->GetHaveNeedRichText().IsEmpty()) continue;
        VM->SetHaveCount(Have);
        VM->SetSufficient(Have >= Ing.RequiredAmount);

        FString ColorTag = (Have >= Ing.RequiredAmount) ? TEXT("Pos") : TEXT("Neg");
        FText RichText = FText::FromString(FString::Printf(TEXT("<%s>%d</> / %d"), *ColorTag, Have, Ing.RequiredAmount));
        VM->SetHaveNeedRichText(RichText);
    }
    SetCanCraft(!GetIsLockedByTag() && bAllSufficient);
}

void UConversionJobVM::SetJobId(int32 In) { if (UE_MVVM_SET_PROPERTY_VALUE(JobId, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(JobId); } }
void UConversionJobVM::SetDisplayName(FText In) { if (UE_MVVM_SET_PROPERTY_VALUE(DisplayName, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(DisplayName); } }
void UConversionJobVM::SetResultIcon(UTexture2D *In) { if (UE_MVVM_SET_PROPERTY_VALUE(ResultIcon, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(ResultIcon); } }
void UConversionJobVM::SetBatchText(FText In) { if (UE_MVVM_SET_PROPERTY_VALUE(BatchText, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(BatchText); } }
void UConversionJobVM::SetProgress(float In) { if (UE_MVVM_SET_PROPERTY_VALUE(Progress, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Progress); } }

void UConversionJobVM::SetTimeRemainingText(FText In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(TimeRemainingText, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(TimeRemainingText); }
}

void UConversionJobVM::SetIsActive(bool In) { if (UE_MVVM_SET_PROPERTY_VALUE(IsActive, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(IsActive); } }
void UConversionJobVM::SetIsStalled(bool In) { if (UE_MVVM_SET_PROPERTY_VALUE(IsStalled, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(IsStalled); } }

void UConversionJobVM::SetStallReasonText(FText In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(StallReasonText, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(StallReasonText); }
}

void UConversionJobVM::SetCanCancel(bool In) { if (UE_MVVM_SET_PROPERTY_VALUE(CanCancel, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(CanCancel); } }

void UConversionJobVM::RefreshFromEntry(const FConversionJobEntry &Entry, UConversionSubsystem *Subsystem, bool bOwnedByViewer) {
    SetJobId(Entry.JobId);

    UConversionRecipe *Recipe = Subsystem ? Subsystem->GetRecipeById(Entry.RecipeId) : nullptr;
    if (!Recipe) {
        SetDisplayName(NSLOCTEXT("Conversion", "Loading", "Loading..."));
    }
    else {
        SetDisplayName(Recipe->DisplayName);
        SetResultIcon(FirstProductIcon(Recipe));
    }

    SetBatchText(Entry.Quantity == 0
        ? NSLOCTEXT("Conversion", "Auto", "Auto")
        : FText::FromString(FString::Printf(TEXT("x%d"), Entry.Quantity)));
    SetIsActive(Entry.State == EConversionJobState::Processing);
    SetIsStalled(Entry.State == EConversionJobState::Stalled);
    SetStallReasonText(StallReasonToText(Entry.StallReason));
    SetCanCancel(bOwnedByViewer);

    StartServerTime = Entry.CycleStartServerTime;
    EndServerTime = Entry.CycleStartServerTime + Entry.CycleDuration;
}

void UConversionJobVM::TickProgress(double NowServerTime) {
    if (IsStalled) {
        return;
    }
    if (EndServerTime - StartServerTime <= UE_KINDA_SMALL_NUMBER) {
        SetProgress(1.f);
        return;
    }
    const double Alpha = (NowServerTime - StartServerTime) / (EndServerTime - StartServerTime);
    SetProgress((float)FMath::Clamp(Alpha, 0.0, 1.0));

    const double Remaining = FMath::Max(0.0, EndServerTime - NowServerTime);
    SetTimeRemainingText(FText::FromString(FString::Printf(TEXT("%.0fs"), Remaining)));
}

void UConversionStationVM::SetStationName(FText In) { if (UE_MVVM_SET_PROPERTY_VALUE(StationName, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(StationName); } }
void UConversionStationVM::SetUsesFuel(bool In) { if (UE_MVVM_SET_PROPERTY_VALUE(UsesFuel, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(UsesFuel); } }

void UConversionStationVM::SetFuelFraction(float In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(FuelFraction, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(FuelFraction); }
}

void UConversionStationVM::SetIsLit(bool In) { if (UE_MVVM_SET_PROPERTY_VALUE(IsLit, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(IsLit); } }
void UConversionStationVM::SetAutoRepeat(bool In) { if (UE_MVVM_SET_PROPERTY_VALUE(AutoRepeat, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(AutoRepeat); } }

void UConversionStationVM::SetSelectedRecipeId(FGameplayTag In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(SelectedRecipeId, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(SelectedRecipeId); }
}

void UConversionStationVM::SetSelectedBatchCount(int32 In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(SelectedBatchCount, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(SelectedBatchCount); }
}

void UConversionStationVM::SetRecipes(TArray<TObjectPtr<UConversionRecipeVM>> In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(Recipes, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Recipes); }
}

void UConversionStationVM::SetJobs(TArray<TObjectPtr<UConversionJobVM>> In) {
    if (UE_MVVM_SET_PROPERTY_VALUE(Jobs, In)) { UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Jobs); }
}

void UConversionStationVM::InitializeForStation(UConversionStationComponent *Component, AController *Interactor) {
    Close();
    StationComponent = Component;
    InteractorController = Interactor;
    if (auto *Provider = Cast<IInventoryProviderInterface>(Interactor)) {
        for (auto *Inventory : Provider->GetInventoryView()) {
            if (Inventory) Inventory->OnSlotUpdated.AddUniqueDynamic(this, &ThisClass::HandleSlotUpdated);
        }
    }

    if (Component && Component->GetWorld() && Component->GetWorld()->GetGameInstance()) {
        Subsystem = Component->GetWorld()->GetGameInstance()->GetSubsystem<UConversionSubsystem>();
    }

    if (Component) {
        Component->OnJobsChanged.AddDynamic(this, &UConversionStationVM::HandleJobsChanged);
        Component->OnFuelChanged.AddDynamic(this, &UConversionStationVM::HandleFuelChanged);

        FGameplayTag FirstTag;
        for (const FGameplayTag &T : Component->GetStationTags()) {
            FirstTag = T;
            break;
        }
        if (FirstTag.IsValid()) {
            SetStationName(StationNameFromTag(FirstTag));
        }
    }

    if (Subsystem.IsValid() && !Subsystem->AreRecipesReady()) {
        Subsystem->OnRecipesReady.AddUObject(this, &UConversionStationVM::HandleRecipesReady);
    }
    else {
        RebuildRecipes();
    }

    RebuildJobs();
    HandleFuelChanged();
}

void UConversionStationVM::HandleSlotUpdated(int32 Index) {
    if (StationComponent.IsValid() && !PendingCounts.IsValid()) {
        PendingCounts = StationComponent->GetWorld()->GetTimerManager().SetTimerForNextTick(this, &ThisClass::RefreshCounts);
    }
}

void UConversionStationVM::RefreshCounts() {
    PendingCounts.Invalidate();
    TArray<UMythicItemInstance *> Owned;
    GatherProviderInstances(InteractorController.Get(), Owned);
    for (auto &Recipe : Recipes) {
        Recipe->RefreshCounts(Owned);
    }
    OnSelectionChanged.ExecuteIfBound();
}

void UConversionStationVM::HandleRecipesReady() {
    RebuildRecipes();
}

void UConversionStationVM::RebuildRecipes() {
    UConversionStationComponent *Component = StationComponent.Get();
    if (!Component || !Subsystem.IsValid()) {
        return;
    }

    UAbilitySystemComponent *ASC = nullptr;
    if (IInventoryProviderInterface *Prov = Cast<IInventoryProviderInterface>(InteractorController.Get())) {
        ASC = Prov->GetSchematicsASC();
    }

    TArray<UConversionRecipe *> Found;
    Subsystem->GetRecipesForStation(Component->GetStationTags(), ASC, Found);

    FGameplayTagContainer InteractorOwned;
    if (ASC) {
        ASC->GetOwnedGameplayTags(InteractorOwned);
    }

    bool bAnyFuel = false;
    TArray<UMythicItemInstance *> Owned;
    GatherProviderInstances(InteractorController.Get(), Owned);
    TArray<TObjectPtr<UConversionRecipeVM>> VMs;
    VMs.Reserve(Found.Num());
    for (UConversionRecipe *R : Found) {
        if (!R) {
            continue;
        }
        if (!R->IsVisibleTo(InteractorOwned)) {
            continue;
        }
        UConversionRecipeVM *VM = NewObject<UConversionRecipeVM>(this);
        VM->Initialize(*R, *Component, InteractorController.Get());
        VM->RefreshCounts(Owned);
        VMs.Add(VM);
        bAnyFuel |= R->Process.bRequiresFuel;
    }
    // Sort once on opening. Spending materials must not move the row out from under the player.
    VMs.Sort([](const UConversionRecipeVM &A, const UConversionRecipeVM &B) {
        if (A.GetCanCraft() != B.GetCanCraft()) return A.GetCanCraft();
        if (A.GetIsLockedByTag() != B.GetIsLockedByTag()) return !A.GetIsLockedByTag();
        return A.GetDisplayName().CompareTo(B.GetDisplayName()) < 0;
    });
    SetRecipes(MoveTemp(VMs));
    SetUsesFuel(bAnyFuel);
    OnSelectionChanged.ExecuteIfBound();
}

void UConversionStationVM::RebuildJobs() {
    UConversionStationComponent *Component = StationComponent.Get();
    if (!Component) {
        return;
    }

    TArray<TObjectPtr<UConversionJobVM>> VMs;
    for (const FConversionJobEntry &Entry : Component->GetJobs().GetItems()) {
        UConversionJobVM *VM = NewObject<UConversionJobVM>(this);
        VM->RefreshFromEntry(Entry, Subsystem.Get(), Entry.Quantity != 0);
        VMs.Add(VM);
    }
    SetJobs(MoveTemp(VMs));
    const bool bRunning = Jobs.ContainsByPredicate([](const auto &Job) { return Job->GetIsActive(); });
    if (bRunning && !TickerHandle.IsValid()) {
        TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &ThisClass::TickProgress));
    } else if (!bRunning && TickerHandle.IsValid()) {
        FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
        TickerHandle.Reset();
    }

    const TArray<FConversionJobEntry> &Items = Component->GetJobs().GetItems();
    SetAutoRepeat(Items.Num() > 0 && Items[0].Quantity == 0);
}

void UConversionStationVM::HandleJobsChanged() {
    RebuildJobs();
}

void UConversionStationVM::HandleFuelChanged() {
    UConversionStationComponent *Component = StationComponent.Get();
    if (!Component) {
        return;
    }
    const FConversionFuelState &Fuel = Component->GetFuelState();
    SetIsLit(Fuel.bBurning);
    SetFuelFraction(Fuel.CapacityHintSeconds > 0.f ? FMath::Clamp(Fuel.BufferedBurnSeconds / Fuel.CapacityHintSeconds, 0.f, 1.f) : 0.f);
}

bool UConversionStationVM::TickProgress(float DeltaTime) {
    UConversionStationComponent *Component = StationComponent.Get();
    if (!Component || !Component->GetWorld()) {
        return true;
    }
    const AGameStateBase *GS = Component->GetWorld()->GetGameState();
    if (!GS) {
        return true;
    }
    const double Now = GS->GetServerWorldTimeSeconds();
    for (const TObjectPtr<UConversionJobVM> &JobVM : Jobs) {
        if (JobVM && JobVM->GetIsActive()) {
            JobVM->TickProgress(Now);
        }
    }
    return true;
}

void UConversionStationVM::SelectRecipe(FGameplayTag RecipeId) {
    SetSelectedRecipeId(RecipeId);
    OnSelectionChanged.ExecuteIfBound();
}

void UConversionStationVM::SetBatchCount(int32 Count) {
    SetSelectedBatchCount(FMath::Clamp(Count, 1, 999));
}

void UConversionStationVM::RequestStartSelected() {
    UConversionStationComponent *Component = StationComponent.Get();
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(InteractorController.Get());
    if (!Component || !PC || !SelectedRecipeId.IsValid()) {
        return;
    }
    if (AMythicConversionStation *Station = Cast<AMythicConversionStation>(Component->GetOwner())) {
        PC->ServerConversionRequestStart(Station, SelectedRecipeId, FMath::Max(1, SelectedBatchCount));
    }
}

void UConversionStationVM::RequestCancelJob(int32 InJobId) {
    UConversionStationComponent *Component = StationComponent.Get();
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(InteractorController.Get());
    if (!Component || !PC) {
        return;
    }
    if (AMythicConversionStation *Station = Cast<AMythicConversionStation>(Component->GetOwner())) {
        PC->ServerConversionCancelJob(Station, InJobId);
    }
}

void UConversionStationVM::RequestSetAutoRepeat(bool bRepeat) {
    SetAutoRepeat(bRepeat);
    UConversionStationComponent *Component = StationComponent.Get();
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(InteractorController.Get());
    if (!Component || !PC) {
        return;
    }
    if (AMythicConversionStation *Station = Cast<AMythicConversionStation>(Component->GetOwner())) {
        PC->ServerConversionSetAutoRepeat(Station, bRepeat);
    }
}

void UConversionStationVM::Close() {
    OnSelectionChanged.Unbind();
    if (auto *Provider = Cast<IInventoryProviderInterface>(InteractorController.Get())) {
        for (auto *Inventory : Provider->GetInventoryView()) {
            if (Inventory) Inventory->OnSlotUpdated.RemoveDynamic(this, &ThisClass::HandleSlotUpdated);
        }
    }
    InteractorController.Reset();
    if (TickerHandle.IsValid()) {
        FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
        TickerHandle.Reset();
    }
    if (UConversionStationComponent *Component = StationComponent.Get()) {
        if (UWorld *World = Component->GetWorld()) World->GetTimerManager().ClearTimer(PendingCounts);
        Component->OnJobsChanged.RemoveDynamic(this, &UConversionStationVM::HandleJobsChanged);
        Component->OnFuelChanged.RemoveDynamic(this, &UConversionStationVM::HandleFuelChanged);
    }
    if (Subsystem.IsValid()) {
        Subsystem->OnRecipesReady.RemoveAll(this);
    }
    StationComponent.Reset();
    Subsystem.Reset();
}

void UConversionStationVM::BeginDestroy() {
    Close();
    Super::BeginDestroy();
}
