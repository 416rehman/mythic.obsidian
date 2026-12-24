#pragma once

#include "CoreMinimal.h"
#include "UI/Widgets/MythicContainerMenuWidget.h"
#include "MythicTransferMenuWidget.generated.h"

class UItemSlotVM;
struct FMythicInventoryActionReceipt;

/** A container window that can move stacks between the container and the player's bags. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicTransferMenuWidget : public UMythicContainerMenuWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;

    /** The stacks a player can take from an inventory. */
    static void CollectStacks(UMythicInventoryComponent *Inventory, TArray<UItemSlotVM *> &OutStacks);

    /** Moves a stack to the other side. */
    void Move(UItemSlotVM &Stack);
    /** Moves everything in the container to the player's bags. */
    void TakeAll();

    /** Why the last request did not go through. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Problem;

private:
    void SendNext();

    UFUNCTION()
    void HandleReceipt(const FMythicInventoryActionReceipt &Receipt);

    /** Stacks to move whose turn has not come, oldest first. The server answers one inventory request at a time. */
    UPROPERTY(Transient)
    TArray<TObjectPtr<UItemSlotVM>> Moves;

    bool bTakeAllPressed = false;
    bool bAwaitingReceipt = false;
};
