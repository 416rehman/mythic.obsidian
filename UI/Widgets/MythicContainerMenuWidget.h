#pragma once

#include "CoreMinimal.h"
#include "UI/MythicActivatableWidget.h"
#include "MythicContainerMenuWidget.generated.h"

class AMythicPlayerController;
class AMythicStorageContainer;
class UMythicInventoryComponent;

/** A window over the container a player has open and that player's bags. It closes when the container is out of reach. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicContainerMenuWidget : public UMythicActivatableWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;

    /** Redraws from the container and the bags, once after the last slot change of a frame. */
    virtual void Refresh() PURE_VIRTUAL(UMythicContainerMenuWidget::Refresh, );

    AMythicStorageContainer *GetContainer() const { return Container.Get(); }
    AMythicPlayerController *GetPatron() const { return Patron.Get(); }

private:
    void Watch(UMythicInventoryComponent *Inventory);
    void HandlePawnMoved(USceneComponent *, EUpdateTransformFlags, ETeleportType);
    void RefreshNow();

    UFUNCTION()
    void HandleSlotUpdated(int32 UpdatedSlotIndex);

    TWeakObjectPtr<AMythicStorageContainer> Container;
    TWeakObjectPtr<AMythicPlayerController> Patron;
    TWeakObjectPtr<USceneComponent> WatchedBody;
    TArray<TWeakObjectPtr<UMythicInventoryComponent>> WatchedInventories;
    FTimerHandle PendingRefresh;
};
