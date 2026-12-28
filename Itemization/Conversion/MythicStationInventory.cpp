#include "Itemization/Conversion/MythicStationInventory.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"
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
#include "Progression/MythicTags_MetaProgression.h"
#include "Utility/MythicArchive.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Gathering/MythicYieldQuality.h"
#include "Stats/MythicTags_Stats.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicStationInventory)

#define LOCTEXT_NAMESPACE "MythicStation"

namespace {
const UConversionSubsystem &GetRecipes(const UWorld &World) {
    return *World.GetGameInstance()->GetSubsystem<UConversionSubsystem>();
}

void TrainCrafter(FMythicParticipant &Crafter, const UConversionRecipe &Recipe, const FGameplayTagContainer &StationTags,
    float InputQuality) {
    const int32 Level = Crafter.GetLevel(Recipe.CraftingProficiency);
    const float Xp = UConversionRecipe::ComputeCraftingXpReward(Recipe.CraftingXpReward, 1, Level, Recipe.XpNoGainAtOrAboveLevel);
    if (Xp <= 0.f || !Recipe.CraftingProficiency) return;
    auto Context = StationTags;
    const auto Quality = FMythicYieldQuality::TierFromIndex(FMath::RoundToInt(InputQuality));
    Context.AddTag(FGameplayTag::RequestGameplayTag(FMythicYieldQuality::QualityTagName(Quality)));
    Crafter.Learn(Recipe.CraftingProficiency, Xp, Context);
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

TUniquePtr<FMythicParticipant> UMythicStationInventory::FindCrafter() const {
    return FMythicParticipant::Find(*GetWorld(), Holder);
}

TUniquePtr<FMythicParticipant> UMythicStationInventory::FindReceiver() const {
    auto Crafter = FindCrafter();
    return Crafter && IsInReach(Crafter->GetLocation()) ? MoveTemp(Crafter) : nullptr;
}

bool UMythicStationInventory::HasRoomFor(const FGameplayTag &RecipeId) const {
    return Jobs.Num() < MaxOrders || (!Jobs.IsEmpty() && Jobs.Last().Recipe == RecipeId);
}

bool UMythicStationInventory::Begin(FMythicParticipant &User, const FMythicActionChoice &Choice) {
    return Start(User, Choice.Way, 1);
}

bool UMythicStationInventory::Start(FMythicParticipant &Crafter, const FGameplayTag &RecipeId, int32 Pieces) {
    const auto &World = *GetWorld();
    const auto &Recipes = GetRecipes(World);
    const UConversionRecipe *Recipe = Recipes.GetRecipeById(RecipeId);
    if (!Recipe || Pieces < 1) return false;

    const auto Known = Crafter.GetTraits();
    const auto *Experiment = Cast<UMythicCookingRecipe>(Recipe);
    const UMythicCookingRecipe *Discovery = nullptr;
    auto *Last = Jobs.IsEmpty() ? nullptr : &Jobs.Last();
    bool bJoins = false;
    FMythicCraftingJob Job;
    const bool bPaid = Crafter.Spend([&](TConstArrayView<UMythicItemInstance *> Pack, TArray<FMythicSpentItem> &Spent) {
        FText Why;
        if (Experiment && Experiment->bExperimentFallback) {
            const auto *Dish = UMythicCookingRecipe::PickExperimentMatch(Recipes.GetAllRecipes(), StationTags, Pack);
            if (Dish && Dish->PassesDynamicGates(World, Why) && FMythicCraftingOrder(*Dish, Pack, Pieces).IsCovered()) Recipe = Discovery = Dish;
        }
        // Whoever finds a dish by trying does not have to know it first.
        if (!Discovery && !Recipe->IsAvailableTo(Known, World, StationTags, Why)) return false;
        if (Pieces > FMythicCraftingOrder::CountAffordable(*Recipe, Pack)) return false;
        const FMythicCraftingOrder Order(*Recipe, Pack, Pieces);
        Job.Recipe = Recipe->RecipeId;
        Job.Ordered = Job.Left = Pieces;
        Job.Seconds = Recipe->Process.Duration;
        Job.BurnSeconds = Order.BurnSeconds;
        Job.Inputs.SnapshotCrafterProficiencyLevel = Crafter.GetLevel(Recipe->CraftingProficiency);
        bJoins = Last && Last->Recipe == Job.Recipe && Last->Seconds == Job.Seconds && Last->BurnSeconds == Job.BurnSeconds;
        return (bJoins || Jobs.Num() < MaxOrders) && TakeInputs(Order, Job, Spent);
    });
    if (!bPaid) return false;
    if (Discovery) Crafter.LearnRecipe(*Discovery);
    if (bJoins) {
        Join(*Last, MoveTemp(Job));
    } else {
        Job.Number = ++LastNumber;
        Jobs.Add(MoveTemp(Job));
    }
    Settle(FindReceiver().Get());
    return true;
}

bool UMythicStationInventory::TakeInputs(const FMythicCraftingOrder &Order, FMythicCraftingJob &Job,
    TArray<FMythicSpentItem> &Spent) const {
    const double Now = UPerishableFragment::UtcNowSeconds();
    double Quality = 0.;
    int64 Units = 0;
    int32 LowestLevel = MAX_int32;
    for (const auto &Take : Order.Takes) {
        if (IsItemMutationFrozen(Take.Item)) return false;
        auto &Held = Job.Held.AddDefaulted_GetRef();
        Held.Ingredient = Take.Ingredient;
        Held.Count = Take.Count;
        if (!Held.Item.CapturePart(*Take.Item, Take.Count)) return false;
        Spent.Add({Take.Item, Take.Count});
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

void UMythicStationInventory::ReturnHeld(FMythicCraftingJob &Job, FMythicParticipant *Receiver) {
    for (const auto &Held : Job.Held) {
        if (auto *Item = Unpack(Held.Item)) {
            Item->SetStackSize(Held.Count);
            Deliver(*Item, Receiver);
        }
    }
    Job.Held.Reset();
}

void UMythicStationInventory::Cancel(int32 Number) {
    const auto Receiver = FindReceiver();
    Settle(Receiver.Get());
    const int32 Index = Jobs.IndexOfByPredicate([Number](const auto &Job) { return Job.Number == Number; });
    if (Index == INDEX_NONE) return;
    auto Job = MoveTemp(Jobs[Index]);
    Jobs.RemoveAt(Index);
    const double Finished = static_cast<double>(Job.Seconds) * (Job.Ordered - Job.Left);
    const double InHand = Job.Started < 0. ? 0. : UMythicClockSubsystem::Now(*GetWorld()) - Job.Started;
    SpendHeld(Job, FMythicCraftingOrder::Fuel,
        FMythicCraftingOrder::CountBurned(Finished + InHand, Job.BurnSeconds) - FMythicCraftingOrder::CountBurned(Finished, Job.BurnSeconds));
    ReturnHeld(Job, Receiver.Get());
    Settle(Receiver.Get());
}

const UConversionRecipe *UMythicStationInventory::Settle(FMythicParticipant *Receiver) {
    const auto Crafter = FindCrafter();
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
    FMythicParticipant &Crafter) const {
    auto Inputs = Job.Inputs;
    Inputs.Crafter = &Crafter;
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

    // Changing an item that already existed is not a craft.
    if (Created) Crafter.Record(STAT_ITEM_CRAFTED, Created);
    TrainCrafter(Crafter, Recipe, StationTags, Inputs.SnapshotAvgQualityTierValue);
    return Made;
}

UMythicItemInstance *UMythicStationInventory::TransformHeld(FMythicCraftingJob &Job, int32 Ingredient, int32 Units,
    const FConversionProduct &Product, FMythicParticipant &Crafter) const {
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
        if (bWasBroken) Crafter.Tell(FText::Format(LOCTEXT("Repaired", "{0} repaired"), Item->GetItemDefinition()->Name), EMythicNews::Progress);
    }
    return Item;
}

UMythicItemInstance *UMythicStationInventory::Unpack(const FSerializedItemData &Saved) const {
    TStrongObjectPtr<UMythicItemInstance> Item;
    if (!Saved.Stage(GetOwner(), INDEX_NONE, Item)) return nullptr;
    Item->SetOwner(GetOwner());
    return Item.Get();
}

bool UMythicStationInventory::Deliver(UMythicItemInstance &Item, FMythicParticipant *Receiver) {
    const int32 Count = Item.GetStacks();
    const int32 Placed = Receiver ? Receiver->Keep(Item) : 0;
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
    const auto *Completed = Settle(FindReceiver().Get());
    if (const auto Crafter = FindCrafter(); Crafter && !IsOpen()) {
        if (bTrayFull && !bWasFull) {
            Crafter->Tell(LOCTEXT("TrayFull", "Your tray is full"), EMythicNews::Report,
                FText::Format(LOCTEXT("TrayFullDetail", "Work at the {0} has stopped until you make room."), GetPlaceName()), &GetLocation());
        } else if (Completed) {
            const auto *Product = Completed->Products.IsEmpty() ? nullptr : Completed->Products[0].GetDefinition();
            Crafter->Tell(FText::Format(LOCTEXT("ProductReady", "{0} ready"), Product ? Product->Name : Completed->DisplayName), EMythicNews::Report,
                FText::Format(LOCTEXT("CollectProduct", "Collect at the {0}"), GetPlaceName()), &GetLocation());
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
    MythicArchive::VisitRows(Ar, Waiting, ItemBytes, [&Ar](FSerializedItemData &Item) { Item.Visit(Ar); });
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
            if (!Ar.IsError()) Held.Item.Visit(Ar);
        });
    });
    if (Ar.IsLoading()) {
        bTrayFull = !Waiting.IsEmpty();
        for (const auto &Job : Jobs) LastNumber = FMath::Max(LastNumber, Job.Number);
    }
}

#undef LOCTEXT_NAMESPACE
