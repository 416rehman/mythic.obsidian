
#include "MythicStorageContainer.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Mythic.h"
#include "MythicContainerStock.h"
#include "Itemization/ItemizationSubsystem.h"
#include "MythicContainerInventory.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Player/MythicPlayerController.h"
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

    ContainerInventory = CreateDefaultSubobject<UMythicContainerInventory>(TEXT("ContainerInventory"));
    ContainerInventory->SetIsReplicated(true);
}

void AMythicStorageContainer::BeginPlay() {
    Super::BeginPlay();
    if (!HasAuthority()) return;
    UMythicContainerInventory::FPlace Place;
    Place.Name = ContainerName;
    Place.Location = GetActorLocation();
    Place.Reach = FMath::Sqrt(ServerUseRangeSq);
    GetContainerInventory()->Describe(Place);
    if (IsAvailable()) StartStocking();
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
    GetContainerInventory()->CloseForAll();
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

UMythicContainerInventory *AMythicStorageContainer::GetContainerInventory() const {
    return CastChecked<UMythicContainerInventory>(ContainerInventory);
}

bool AMythicStorageContainer::IsEmpty() const {
    return GetContainerInventory()->IsEmpty();
}

void AMythicStorageContainer::ServerRestockTick() {
    if (bRestockOnlyWhenEmpty && !IsEmpty()) {
        return;
    }
    ServerStock();
}

int32 AMythicStorageContainer::ServerStock() {
    if (!HasAuthority() || !IsAvailable() || StockTables.IsEmpty() || InitialStockReady.IsValid()) {
        return 0;
    }
    bStockInitialized = true;
    FMythicStockRules Rules;
    Rules.Tables = StockTables;
    Rules.ItemLevel = StockItemLevel;
    Rules.DefaultRowChance = StockDefaultEntryChance;
    Rules.bOnlyWhenEmpty = bRestockOnlyWhenEmpty;
    return MythicContainerStock::Fill(*ContainerInventory, Rules, GetTypeHash(GetPathName()), UMythicClockSubsystem::Now(*GetWorld()));
}

TConstArrayView<UMythicInventoryComponent *> AMythicStorageContainer::GetInventoryView() const {
    return {&ContainerInventory, 1};
}

UMythicCombatComponent *AMythicStorageContainer::GetSchematicsASC() const {
    return nullptr;
}

AMythicPlayerController *AMythicStorageContainer::FindPlayer(AActor *Interactor) {
    const auto *Pawn = Cast<APawn>(Interactor);
    return Cast<AMythicPlayerController>(Pawn ? Pawn->GetController() : Interactor);
}

void AMythicStorageContainer::OnPrimaryInteract_Implementation(AActor *Interactor) {
    auto *PC = FindPlayer(Interactor);
    if (!PC || !IsAvailable()) return;
    if (HasAuthority()) {
        PC->OpenContainer(*GetContainerInventory());
    } else {
        PC->ServerInteractPrimary(this);
    }
}

void AMythicStorageContainer::OnContainerOpened_Implementation(APlayerController *Interactor) {
    if (UMythicHUDLayout *HUD = CastChecked<AMythicPlayerController>(Interactor)->FindLocalHUDLayout()) {
        HUD->OpenContainerMenu(*GetContainerInventory());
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
    return GetContainerInventory()->IsInReach(Actor);
}

bool AMythicStorageContainer::Server_IsOpener(const AMythicPlayerController *PC) const {
    return PC && PC->CanUseOpenContainer(GetContainerInventory()) && IsAvailable();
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
