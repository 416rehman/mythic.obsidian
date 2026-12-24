#pragma once

#include "CoreMinimal.h"

struct FStreamableHandle;
class AMythicPlayerController;
class UItemDefinition;
class UMythicInventoryComponent;
class UPlaceableFragment;
class UStaticMeshComponent;

/** Shows the thing a player is about to put down, before they confirm. */
struct MYTHIC_API FMythicPlacementPreview {
    bool Begin(AMythicPlayerController& Player, UMythicInventoryComponent& From, int32 Slot);
    bool IsActive() const { return Source.IsValid(); }
    void Update(AMythicPlayerController& Player, bool bConfirm = false);
    void Cancel();

private:
    struct FGhost {
        TWeakObjectPtr<UStaticMeshComponent> Mesh;
        /** Its place in the prop. */
        FTransform Pose;
    };

    /** Makes the ghosts once their meshes have loaded. */
    void AddGhosts(APawn& Pawn, const UItemDefinition& Definition, const UPlaceableFragment& Kit);

    TWeakObjectPtr<UMythicInventoryComponent> Inventory;
    TWeakObjectPtr<APawn> Holder;
    TSharedPtr<FStreamableHandle> MeshLoad;
    TArray<FGhost> Ghosts;
    FVector LastEye = FVector::ZeroVector;
    FVector LastDirection = FVector::ZeroVector;
    FGuid Source;
    int32 Index = INDEX_NONE;
    bool bVisible = false;
};
