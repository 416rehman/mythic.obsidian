
#include "MythicStorageContainer.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "Mythic.h"
#include "MythicContainerStock.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Player/MythicPlayerController.h"
#include "Rewards/LootReward.h"
#include "TimerManager.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UI/MythicHUDLayout.h"

AMythicStorageContainer::AMythicStorageContainer() {
    PrimaryActorTick.bCanEverTick = false;
    bReplicates = true;
    bReplicateUsingRegisteredSubObjectList = true;
    SetNetCullDistanceSquared(FMath::Square(4000.f));

    SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
    SetRootComponent(SceneRoot);

    Mesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Mesh"));
    Mesh->SetupAttachment(SceneRoot);

    ContainerInventory = CreateDefaultSubobject<UMythicInventoryComponent>(TEXT("ContainerInventory"));
    ContainerInventory->SetIsReplicated(true);
}

void AMythicStorageContainer::BeginPlay() {
    Super::BeginPlay();
    if (HasAuthority() && IsAvailable()) StartStocking();
}

void AMythicStorageContainer::StartStocking() {
    if (!bStockInitialized) {
        auto* Items = UGameInstance::GetSubsystem<UItemizationSubsystem>(GetGameInstance());
        if (!StockTables.IsEmpty() && Items && !Items->AreItemCreationClosuresPrewarmed()) {
            InitialStockReady = Items->OnItemCreationClosuresPrewarmed().AddUObject(this, &ThisClass::OnInitialStockReady);
        } else {
            ServerStock();
        }
    }

    if (RestockIntervalSeconds > 0.0f) {
        GetWorldTimerManager().SetTimer(RestockTimer, this, &AMythicStorageContainer::ServerRestockTick,
                                        RestockIntervalSeconds, true);
    }
}

void AMythicStorageContainer::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    StopStocking();
    Super::EndPlay(EndPlayReason);
}

void AMythicStorageContainer::StopStocking() {
    CancelPendingInitialStock();
    Openers.Reset();
    GetWorldTimerManager().ClearTimer(RestockTimer);
}

void AMythicStorageContainer::CancelPendingInitialStock() {
    if (InitialStockReady.IsValid()) {
        if (UItemizationSubsystem *Items = UGameInstance::GetSubsystem<UItemizationSubsystem>(GetGameInstance())) {
            Items->OnItemCreationClosuresPrewarmed().Remove(InitialStockReady);
        }
        InitialStockReady.Reset();
    }
}

void AMythicStorageContainer::OnInitialStockReady(bool, int32) {
    CancelPendingInitialStock();
    ServerStock();
}

bool AMythicStorageContainer::IsEmpty() const {
    if (!ContainerInventory) {
        return true;
    }
    for (const FMythicInventorySlotEntry &Slot : ContainerInventory->GetAllSlots()) {
        if (Slot.SlottedItemInstance) {
            return false;
        }
    }
    return true;
}

void AMythicStorageContainer::ServerRestockTick() {
    if (bRestockOnlyWhenEmpty && !IsEmpty()) {
        return;
    }
    ServerStock();
}

int32 AMythicStorageContainer::ServerStock() {
    if (!HasAuthority() || !IsAvailable() || StockTables.IsEmpty() || !ContainerInventory || InitialStockReady.IsValid()) {
        return 0;
    }

    UMythicLootManagerSubsystem *LootManager = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(GetWorld());
    if (!LootManager) {
        UE_LOG(Myth, Warning, TEXT("%s: cannot stock — no loot manager subsystem (server-only)."), *GetName());
        return 0;
    }

    bStockInitialized = true;
    FRandomStream Stream(FMath::Rand());

    int32 Added = 0;
    TArray<MythicContainerStock::FStockEntry> Flat;
    TArray<MythicContainerStock::FStockRoll> Rolls;

    for (const UMythicLootTable *Table : StockTables) {
        if (!Table) {
            continue;
        }

        Flat.Reset(Table->Entries.Num());
        for (const FLootTableEntry &Entry : Table->Entries) {
            MythicContainerStock::FStockEntry Out;
            Out.OverrideDropChance = Entry.OverrideDropChance;
            Out.StackMin = Entry.StackRange.Min;
            Out.StackMax = Entry.StackRange.Max;
            Out.bStackable = Entry.Item && Entry.Item->StackSizeMax > 1;
            Flat.Add(Out);
        }

        MythicContainerStock::RollStock(Flat, Table->DropChance, Table->MaxItems, StockDefaultEntryChance, Stream, Rolls);

        for (const MythicContainerStock::FStockRoll &Roll : Rolls) {
            if (!Table->Entries.IsValidIndex(Roll.EntryIndex)) {
                continue;
            }
            UItemDefinition *Def = Table->Entries[Roll.EntryIndex].Item;
            if (!Def) {
                continue;
            }
            UMythicInventoryComponent *Inventory = GetInventoryForItemDefinition(Def);
            if (!Inventory) {
                UE_LOG(Myth, Warning, TEXT("%s cannot stock item type %s"), *GetName(), *Def->ItemType.ToString());
                continue;
            }
            const int32 Missing = bRestockOnlyWhenEmpty ? Roll.Quantity : Roll.Quantity - Inventory->GetItemCount(Def);
            if (Missing <= 0) continue;
            UMythicItemInstance *Item = LootManager->Create(Def, Missing, nullptr, FMath::Max(1, StockItemLevel));
            if (!Item) {
                continue;
            }
            const int32 Quantity = Item->GetStacks();
            const int32 Inserted = Inventory->AddToAnySlot(Item);
            if (Inserted > 0) {
                Inventory->NotifyOwnerItemAcquired(Def, Inserted);
                ++Added;
            }
            if (Inserted < Quantity) {
                Item->Destroy();
                UE_LOG(Myth, Warning,
                       TEXT("%s: stock overflowed while adding %s — the container is full. Stopping this pass; give it "
                            "more slots or lower the table's MaxItems."),
                       *GetName(), *Def->GetName());
                return Added;
            }
        }
    }

    UE_LOG(Myth, Verbose, TEXT("%s: stocked %d item stack(s) from %d table(s)."), *GetName(), Added, StockTables.Num());
    return Added;
}

AController *AMythicStorageContainer::ResolveController(AActor *Interactor) {
    if (AController *C = Cast<AController>(Interactor)) {
        return C;
    }
    if (const APawn *P = Cast<APawn>(Interactor)) {
        return P->GetController();
    }
    return nullptr;
}

TConstArrayView<UMythicInventoryComponent *> AMythicStorageContainer::GetInventoryView() const {
    return {&ContainerInventory, ContainerInventory ? 1 : 0};
}

UMythicCombatComponent *AMythicStorageContainer::GetSchematicsASC() const {
    return nullptr;
}

void AMythicStorageContainer::OnPrimaryInteract_Implementation(AActor *Interactor) {
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(ResolveController(Interactor));
    if (!PC || !IsAvailable() || !IsActorInRange(PC->GetPawn())) return;
    if (HasAuthority()) {
        Openers.Add(PC);
    } else {
        PC->ServerInteractPrimary(this);
    }

    if (PC->IsLocalController() && PC->ActiveContainer.Get() != this) {
        PC->ActiveContainer = this;
        OnContainerOpened(PC);
    }
}

void AMythicStorageContainer::OnContainerOpened_Implementation(APlayerController *Interactor) {
    if (UMythicHUDLayout *HUD = CastChecked<AMythicPlayerController>(Interactor)->FindLocalHUDLayout()) {
        HUD->OpenStorageMenu();
    }
}

void AMythicStorageContainer::OnSecondaryInteract_Implementation(AActor *Interactor) {
}

USceneComponent *AMythicStorageContainer::GetWidgetAttachmentComponent_Implementation() const {
    return SceneRoot;
}

bool AMythicStorageContainer::GetInteractionData_Implementation(AActor *Interactor, FMythicInteractionData &OutInteractionData) const {
    OutInteractionData.PrimaryAction = InteractionAction;
    return true;
}

void AMythicStorageContainer::OnFocused_Implementation(AActor *Interactor) {
}

void AMythicStorageContainer::OnUnfocused_Implementation(AActor *Interactor) {
}

bool AMythicStorageContainer::IsActorInRange(const AActor *Actor) const {
    if (ServerUseRangeSq <= 0.0f) {
        return true;
    }
    if (!Actor) {
        return false;
    }
    return FVector::DistSquared(Actor->GetActorLocation(), GetActorLocation()) <= ServerUseRangeSq;
}

bool AMythicStorageContainer::Server_IsOpener(const AMythicPlayerController *PC) const {
    return HasAuthority() && PC && Openers.Contains(const_cast<AMythicPlayerController *>(PC))
        && IsActorInRange(PC->GetPawn()) && IsAvailable();
}

void AMythicStorageContainer::Server_RemoveOpener(AMythicPlayerController *PC) {
    if (PC) {
        Openers.Remove(PC);
    }
}

void AMythicStorageContainer::SerializeCustomData(TArray<uint8> &OutCustomData) {
    if (!ContainerInventory) {
        return;
    }

    FSerializedInventoryData Data;
    if (!FSerializedInventoryData::Serialize(ContainerInventory, Data)) {
        UE_LOG(MythSaveLoad, Error, TEXT("Storage container inventory serialization failed"));
        OutCustomData.Reset();
        return;
    }

    FMemoryWriter MemWriter(OutCustomData);
    FObjectAndNameAsStringProxyArchive Ar(MemWriter, false);
    FSerializedInventoryData::StaticStruct()->SerializeItem(Ar, &Data, nullptr);
}

void AMythicStorageContainer::DeserializeCustomData(const TArray<uint8> &InCustomData) {
    if (InCustomData.Num() == 0 || !ContainerInventory) {
        return;
    }

    FMemoryReader MemReader(InCustomData);
    FObjectAndNameAsStringProxyArchive Ar(MemReader, false);

    FSerializedInventoryData Data;
    FSerializedInventoryData::StaticStruct()->SerializeItem(Ar, &Data, nullptr);

    if (Ar.IsError() || !FSerializedInventoryData::Deserialize(ContainerInventory, Data)) {
        UE_LOG(MythSaveLoad, Error, TEXT("Storage container inventory restore failed closed"));
    } else {
        bStockInitialized = true;
        CancelPendingInitialStock();
    }
}
