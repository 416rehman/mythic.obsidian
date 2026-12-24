#include "Itemization/Conversion/MythicStationInventory.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GameFramework/Pawn.h"
#include "Itemization/Conversion/ConversionSubsystem.h"
#include "Itemization/Conversion/MythicCraftingOrder.h"
#include "Itemization/Cooking/MythicCookingRecipe.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/Fragments/Passive/PerishableFragment.h"
#include "Itemization/Inventory/Fragments/Passive/YieldQualityFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Net/UnrealNetwork.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Progression/MythicTags_MetaProgression.h"
#include "UI/HUD/MythicHudNotice.h"
#include "Utility/MythicArchive.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Gathering/MythicYieldQuality.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicStationInventory)

#define LOCTEXT_NAMESPACE "MythicStation"

namespace {
const UConversionSubsystem &GetRecipes(const UWorld &World) {
    return *World.GetGameInstance()->GetSubsystem<UConversionSubsystem>();
}

int32 GetCraftingLevel(const AMythicPlayerController &Crafter, const UConversionRecipe &Recipe) {
    const auto *Skills = Crafter.GetProficiencyComponent();
    int32 Level = 0;
    if (Skills && Recipe.CraftingProficiency) Skills->TryGetLevelForDefinition(Recipe.CraftingProficiency, Level);
    return Level;
}

void TrainCrafter(const AMythicPlayerController &Crafter, const UConversionRecipe &Recipe, const FGameplayTagContainer &StationTags,
    float InputQuality) {
    const float Xp = UConversionRecipe::ComputeCraftingXpReward(Recipe.CraftingXpReward, 1, GetCraftingLevel(Crafter, Recipe), Recipe.XpNoGainAtOrAboveLevel);
    auto *Skills = Crafter.GetProficiencyComponent();
    if (Xp <= 0.f || !Skills || !Recipe.CraftingProficiency) return;
    auto Context = StationTags;
    const auto Quality = FMythicYieldQuality::TierFromIndex(FMath::RoundToInt(InputQuality));
    Context.AddTag(FGameplayTag::RequestGameplayTag(FMythicYieldQuality::QualityTagName(Quality)));
    Skills->GrantProficiencyXPWithContext(Recipe.CraftingProficiency, Xp, Context);
}

void VisitItem(FArchive &Ar, FSerializedItemData &Item) {
    FString Class = Item.ItemClass.ToString();
    Ar << Class;
    if (Ar.IsLoading()) Item.ItemClass = FSoftClassPath(Class);
    if (!Ar.IsError()) MythicArchive::VisitBytes(Ar, Item.ByteData);
}
}

void UMythicStationInventory::Equip(const FGameplayTagContainer &InTags, int32 InLevel, int32 InMaxOrders) {
    StationTags = InTags;
    StationLevel = InLevel;
    MaxOrders = InMaxOrders;
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicStationInventory, StationTags, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicStationInventory, MaxOrders, this);
    OnSlotUpdated.AddDynamic(this, &ThisClass::HandleTrayChanged);
}

void UMythicStationInventory::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicStationInventory, StationTags, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicStationInventory, MaxOrders, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicStationInventory, Jobs, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicStationInventory, bTrayFull, Params);
}

void UMythicStationInventory::OnComponentDestroyed(bool bDestroyingHierarchy) {
    UMythicClockSubsystem::CancelHandle(GetWorld(), Alarm);
    Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void UMythicStationInventory::OnRep_Jobs() {
    OnJobsChanged.Broadcast();
}

AMythicPlayerController *UMythicStationInventory::FindCrafter() const {
    return GetWorld()->GetSubsystem<UMythicPlayerRegistrySubsystem>()->GetPlayerControllerForEntity(Holder);
}

AMythicPlayerController *UMythicStationInventory::FindReceiver() const {
    auto *Crafter = FindCrafter();
    const APawn *Body = Crafter ? Crafter->GetPawn() : nullptr;
    const auto *Life = UMythicLifeComponent::FindHealthComponent(Body);
    return IsInReach(Body) && (!Life || !Life->IsDead()) ? Crafter : nullptr;
}

bool UMythicStationInventory::HasRoomFor(const FGameplayTag &RecipeId) const {
    return Jobs.Num() < MaxOrders || (!Jobs.IsEmpty() && Jobs.Last().Recipe == RecipeId);
}

bool UMythicStationInventory::Start(AMythicPlayerController &Crafter, const FGameplayTag &RecipeId, int32 Pieces) {
    const auto &Recipes = GetRecipes(*GetWorld());
    const UConversionRecipe *Recipe = Recipes.GetRecipeById(RecipeId);
    if (!Recipe || Pieces < 1 || IsOwnerMutationFrozen(&Crafter)) return false;

    const auto Pack = FMythicCraftingOrder::FindStacks(Crafter);
    FText Why;
    if (const auto *Experiment = Cast<UMythicCookingRecipe>(Recipe); Experiment && Experiment->bExperimentFallback) {
        const auto *Dish = UMythicCookingRecipe::PickExperimentMatch(Recipes.GetAllRecipes(), StationTags, Pack);
        if (Dish && Dish->PassesDynamicGates(&Crafter, Why) && FMythicCraftingOrder(*Dish, Pack, Pieces).IsCovered()) {
            Dish->GrantDiscovery(&Crafter);
            Recipe = Dish;
        }
    }
    if (!Recipe->IsAvailableTo(Crafter, StationTags, Why) || Pieces > FMythicCraftingOrder::CountAffordable(*Recipe, Pack)) return false;

    const FMythicCraftingOrder Order(*Recipe, Pack, Pieces);
    FMythicCraftingJob Job;
    Job.Recipe = Recipe->RecipeId;
    Job.Ordered = Job.Left = Pieces;
    Job.Seconds = Recipe->Process.Duration;
    Job.BurnSeconds = Order.BurnSeconds;
    Job.Inputs.SnapshotCrafterProficiencyLevel = GetCraftingLevel(Crafter, *Recipe);
    auto *Last = Jobs.IsEmpty() ? nullptr : &Jobs.Last();
    const bool bJoins = Last && Last->Recipe == Job.Recipe && Last->Seconds == Job.Seconds && Last->BurnSeconds == Job.BurnSeconds;
    if ((!bJoins && Jobs.Num() >= MaxOrders) || !TakeInputs(Order, Job)) return false;
    if (bJoins) {
        Join(*Last, MoveTemp(Job));
    } else {
        Job.Number = ++LastNumber;
        Jobs.Add(MoveTemp(Job));
    }
    Settle(FindReceiver());
    return true;
}

bool UMythicStationInventory::TakeInputs(const FMythicCraftingOrder &Order, FMythicCraftingJob &Job) const {
    const double Now = UPerishableFragment::UtcNowSeconds();
    double Quality = 0.;
    int64 Units = 0;
    int32 LowestLevel = MAX_int32;
    for (const auto &Take : Order.Takes) {
        if (IsItemMutationFrozen(Take.Item)) return false;
        const bool bWholeStack = Take.Count == Take.Item->GetStacks();
        auto *Kept = bWholeStack ? Take.Item : Take.Item->CloneForStackSplit(GetOwner(), Take.Count);
        auto &Held = Job.Held.AddDefaulted_GetRef();
        Held.Ingredient = Take.Ingredient;
        Held.Count = Take.Count;
        const bool bSaved = Kept && Held.Item.Capture(*Kept);
        if (Kept && !bWholeStack) Kept->MarkAsGarbage();
        if (!bSaved) return false;
        if (Take.Ingredient == FMythicCraftingOrder::Fuel) continue;

        LowestLevel = FMath::Min(LowestLevel, Take.Item->GetItemLevel());
        Quality += static_cast<double>(FMythicYieldQuality::TierIndex(UYieldQualityFragment::GetTierOfInstance(Take.Item))) * Take.Count;
        Units += Take.Count;
        if (const auto *Food = Take.Item->GetFragment<UPerishableFragment>()) {
            Job.Inputs.SnapshotMinFreshnessFraction = FMath::Min(Job.Inputs.SnapshotMinFreshnessFraction, Food->GetFreshnessFraction(Now));
        }
    }
    if (Units) {
        Job.Inputs.SnapshotInputLevel = LowestLevel;
        Job.Inputs.SnapshotAvgQualityTierValue = static_cast<float>(Quality / Units);
    }
    // Every stack is safe in the order, so nothing can be lost from here on.
    for (const auto &Take : Order.Takes) Take.Item->GetInventoryComponent()->ServerRemoveItem(Take.Item, Take.Count);
    return true;
}

void UMythicStationInventory::Join(FMythicCraftingJob &Job, FMythicCraftingJob &&More) {
    auto &Inputs = Job.Inputs;
    const auto &Added = More.Inputs;
    Inputs.SnapshotInputLevel = FMath::Min(Inputs.SnapshotInputLevel, Added.SnapshotInputLevel);
    Inputs.SnapshotCrafterProficiencyLevel = FMath::Max(Inputs.SnapshotCrafterProficiencyLevel, Added.SnapshotCrafterProficiencyLevel);
    Inputs.SnapshotMinFreshnessFraction = FMath::Min(Inputs.SnapshotMinFreshnessFraction, Added.SnapshotMinFreshnessFraction);
    Inputs.SnapshotAvgQualityTierValue = FMath::Lerp(Inputs.SnapshotAvgQualityTierValue, Added.SnapshotAvgQualityTierValue,
        static_cast<float>(More.Left) / (Job.Left + More.Left));
    Job.Held.Append(MoveTemp(More.Held));
    Job.Ordered += More.Ordered;
    Job.Left += More.Left;
}

void UMythicStationInventory::SpendHeld(FMythicCraftingJob &Job, int32 Ingredient, int64 Units) {
    for (auto Row = Job.Held.CreateIterator(); Row && Units > 0; ++Row) {
        if (Row->Ingredient != Ingredient) continue;
        const int32 Used = static_cast<int32>(FMath::Min<int64>(Row->Count, Units));
        Row->Count -= Used;
        Units -= Used;
        if (!Row->Count) Row.RemoveCurrent();
    }
}

void UMythicStationInventory::ReturnHeld(FMythicCraftingJob &Job, AMythicPlayerController *Receiver) {
    for (const auto &Held : Job.Held) {
        if (auto *Item = Unpack(Held.Item)) {
            Item->SetStackSize(Held.Count);
            Deliver(*Item, Receiver);
        }
    }
    Job.Held.Reset();
}

void UMythicStationInventory::Cancel(int32 Number) {
    auto *Receiver = FindReceiver();
    Settle(Receiver);
    const int32 Index = Jobs.IndexOfByPredicate([Number](const auto &Job) { return Job.Number == Number; });
    if (Index == INDEX_NONE) return;
    auto Job = MoveTemp(Jobs[Index]);
    Jobs.RemoveAt(Index);
    const double Finished = static_cast<double>(Job.Seconds) * (Job.Ordered - Job.Left);
    const double InHand = Job.Started < 0. ? 0. : UMythicClockSubsystem::Now(*GetWorld()) - Job.Started;
    SpendHeld(Job, FMythicCraftingOrder::Fuel,
        FMythicCraftingOrder::CountBurned(Finished + InHand, Job.BurnSeconds) - FMythicCraftingOrder::CountBurned(Finished, Job.BurnSeconds));
    ReturnHeld(Job, Receiver);
    Settle(Receiver);
}

const UConversionRecipe *UMythicStationInventory::Settle(AMythicPlayerController *Receiver) {
    auto *Crafter = FindCrafter();
    if (!Crafter) return nullptr;
    const auto &Recipes = GetRecipes(*GetWorld());
    const double Now = UMythicClockSubsystem::Now(*GetWorld());

    const auto Retried = MoveTemp(Waiting);
    Waiting.Reset();
    for (const auto &Saved : Retried) {
        if (auto *Item = Unpack(Saved)) Deliver(*Item, Receiver);
    }

    const UConversionRecipe *Completed = nullptr;
    double Due = Now;
    while (Waiting.IsEmpty() && !Jobs.IsEmpty()) {
        auto &Job = Jobs[0];
        const auto *Recipe = Recipes.GetRecipeById(Job.Recipe);
        if (Recipe) {
            if (Job.Started < 0. || Job.Started > Now) Job.Started = Now;
            Due = Job.Started + Job.Seconds;
            if (Due > Now) break;
            bool bHandedOver = true;
            for (auto *Item : FinishPiece(Job, *Recipe, Due, *Crafter)) bHandedOver &= Deliver(*Item, Receiver);
            Job.Started = Due;
            if (--Job.Left > 0) continue;
            if (!bHandedOver) Completed = Recipe;
        }
        // An order whose recipe was removed from the game gives its materials back.
        auto Ended = MoveTemp(Job);
        Jobs.RemoveAt(0);
        ReturnHeld(Ended, Receiver);
        if (!Jobs.IsEmpty()) Jobs[0].Started = Ended.Started;
    }

    bTrayFull = !Waiting.IsEmpty();
    if (bTrayFull && !Jobs.IsEmpty()) Jobs[0].Started = -1.;
    if (bTrayFull || Jobs.IsEmpty()) {
        UMythicClockSubsystem::CancelHandle(GetWorld(), Alarm);
    } else {
        SetAlarm(Due);
    }
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicStationInventory, Jobs, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicStationInventory, bTrayFull, this);
    OnJobsChanged.Broadcast();
    return Completed;
}

TArray<UMythicItemInstance *> UMythicStationInventory::FinishPiece(FMythicCraftingJob &Job, const UConversionRecipe &Recipe, double Time,
    AMythicPlayerController &Crafter) const {
    auto Inputs = Job.Inputs;
    Inputs.InstigatorController = &Crafter;
    Inputs.Rolls = FRandomStream(HashCombine(HashCombine(GetTypeHash(Holder), GetTypeHash(Time)), HashCombine(Job.Number, Job.Left)));

    TArray<UMythicItemInstance *> Made;
    int32 Created = 0;
    auto *Loot = GetWorld()->GetSubsystem<UMythicLootManagerSubsystem>();
    const auto Transformed = Recipe.FindTransformedInputs();
    for (int32 Index = 0; Index < Recipe.Products.Num(); ++Index) {
        const auto &Product = Recipe.Products[Index];
        if (Product.Mode == EConversionProductMode::Transform) {
            const int32 Ingredient = Transformed[Index];
            if (auto *Item = TransformHeld(Job, Ingredient, Recipe.Inputs[Ingredient].RequiredAmount, Product, Crafter)) Made.Add(Item);
            continue;
        }
        if (!MythicCombat::RollSucceeds(Product.Probability, Inputs.Rolls.FRand())) continue;
        auto *Definition = Product.ItemDefinition.Get();
        const int32 Level = Product.LevelMode == EProductLevelMode::ProficiencyScaled
            ? UConversionRecipe::ComputeProficiencyScaledLevel(Inputs.SnapshotCrafterProficiencyLevel, Product.FixedLevel, Product.ProficiencyLevelBonus, Product.MaxProductLevel)
            : UConversionRecipe::ResolveProductLevel(Product.LevelMode, Inputs.SnapshotInputLevel, StationLevel, Product.FixedLevel);
        if (auto *Item = Loot->Create(Definition, Product.Quantity, nullptr, Level)) {
            Created += Item->GetStacks();
            Made.Add(Item);
        }
    }
    for (auto *Item : Made) Recipe.PostProcessProduct(Item, Inputs);

    for (int32 Index = 0; Index < Recipe.Inputs.Num(); ++Index) {
        const auto &Input = Recipe.Inputs[Index];
        if (Input.bConsumed && !Transformed.Contains(Index)) SpendHeld(Job, Index, Input.RequiredAmount);
    }
    const double Before = static_cast<double>(Job.Seconds) * (Job.Ordered - Job.Left);
    SpendHeld(Job, FMythicCraftingOrder::Fuel,
        FMythicCraftingOrder::CountBurned(Before + Job.Seconds, Job.BurnSeconds) - FMythicCraftingOrder::CountBurned(Before, Job.BurnSeconds));

    const auto *State = Crafter.GetPlayerState<AMythicPlayerState>();
    auto *Ledger = State ? State->GetStatLedgerComponent() : nullptr;
    // Changing an item that already existed is not a craft.
    if (Ledger && Created) Ledger->RecordStat(STAT_ITEM_CRAFTED, Created);
    TrainCrafter(Crafter, Recipe, StationTags, Inputs.SnapshotAvgQualityTierValue);
    return Made;
}

UMythicItemInstance *UMythicStationInventory::TransformHeld(FMythicCraftingJob &Job, int32 Ingredient, int32 Units,
    const FConversionProduct &Product, AMythicPlayerController &Crafter) const {
    const auto *Held = Job.Held.FindByPredicate([Ingredient](const auto &Row) { return Row.Ingredient == Ingredient; });
    auto *Item = Held ? Unpack(Held->Item) : nullptr;
    if (!Item) return nullptr;
    if (Held->Count > Units) {
        // The rest of the stack belongs to later pieces, so this one becomes an item of its own.
        auto *Whole = Item;
        Item = Whole->CloneForStackSplit(GetOwner(), Units);
        Whole->Destroy();
        if (!Item) return nullptr;
        Item->SetOwner(GetOwner());
    } else {
        Item->SetStackSize(Held->Count);
    }
    SpendHeld(Job, Ingredient, Units);
    Item->ServerApplyTransform(Product.NewItemType, Product.TagsToAdd, Product.TagsToRemove, Product.TransformToDefinition.Get());
    auto *Durability = const_cast<UDurabilityFragment *>(Item->GetFragment<UDurabilityFragment>());
    if (Product.bRepairToFull && Durability) {
        const bool bWasBroken = Durability->IsBroken();
        Durability->ServerRepairFull();
        if (bWasBroken) Crafter.ClientNotifyItemDurability(Item->GetItemDefinition()->Name, EMythicItemDurabilityBeat::Repaired);
    }
    return Item;
}

UMythicItemInstance *UMythicStationInventory::Unpack(const FSerializedItemData &Saved) const {
    TStrongObjectPtr<UMythicItemInstance> Item;
    if (!Saved.Stage(GetOwner(), INDEX_NONE, Item)) return nullptr;
    Item->SetOwner(GetOwner());
    return Item.Get();
}

bool UMythicStationInventory::Deliver(UMythicItemInstance &Item, AMythicPlayerController *Receiver) {
    const auto *Definition = Item.GetItemDefinition();
    const int32 Count = Item.GetStacks();
    int32 Placed = 0;
    if (auto *Pack = Receiver ? Receiver->GetInventoryForItemInstance(&Item) : nullptr) {
        Placed = Pack->AddToAnySlot(&Item);
        Pack->NotifyOwnerItemAcquired(Definition, Placed);
    }
    if (Placed == Count) return true;
    if (Placed + AddToAnySlot(&Item) < Count) {
        Waiting.AddDefaulted_GetRef().Capture(Item);
        Item.Destroy();
    }
    return false;
}

void UMythicStationInventory::SetAlarm(double WorldTime) {
    UMythicClockSubsystem::CancelHandle(GetWorld(), Alarm);
    Alarm = GetWorld()->GetSubsystem<UMythicClockSubsystem>()->ScheduleAt(WorldTime, FSimpleDelegate::CreateUObject(this, &ThisClass::HandleAlarm));
}

void UMythicStationInventory::HandleAlarm() {
    Alarm = 0;
    const bool bWasFull = bTrayFull;
    const auto *Completed = Settle(FindReceiver());
    if (auto *Crafter = FindCrafter(); Crafter && !IsOpen()) {
        FMythicHudNotice Notice;
        Notice.Kind = EMythicNoticeKind::Status;
        if (bTrayFull && !bWasFull) {
            Notice.Text = LOCTEXT("TrayFull", "Your tray is full");
            Notice.Detail = FText::Format(LOCTEXT("TrayFullDetail", "Work at the {0} has stopped until you make room."), GetPlaceName());
            Crafter->ClientRaiseHudNotice(Notice);
        } else if (Completed) {
            const auto *Product = Completed->Products.IsEmpty() ? nullptr : Completed->Products[0].GetDefinition();
            Notice.Text = FText::Format(LOCTEXT("Finished", "Finished: {0}"), Product ? Product->Name : Completed->DisplayName);
            Notice.Detail = FText::Format(LOCTEXT("FinishedDetail", "It is in your tray at the {0}."), GetPlaceName());
            Crafter->ClientRaiseHudNotice(Notice);
        }
    }
    PutAwayIfUnused();
}

void UMythicStationInventory::HandleTrayChanged(int32) {
    // The transfer that made room has to end first.
    if (!Waiting.IsEmpty()) SetAlarm(UMythicClockSubsystem::Now(*GetWorld()));
}

void UMythicStationInventory::CatchUp() {
    // What was finished while the player was away waits in the tray.
    Settle(nullptr);
}

void UMythicStationInventory::SerializeMemory(FArchive &Ar) {
    if (Ar.IsSaving() && Jobs.IsEmpty() && Waiting.IsEmpty()) return;
    // The shortest item is the lengths of its class and its bytes.
    constexpr int64 ItemBytes = 2 * sizeof(int32);
    MythicArchive::VisitRows(Ar, Waiting, ItemBytes, [&Ar](FSerializedItemData &Item) { VisitItem(Ar, Item); });
    if (Ar.IsError()) return;
    constexpr int64 JobBytes = 7 * sizeof(int32) + 4 * sizeof(float) + sizeof(double);
    MythicArchive::VisitRows(Ar, Jobs, JobBytes, [&Ar](FMythicCraftingJob &Job) {
        Ar << Job.Number << Job.Recipe << Job.Ordered << Job.Left << Job.Started << Job.Seconds << Job.BurnSeconds;
        Ar << Job.Inputs.SnapshotInputLevel << Job.Inputs.SnapshotCrafterProficiencyLevel;
        Ar << Job.Inputs.SnapshotAvgQualityTierValue << Job.Inputs.SnapshotMinFreshnessFraction;
        const bool bValid = Job.Left > 0 && Job.Left <= Job.Ordered && FMath::IsFinite(Job.Started)
            && FMath::IsFinite(Job.Seconds) && Job.Seconds >= 0.f && FMath::IsFinite(Job.BurnSeconds) && Job.BurnSeconds >= 0.f;
        if (!bValid) Ar.SetError();
        if (Ar.IsError()) return;
        MythicArchive::VisitRows(Ar, Job.Held, ItemBytes + 2 * sizeof(int32), [&Ar](FMythicHeldInput &Held) {
            Ar << Held.Ingredient << Held.Count;
            if (Held.Count < 1) Ar.SetError();
            if (!Ar.IsError()) VisitItem(Ar, Held.Item);
        });
    });
    if (Ar.IsLoading()) {
        bTrayFull = !Waiting.IsEmpty();
        for (const auto &Job : Jobs) LastNumber = FMath::Max(LastNumber, Job.Number);
    }
}

#undef LOCTEXT_NAMESPACE
