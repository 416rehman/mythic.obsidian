#include "MythicLootManagerSubsystem.h"

#include "Player/MythicPlayerController.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameState.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Loot/MythicWorldItems.h"
#include "Itemization/MythicLootSettings.h"
#include "Rewards/LootReward.h"
#include "Mythic/Itemization/Inventory/MythicInventoryComponent.h"

UMythicItemInstance *UMythicLootManagerSubsystem::Create(UItemDefinition *item_def, int32 quantity_if_stackable, AController *TargetRecipient, int32 level) {
    if (!item_def) {
        UE_LOG(Myth, Warning, TEXT("Item definition is null"));
        return nullptr;
    }

    AActor *ItemOwner = nullptr;
    if (TargetRecipient) {
        ItemOwner = TargetRecipient;
    }
    else {
        auto GameMode = GetWorld()->GetAuthGameMode();
        if (!GameMode) {
            UE_LOG(Myth, Warning, TEXT("GameMode is null. GameMode is only available on the server."));
            return nullptr;
        }
        ItemOwner = GameMode->GameState;
    }
    if (!ItemOwner) {
        UE_LOG(Myth, Warning, TEXT("Failed to resolve authoritative owner for item %s"), *item_def->GetName());
        return nullptr;
    }

    auto *Factory = UGameInstance::GetSubsystem<UMythicItemFactorySubsystem>(GetWorld()->GetGameInstance());
    if (!Factory) {
        UE_LOG(Myth, Error, TEXT("Item factory is unavailable; item %s was not created"), *item_def->GetName());
        return nullptr;
    }

    FMythicCreateItemRequest Request;
    Request.ItemDefinition = item_def;
    Request.Quantity = FMath::Max(1, quantity_if_stackable);
    Request.ItemLevel = FMath::Max(1, level);
    Request.OwningActor = ItemOwner;
    FMythicCreateItemResult Result = Factory->CreateItemReady(Request);
    if (!Result.IsSuccess()) {
        UE_LOG(Myth, Warning, TEXT("Item %s creation failed closed (%s, status %d)"),
               *item_def->GetName(), *Result.DiagnosticCode.ToString(), static_cast<int32>(Result.Status));
        if (Result.Status == EMythicCreateItemStatus::NotReady) {
            // This synchronous compatibility API never blocks. It starts the exact closure prewarm so a deliberate
            // retry can succeed; new reward/loot flows should call UMythicItemFactorySubsystem::CreateItemAsync.
            Factory->RequestItemDefinitionReadyAsync(item_def, FOnMythicItemDefinitionReady());
        }
        return nullptr;
    }

    return Result.Item;
}

bool UMythicLootManagerSubsystem::CreateAndSpawn(UItemDefinition *item_def, const FVector &location, AController *TargetRecipient, int32 level,
                                                 int32 quantity_if_stackable) {
    auto *Items = UMythicWorldItems::Find(GetWorld());
    auto *Item = Items ? Create(item_def, quantity_if_stackable, TargetRecipient, level) : nullptr;
    if (!Item) return false;
    const bool bDropped = Items->Drop(*Item, location, TargetRecipient).IsValid();
    Item->Destroy();
    return bDropped;
}

EMythicItemDelivery UMythicLootManagerSubsystem::CreateAndGive(UItemDefinition *ItemDef, int32 QtyIfStackable,
        TScriptInterface<IInventoryProviderInterface> InventoryProvider, AController *TargetRecipient, int32 Lvl) {
    if (!InventoryProvider) {
        UE_LOG(Myth, Warning, TEXT("InventoryProvider is null"));
        return EMythicItemDelivery::Refused;
    }
    if (!ItemDef) {
        UE_LOG(Myth, Warning, TEXT("Item definition is null"));
        return EMythicItemDelivery::Refused;
    }

    // Level 0 is the documented sentinel every reward path passes: "the recipient's own level". Nothing ever
    // implemented it, so quest, dialogue and achievement rewards rolled level-0 items that no affix tier
    // accepts. Resolved here, at the one entry every giver funnels through.
    if (Lvl <= 0) {
        const AMythicPlayerController *RecipientPC = Cast<AMythicPlayerController>(TargetRecipient);
        Lvl = RecipientPC ? FMath::Max(1, RecipientPC->GetPlayerLevel()) : 1;
    }

    auto Inventory = InventoryProvider.GetInterface()->GetInventoryForItemDefinition(ItemDef);
    if (!Inventory) {
        UE_LOG(Myth, Warning, TEXT("InventoryProvider does not have an inventory for item definition %s"), *ItemDef->GetName());
        return EMythicItemDelivery::Refused;
    }

    UMythicItemInstance *ItemInstance = Create(ItemDef, QtyIfStackable, TargetRecipient, Lvl);
    if (!ItemInstance) {
        return EMythicItemDelivery::Refused;
    }

    return Inventory->AddItem(ItemInstance, TargetRecipient);
}

void UMythicLootManagerSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);

    const UMythicLootSettings &Settings = UMythicLootSettings::Get();
    if (!Settings.GlobalLootTable.IsNull()) {
        GlobalLootTable = Settings.GlobalLootTable.LoadSynchronous();
    }
}
