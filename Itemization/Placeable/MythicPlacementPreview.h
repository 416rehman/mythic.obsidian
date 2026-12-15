#pragma once

#include "CoreMinimal.h"

class AMythicPlayerController;
class UMythicInventoryComponent;
class UStaticMeshComponent;

struct MYTHIC_API FMythicPlacementPreview {
    bool Begin(AMythicPlayerController& Player, UMythicInventoryComponent& From, int32 Slot);
    bool IsActive() const { return Source.IsValid(); }
    void Update(AMythicPlayerController& Player, bool bConfirm = false);
    void Cancel();

private:
    TWeakObjectPtr<UMythicInventoryComponent> Inventory;
    TWeakObjectPtr<UStaticMeshComponent> Ghost;
    FVector LastEye = FVector::ZeroVector;
    FVector LastDirection = FVector::ZeroVector;
    FGuid Source;
    int32 Index = INDEX_NONE;
};
