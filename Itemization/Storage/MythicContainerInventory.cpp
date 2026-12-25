#include "Itemization/Storage/MythicContainerInventory.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Net/Core/Misc/NetConditionGroupManager.h"
#include "Net/Subsystems/NetworkSubsystem.h"
#include "Net/UnrealNetwork.h"
#include "Player/MythicPlayerController.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicContainerInventory)

namespace {
void VisitOpeners(const UMythicContainerInventory &Container, TFunctionRef<void(AMythicPlayerController &)> Visit) {
    for (auto It = Container.GetWorld()->GetPlayerControllerIterator(); It; ++It) {
        auto *Player = Cast<AMythicPlayerController>(It->Get());
        if (Player && Player->GetOpenContainer() == &Container) Visit(*Player);
    }
}
}

void UMythicContainerInventory::Describe(const FPlace &Place) {
    PlaceName = Place.Name;
    Ownership = Place.Ownership;
    Location = Place.Location;
    Reach = Place.Reach;
    bIsStore = Place.bIsStore;
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicContainerInventory, PlaceName, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicContainerInventory, Ownership, this);
}

void UMythicContainerInventory::SendToVisitorsOnly(int32 GroupNumber) {
    VisitorGroup = FName(TEXT("OpenContainer"), GroupNumber);
    if (auto *Network = GetWorld()->GetSubsystem<UNetworkSubsystem>()) {
        Network->GetNetConditionGroupManager().RegisterSubObjectInGroup(this, VisitorGroup);
    }
}

ELifetimeCondition UMythicContainerInventory::GetReplicationCondition() const {
    return VisitorGroup.IsNone() ? Super::GetReplicationCondition() : COND_NetGroup;
}

bool UMythicContainerInventory::IsInReach(const AActor *Visitor) const {
    return Visitor && IsInReach(Visitor->GetActorLocation());
}

bool UMythicContainerInventory::IsEmpty() const {
    return !GetAllSlots().ContainsByPredicate([](const FMythicInventorySlotEntry &Slot) { return Slot.SlottedItemInstance != nullptr; });
}

bool UMythicContainerInventory::TakesGoods() const {
    return GetAllSlots().ContainsByPredicate([](const FMythicInventorySlotEntry &Slot) { return Slot.bCanPlayerPut; });
}

bool UMythicContainerInventory::IsOpen() const {
    bool bOpen = false;
    VisitOpeners(*this, [&bOpen](AMythicPlayerController &) { bOpen = true; });
    return bOpen;
}

void UMythicContainerInventory::CloseForAll() {
    VisitOpeners(*this, [](AMythicPlayerController &Visitor) { Visitor.CloseContainer(); });
}

void UMythicContainerInventory::Admit(AMythicPlayerController &Visitor) {
    if (!VisitorGroup.IsNone()) Visitor.IncludeInNetConditionGroup(VisitorGroup);
}

void UMythicContainerInventory::Dismiss(AMythicPlayerController &Visitor) {
    if (!VisitorGroup.IsNone()) Visitor.RemoveFromNetConditionGroup(VisitorGroup);
    PutAwayIfUnused();
}

void UMythicContainerInventory::PutAwayIfUnused() {
    if (!IsOpen() && !IsBusy()) OnUnused.ExecuteIfBound();
}

void UMythicContainerInventory::ReportTheft(const FMythicEntityId &Thief) const {
    MythicTheftCrime::TrySubmitTheft(*GetWorld(), Thief, Ownership, Location, Subject);
}

void UMythicContainerInventory::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicContainerInventory, PlaceName, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicContainerInventory, Ownership, Params);
}
