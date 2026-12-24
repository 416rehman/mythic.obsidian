#pragma once

#include "CoreMinimal.h"
#include "UI/MythicActivatableWidget.h"
#include "MythicContainerMenuWidget.generated.h"

class AMythicPlayerController;
class UMythicContainerInventory;
class UMythicInventoryComponent;

/** A window over the container a player has open and that player's bags. It leaves when the server closes the container. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicContainerMenuWidget : public UMythicActivatableWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;

    /** Redraws from the container and the bags, once after the last slot change of a frame. */
    virtual void Refresh() PURE_VIRTUAL(UMythicContainerMenuWidget::Refresh, );

    UMythicContainerInventory *GetContainer() const { return Container.Get(); }
    AMythicPlayerController *GetPatron() const { return Patron.Get(); }

private:
    void Watch(UMythicInventoryComponent *Inventory);
    void RefreshNow();

    UFUNCTION()
    void HandleSlotUpdated(int32 UpdatedSlotIndex);

    TWeakObjectPtr<UMythicContainerInventory> Container;
    TWeakObjectPtr<AMythicPlayerController> Patron;
    TArray<TWeakObjectPtr<UMythicInventoryComponent>> WatchedInventories;
    FTimerHandle PendingRefresh;
    uint8 VisitNumber = 0;
};
