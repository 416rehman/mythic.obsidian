#include "ItemizationSubsystem.h"

#include "Engine/World.h"
#include "Mythic.h"
#include "Inventory/ItemDefinition.h"
#include "Inventory/Fragments/Passive/CraftableFragment.h"
#include "Inventory/Fragments/Passive/HarvestToolFragment.h"
#include "World/Harvesting/MythicHarvestToolTypeDefinition.h"
#include "Inventory/MythicItemFactorySubsystem.h"
#include "System/MythicAssetManager.h"

void UItemizationSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Collection.InitializeDependency<UMythicItemFactorySubsystem>();
    Super::Initialize(Collection);

    UE_LOG(Myth, Log, TEXT("Caching item defs"));
    check(UMythicAssetManager::IsInitialized());

    UMythicAssetManager &AssetManager = UMythicAssetManager::Get();

    AssetManager.GetPrimaryAssetIdList(UMythicAssetManager::ItemDefinitionType, this->AllItemDefIds);

    TArray<FSoftObjectPath> Paths;
    AssetManager.GetPrimaryAssetPathList(UMythicAssetManager::ItemDefinitionType, Paths);
    if (Paths.IsEmpty()) {
        OnAllItemDefsLoaded();
        return;
    }
    DefinitionLoad = AssetManager.GetStreamableManager().RequestAsyncLoad(Paths,
        FStreamableDelegate::CreateUObject(this, &UItemizationSubsystem::OnAllItemDefsLoaded));

    UE_LOG(Myth, Log, TEXT("Waiting for item defs to load"));
}

void UItemizationSubsystem::OnAllItemDefsLoaded() {
    UE_LOG(Myth, Log, TEXT("Item defs loaded - first pass"));
    UMythicAssetManager &AssetManager = UMythicAssetManager::Get();

    CachedItemDefs.Reset();
    CachedCraftableItems.Reset();
    CachedCraftableItemsByType.Reset();

    TSet<FSoftObjectPath> RequiredItemAssets;

    for (const FPrimaryAssetId &AssetId : AllItemDefIds) {
        auto UObject = AssetManager.GetPrimaryAssetObject(AssetId);
        if (!UObject) {
            UE_LOG(Myth, Warning, TEXT("Failed to load item for identifier %s!"), *AssetId.ToString());
            continue;
        }

        auto ItemDef = Cast<UItemDefinition>(UObject);
        if (!IsValid(ItemDef)) {
            UE_LOG(Myth, Warning, TEXT("Loaded item for identifier %s is not an item definition!"), *AssetId.ToString());
            continue;
        }

        CachedItemDefs.Add(ItemDef);
        if (const auto *Tool = UHarvestToolFragment::FindOnDefinition(ItemDef); Tool && Tool->ToolType) {
            const auto &Swing = Tool->ToolType->HarvestMontage;
            if (!Swing.IsNull()) RequiredItemAssets.Add(Swing.ToSoftObjectPath());
        }

        auto CraftableFragment = UCraftableFragment::GetCraftableFragmentFromDefinition(ItemDef);
        if (CraftableFragment) {
            CachedCraftableItems.Add(ItemDef);
            CachedCraftableItemsByType.FindOrAdd(ItemDef->ItemType).Add(ItemDef);

            for (const auto &Requirement : CraftableFragment->CraftingRequirements) {
                if (!Requirement.RequiredItem.IsNull() && !Requirement.RequiredItem.IsValid()) {
                    RequiredItemAssets.Add(Requirement.RequiredItem.ToSoftObjectPath());
                }
            }
        }
    }

    BeginCreationClosurePrewarm();

    if (RequiredItemAssets.Num() > 0) {
        UE_LOG(Myth, Log, TEXT("Loading %d additional tool and crafting assets"), RequiredItemAssets.Num());

        RequirementLoad = AssetManager.GetStreamableManager().RequestAsyncLoad(RequiredItemAssets.Array(),
            FStreamableDelegate::CreateUObject(this, &UItemizationSubsystem::OnItemRequirementsLoaded));
    }
    else {
        ProcessCraftingRequirements();
    }
}

void UItemizationSubsystem::BeginCreationClosurePrewarm() {
    bCreationClosurePrewarmComplete = false;
    FailedCreationClosureCount = 0;
    PendingCreationClosureCount = CachedItemDefs.Num();

    UGameInstance *GameInstance = GetGameInstance();
    UMythicItemFactorySubsystem *Factory = GameInstance
        ? GameInstance->GetSubsystem<UMythicItemFactorySubsystem>() : nullptr;

    if (!Factory) {
        const UWorld *World = GetWorld();
        const bool bAuthoritativeWorld = World && World->GetNetMode() < NM_Client;
        FailedCreationClosureCount = bAuthoritativeWorld ? PendingCreationClosureCount : 0;
        PendingCreationClosureCount = 0;
        bCreationClosurePrewarmComplete = true;
        if (bAuthoritativeWorld) {
            UE_LOG(Myth, Error,
                   TEXT("Itemization: item factory unavailable; %d creation closure(s) could not be prewarmed."),
                   FailedCreationClosureCount);
        }
        CreationClosuresPrewarmed.Broadcast(FailedCreationClosureCount == 0, FailedCreationClosureCount);
        return;
    }

    if (PendingCreationClosureCount == 0) {
        bCreationClosurePrewarmComplete = true;
        CreationClosuresPrewarmed.Broadcast(true, 0);
        return;
    }

    TWeakObjectPtr<UItemizationSubsystem> WeakThis(this);
    for (UItemDefinition *ItemDefinition : CachedItemDefs) {
        const FPrimaryAssetId DefinitionId = ItemDefinition
            ? ItemDefinition->GetPrimaryAssetId() : FPrimaryAssetId();
        if (!ItemDefinition) {
            OnCreationClosurePrewarmComplete(DefinitionId, false);
            continue;
        }
        Factory->RequestItemDefinitionReadyAsync(
            ItemDefinition,
            FOnMythicItemDefinitionReady::CreateLambda(
                [WeakThis, DefinitionId](const bool bSuccess) {
                    if (WeakThis.IsValid()) {
                        WeakThis->OnCreationClosurePrewarmComplete(DefinitionId, bSuccess);
                    }
                }));
    }
}

void UItemizationSubsystem::OnCreationClosurePrewarmComplete(
    const FPrimaryAssetId ItemDefinitionId, const bool bSuccess) {
    if (bCreationClosurePrewarmComplete || PendingCreationClosureCount <= 0) {
        return;
    }
    if (!bSuccess) {
        ++FailedCreationClosureCount;
        UE_LOG(Myth, Error, TEXT("Itemization: exact creation closure failed to prewarm for %s."),
               *ItemDefinitionId.ToString());
    }
    --PendingCreationClosureCount;
    if (PendingCreationClosureCount > 0) {
        return;
    }

    bCreationClosurePrewarmComplete = true;
    if (FailedCreationClosureCount == 0) {
        UE_LOG(Myth, Log, TEXT("Itemization: creation-closure prewarm finished for %d definitions."),
               CachedItemDefs.Num());
    }
    else {
        UE_LOG(Myth, Error,
               TEXT("Itemization: creation-closure prewarm finished for %d definitions (%d failed)."),
               CachedItemDefs.Num(), FailedCreationClosureCount);
    }
    CreationClosuresPrewarmed.Broadcast(FailedCreationClosureCount == 0, FailedCreationClosureCount);
}

void UItemizationSubsystem::OnItemRequirementsLoaded() {
    UE_LOG(Myth, Log, TEXT("Tool and crafting assets loaded"));
    ProcessCraftingRequirements();
}

void UItemizationSubsystem::ProcessCraftingRequirements() {
    CraftingIngredientsIds.Reset();

    for (UItemDefinition *ItemDef : CachedItemDefs) {
        for (int32 i = 0; i < ItemDef->Fragments.Num(); i++) {
            if (!ItemDef->Fragments[i]) {
                continue;
            }

            if (auto CraftableFragment = Cast<UCraftableFragment>(ItemDef->Fragments[i])) {
                for (const auto &Requirement : CraftableFragment->CraftingRequirements) {
                    UItemDefinition *RequirementItem = Requirement.RequiredItem.Get();
                    if (!RequirementItem) {
                        UE_LOG(Myth, Error, TEXT("Item %s has an unloaded/invalid requirement: %s"),
                               *ItemDef->GetName(), *Requirement.RequiredItem.ToString());
                        continue;
                    }

                    CraftingIngredientsIds.Add(RequirementItem->GetPrimaryAssetId());
                }
            }
        }
    }

    UE_LOG(Myth, Log, TEXT("Itemization subsystem fully initialized - Cached %d item defs, %d crafting ingredients"),
           CachedItemDefs.Num(), CraftingIngredientsIds.Num());
}

void UItemizationSubsystem::Deinitialize() {
    CreationClosuresPrewarmed.Clear();
    PendingCreationClosureCount = 0;
    FailedCreationClosureCount = 0;
    bCreationClosurePrewarmComplete = false;
    if (DefinitionLoad) {
        DefinitionLoad->CancelHandle();
        DefinitionLoad.Reset();
    }
    if (RequirementLoad) {
        RequirementLoad->CancelHandle();
        RequirementLoad.Reset();
    }
    CachedItemDefs.Reset();
    CachedCraftableItems.Reset();
    CachedCraftableItemsByType.Reset();
    CraftingIngredientsIds.Reset();
    Super::Deinitialize();
}

bool UItemizationSubsystem::IsCraftingIngredient(UItemDefinition *Item) const {
    if (!Item) {
        return false;
    }
    return CraftingIngredientsIds.Contains(Item->GetPrimaryAssetId());
}

UItemDefinition *UItemizationSubsystem::GetItemDefinition(FPrimaryAssetId ItemId) const {
    if (!ItemId.IsValid()) {
        return nullptr;
    }

    auto ItemDef = CachedItemDefs.FindByPredicate([ItemId](const UItemDefinition *Item) {
        return Item && Item->GetPrimaryAssetId() == ItemId;
    });

    if (ItemDef) {
        return *ItemDef;
    }

    UE_LOG(Myth, Log, TEXT("Item def not found in cache, trying to load it: %s"), *ItemId.ToString());

    UMythicAssetManager &AssetManager = UMythicAssetManager::Get();
    auto ItemObject = AssetManager.GetPrimaryAssetObject(ItemId);
    if (!ItemObject) {
        UE_LOG(Myth, Warning, TEXT("Failed to load item for identifier %s!"), *ItemId.ToString());
        return nullptr;
    }

    auto LoadedItemDef = Cast<UItemDefinition>(ItemObject);
    if (!LoadedItemDef) {
        UE_LOG(Myth, Warning, TEXT("Object for identifier %s is not an ItemDefinition!"), *ItemId.ToString());
        return nullptr;
    }

    return LoadedItemDef;
}

void UItemizationSubsystem::GetCraftableItemsByType(FGameplayTag ItemType, TArray<UItemDefinition *> &OutItems) const {
    OutItems.Reset();

    if (const auto *Items = CachedCraftableItemsByType.Find(ItemType)) {
        OutItems = *Items;
    }
}
