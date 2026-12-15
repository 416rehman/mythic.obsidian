#include "MythicLootManagerSubsystem.h"

#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Interaction/MythicInteractionComponent.h"
#include "../Loot/MythicWorldItem.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameState.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicLootSettings.h"
#include "Rewards/LootReward.h"
#include "Mythic/Itemization/Inventory/MythicInventoryComponent.h"
#include "NiagaraComponent.h"
#include "GameFramework/PlayerController.h"
#include "Sound/SoundBase.h"
#include "TimerManager.h"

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

AMythicWorldItem *UMythicLootManagerSubsystem::CreateAndSpawn(UItemDefinition *item_def, const FVector &location, AController *TargetRecipient, int32 level = 0,
                                                              int32 quantity_if_stackable = 1, float radius = 100.0f) {
    if (auto item_instance = Create(item_def, quantity_if_stackable, TargetRecipient, level)) {
        return Spawn(item_instance, location, radius, TargetRecipient);
    }

    return nullptr;
}


AMythicWorldItem *UMythicLootManagerSubsystem::CreateAndGive(UItemDefinition *ItemDef, int32 QtyIfStackable, TScriptInterface<IInventoryProviderInterface> InventoryProvider,
                                                             AController *TargetRecipient, int32 Lvl) {
    if (!InventoryProvider) {
        UE_LOG(Myth, Warning, TEXT("InventoryProvider is null"));
        return nullptr;
    }
    if (!ItemDef) {
        UE_LOG(Myth, Warning, TEXT("Item definition is null"));
        return nullptr;
    }
    if (!DefaultWorldItemClass) {
        UE_LOG(Myth, Warning, TEXT("Default world item class is not configured in UMythicLootSettings."));
        return nullptr;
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
        return nullptr;
    }

    UMythicItemInstance *ItemInstance = Create(ItemDef, QtyIfStackable, TargetRecipient, Lvl);
    if (!ItemInstance) {
        return nullptr;
    }

    return Inventory->AddItem(ItemInstance, TargetRecipient);
}

bool UMythicLootManagerSubsystem::HasWorldItemCapacity() {
    const int32 MaxItems = UMythicLootSettings::Get().MaxLiveWorldItems;
    if (MaxItems <= 0) return false;
    if (LiveWorldItems.Num() >= MaxItems) EnforceWorldItemBudget();
    return LiveWorldItems.Num() < MaxItems;
}

AMythicWorldItem *UMythicLootManagerSubsystem::Spawn(
    UMythicItemInstance *item, const FVector &location, float radius, AController *TargetRecipient, bool bAllowAutoPickup,
    const FMythicEntityId &PossessionVictim) {
    if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client) return nullptr;
    if (PossessionVictim.IsValid() && (TargetRecipient || !HasWorldItemCapacity())) return nullptr;
    if (!DefaultWorldItemClass) {
        UE_LOG(Myth, Warning, TEXT("Default world item class is not configured in UMythicLootSettings."));
        return nullptr;
    }

    if (!item) {
        UE_LOG(Myth, Warning, TEXT("Item instance is null"));
        return nullptr;
    }

    if (!PossessionVictim.IsValid() && location == FVector::ZeroVector) {
        UE_LOG(Myth, Error, TEXT("Location for the drop is not set"));
    }

    FVector start_location = location + FVector(0, 0, 50);
    auto spawn_params = FActorSpawnParameters();
    if (TargetRecipient) {
        spawn_params.Owner = TargetRecipient;
        spawn_params.CustomPreSpawnInitialization = [](AActor *Actor) { Actor->bOnlyRelevantToOwner = true; };
    }
    else {
        auto GameMode = GetWorld()->GetAuthGameMode();
        if (!GameMode) {
            UE_LOG(Myth, Warning, TEXT("GameMode is null. GameMode is only available on the server."));
            return nullptr;
        }
        auto GameState = GameMode->GameState;
        spawn_params.Owner = GameState;
    }

    AMythicWorldItem *WorldItem = GetWorld()->SpawnActor<AMythicWorldItem>(DefaultWorldItemClass, start_location, FRotator::ZeroRotator, spawn_params);

    if (!WorldItem) {
        UE_LOG(Myth, Warning, TEXT("SpawnActor failed"));
        return nullptr;
    }

    WorldItem->PossessionVictim = PossessionVictim;
    if (TargetRecipient) {
        WorldItem->SetTargetRecipient(TargetRecipient);
        if (!WorldItem->AllowsRecipient(TargetRecipient) || !WorldItem->RecipientId.IsValid()) {
            WorldItem->Destroy();
            return nullptr;
        }
    }
    if (!bAllowAutoPickup) {
        WorldItem->DisableAutomaticPickup();
    }

    WorldItem->SetItemInstance(item);

    WorldItem->EmulateDropPhysics(start_location, radius);

    TrackDrop(*WorldItem);
    EnforceWorldItemBudget();
    return WorldItem;
}

void UMythicLootManagerSubsystem::TrackDrop(AMythicWorldItem &Drop) {
    LiveWorldItems.Add(&Drop);
    const float Lifetime = UMythicLootSettings::Get().WorldItemLifetimeSeconds;
    if (!Drop.IsPossessionProjection() && Lifetime > 0.0f) {
        Drop.SetLifeSpan(Lifetime);
    }
    UpdateWorldItemFXTimer();
}

bool UMythicLootManagerSubsystem::CanRestoreDrops(int32 Count) const {
    // Orphans retire before admission, so only the saved set counts against the cap.
    const UWorld *World = GetWorld();
    return World && World->GetNetMode() != NM_Client && Count >= 0 && Count <= UMythicLootSettings::Get().MaxLiveWorldItems;
}

AMythicWorldItem *UMythicLootManagerSubsystem::SpawnForRestore(UClass *Class, const FTransform &Transform,
                                                               const FActorSpawnParameters &Params) {
    if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client) return nullptr;
    auto *Drop = GetWorld()->SpawnActor<AMythicWorldItem>(Class, Transform, Params);
    if (Drop) TrackDrop(*Drop);
    return Drop;
}

void UMythicLootManagerSubsystem::WatchPrivateDrop(AMythicWorldItem &Drop) {
    auto *Clock = Drop.GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    check(Clock);
    if (Clock != ReleaseClock.Get()) {
        if (auto *Previous = ReleaseClock.Get()) Previous->Cancel(ReleaseHandle);
        ReleaseClock = Clock;
        ReleaseHandle = 0;
        PrivateDrops.Reset();
    }
    PrivateDrops.Add(&Drop);
    if (!ReleaseHandle || Drop.PublicDeadline < ReleaseAt) ArmRelease(*Clock, Drop.PublicDeadline);
}

void UMythicLootManagerSubsystem::ArmRelease(UMythicClockSubsystem &Clock, double When) {
    Clock.Cancel(ReleaseHandle);
    ReleaseAt = When;
    ReleaseHandle = Clock.ScheduleAt(When, FSimpleDelegate::CreateUObject(this, &ThisClass::ReleaseDueDrops));
}

void UMythicLootManagerSubsystem::ReleaseDueDrops() {
    ReleaseHandle = 0;
    auto *Clock = ReleaseClock.Get();
    if (!Clock || Clock->GetWorld() != GetWorld()) return;
    const double Now = Clock->GetWorldTime();
    double Next = TNumericLimits<double>::Max();
    for (auto It = PrivateDrops.CreateIterator(); It; ++It) {
        auto *Drop = It->Get();
        if (!Drop || !Drop->RecipientId.IsValid() || Drop->GetWorld() != GetWorld()) {
            It.RemoveCurrent();
        } else if (Drop->PublicDeadline <= Now) {
            It.RemoveCurrent();
            Drop->SetTargetRecipient(nullptr);
        } else {
            Next = FMath::Min(Next, Drop->PublicDeadline);
        }
    }
    if (!PrivateDrops.IsEmpty()) ArmRelease(*Clock, Next);
}

void UMythicLootManagerSubsystem::UpdateRecipient(AController &Controller, bool bConnected) {
    if (!Controller.HasAuthority() || Controller.GetWorld() != GetWorld()) return;
    const auto *State = Controller.GetPlayerState<AMythicPlayerState>();
    for (const auto &Weak : PrivateDrops) {
        auto *Drop = Weak.Get();
        if (!Drop || Drop->GetWorld() != GetWorld() || !Drop->RecipientId.IsValid()) continue;
        if (!bConnected && Drop->TargetRecipient == &Controller) Drop->BindRecipient(nullptr);
        if (bConnected && State && Drop->RecipientId == State->GetPersistentEntityId()) Drop->BindRecipient(&Controller);
    }
}

void UMythicLootManagerSubsystem::Deinitialize() {
    if (auto *Clock = ReleaseClock.Get()) Clock->Cancel(ReleaseHandle);
    PrivateDrops.Reset();
    ReleaseClock.Reset();
    LiveWorldItems.Reset();
    Super::Deinitialize();
}

void UMythicLootManagerSubsystem::EnforceWorldItemBudget() {
    LiveWorldItems.RemoveAll([](const TWeakObjectPtr<AMythicWorldItem> &Item) {
        return !Item.IsValid();
    });

    const int32 MaxItems = UMythicLootSettings::Get().MaxLiveWorldItems;
    if (MaxItems <= 0 || LiveWorldItems.Num() <= MaxItems) {
        return;
    }

    const int32 ToEvict = LiveWorldItems.Num() - MaxItems;
    int32 Evicted = 0;
    while (Evicted < ToEvict && LiveWorldItems.Num() > 0) {
        if (AMythicWorldItem *Oldest = LiveWorldItems[0].Get()) {
            Oldest->Destroy();
        }
        LiveWorldItems.RemoveAt(0);
        ++Evicted;
    }

    UE_LOG(Myth, Log, TEXT("Loot budget: despawned %d oldest dropped item(s); %d live (cap %d)."),
           Evicted, LiveWorldItems.Num(), MaxItems);
}

void UMythicLootManagerSubsystem::UpdateWorldItemFXTimer() {
    UWorld *World = GetWorld();
    const auto &LootSettings = UMythicLootSettings::Get();
    if (!World || LootSettings.WorldItemFXDistance <= 0.0f) {
        return;
    }

    const bool bWantTimer = LiveWorldItems.Num() > 0;
    const bool bHaveTimer = World->GetTimerManager().IsTimerActive(WorldItemFXTimer);

    if (bWantTimer && !bHaveTimer) {
        World->GetTimerManager().SetTimer(WorldItemFXTimer, this, &UMythicLootManagerSubsystem::RunWorldItemFXPass,
                                          FMath::Max(0.05f, LootSettings.WorldItemFXInterval), true);
    }
    else if (!bWantTimer && bHaveTimer) {
        World->GetTimerManager().ClearTimer(WorldItemFXTimer);
    }
}

void UMythicLootManagerSubsystem::RunWorldItemFXPass() {
    UWorld *World = GetWorld();
    if (!World) {
        return;
    }

    LiveWorldItems.RemoveAll([](const TWeakObjectPtr<AMythicWorldItem> &Item) {
        return !Item.IsValid();
    });
    if (LiveWorldItems.Num() == 0) {
        UpdateWorldItemFXTimer();
        return;
    }

    TArray<FVector, TInlineAllocator<4>> ViewPoints;
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It) {
        const APlayerController *PC = It->Get();
        if (!PC || !PC->IsLocalController()) {
            continue;
        }
        FVector ViewLocation;
        FRotator ViewRotation;
        PC->GetPlayerViewPoint(ViewLocation, ViewRotation);
        ViewPoints.Add(ViewLocation);
    }

    const float FXDistance = UMythicLootSettings::Get().WorldItemFXDistance;
    const float CullSq = FXDistance * FXDistance;
    for (const TWeakObjectPtr<AMythicWorldItem> &WeakItem : LiveWorldItems) {
        AMythicWorldItem *Item = WeakItem.Get();
        if (!Item) {
            continue;
        }
        UNiagaraComponent *FX = Item->FindComponentByClass<UNiagaraComponent>();
        if (!FX) {
            continue;
        }

        const FVector ItemLocation = Item->GetActorLocation();
        bool bNear = false;
        for (const FVector &View : ViewPoints) {
            if (FVector::DistSquared(View, ItemLocation) <= CullSq) {
                bNear = true;
                break;
            }
        }

        if (bNear && !FX->IsActive()) {
            FX->Activate();
        }
        else if (!bNear && FX->IsActive()) {
            FX->Deactivate();
        }
    }
}

void UMythicLootManagerSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Collection.InitializeDependency<UMythicClockSubsystem>();
    Super::Initialize(Collection);

    const UMythicLootSettings &Settings = UMythicLootSettings::Get();
    if (!Settings.GlobalLootTable.IsNull()) {
        GlobalLootTable = Settings.GlobalLootTable.LoadSynchronous();
    }
    if (Settings.DefaultWorldItemClass.IsNull()) {
        UE_LOG(Myth, Warning,
               TEXT("LootManager: DefaultWorldItemClass is not set in UMythicLootSettings. World-item drops are disabled."));
        return;
    }

    DefaultWorldItemClass = Settings.DefaultWorldItemClass.LoadSynchronous();
    if (!DefaultWorldItemClass) {
        UE_LOG(Myth, Error, TEXT("LootManager: failed to load DefaultWorldItemClass '%s'."),
               *Settings.DefaultWorldItemClass.ToString());
        return;
    }
    UE_LOG(Myth, Log, TEXT("LootManager: world-item class resolved to %s."), *DefaultWorldItemClass->GetName());
}

bool UMythicLootManagerSubsystem::DestroyWorldItem(AMythicWorldItem *WorldItem, AController *Controller) {
    if (!WorldItem) {
        UE_LOG(Myth, Warning, TEXT("WorldItem is null"));
        return false;
    }

    if (!Controller) {
        UE_LOG(Myth, Warning, TEXT("Controller is null"));
        return false;
    }


    const APawn *Pawn = Controller->GetPawn();
    if (Controller->HasAuthority() && IsValid(Pawn) && IsValid(WorldItem) && !WorldItem->IsActorBeingDestroyed()
        && !WorldItem->IsPossessionProjection()
        && UMythicInteractionComponent::IsWithinInteractionRange(*Pawn, *WorldItem)
        && WorldItem->AllowsRecipient(Controller)) {
        return WorldItem->Destroy();
    }
    UE_LOG(Myth, Warning, TEXT("Player %s does not have permission to destroy WorldItem"), *Controller->GetName());
    return false;
}

void UMythicLootManagerSubsystem::PlayDismantleSound(
    APlayerController &Controller, TConstArrayView<TObjectPtr<USoundBase>> Sounds) {
    const TWeakObjectPtr<APlayerController> ControllerKey(&Controller);
    const TWeakObjectPtr<USoundBase> *Previous = LastDismantleSounds.Find(ControllerKey);
    USoundBase *PreviousSound = Previous ? Previous->Get() : nullptr;
    USoundBase *RepeatedSound = nullptr;
    TArray<USoundBase *, TInlineAllocator<4>> Alternatives;
    for (USoundBase *Sound : Sounds) {
        if (Sound) {
            if (Sound == PreviousSound) {
                RepeatedSound = Sound;
            } else {
                Alternatives.Add(Sound);
            }
        }
    }
    const uint32 SoundSeed = HashCombine(Controller.GetUniqueID(), ++DismantleSoundSequence);
    FRandomStream Stream(static_cast<int32>(SoundSeed));
    USoundBase *Sound = Alternatives.IsEmpty()
        ? RepeatedSound : Alternatives[Stream.RandHelper(Alternatives.Num())];
    if (!Sound) {
        return;
    }

    if (!Previous) {
        for (auto It = LastDismantleSounds.CreateIterator(); It; ++It) {
            if (!It.Key().IsValid()) {
                It.RemoveCurrent();
            }
        }
    }
    LastDismantleSounds.Add(ControllerKey, Sound);
    const UMythicLootSettings *LootSettings = GetDefault<UMythicLootSettings>();
    const float VolumeMin = FMath::Max(0.01f, FMath::Min(LootSettings->DismantleSoundVolume.Min, LootSettings->DismantleSoundVolume.Max));
    const float VolumeMax = FMath::Max(VolumeMin, FMath::Max(LootSettings->DismantleSoundVolume.Min, LootSettings->DismantleSoundVolume.Max));
    const float PitchMin = FMath::Max(0.01f, FMath::Min(LootSettings->DismantleSoundPitch.Min, LootSettings->DismantleSoundPitch.Max));
    const float PitchMax = FMath::Max(PitchMin, FMath::Max(LootSettings->DismantleSoundPitch.Min, LootSettings->DismantleSoundPitch.Max));
    Controller.ClientPlaySound(Sound, Stream.FRandRange(VolumeMin, VolumeMax),
                               Stream.FRandRange(PitchMin, PitchMax));
}
