// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "MythicSaveMark.generated.h"

class UMythicSaveGameSubsystem;

/** A silent stroke while the local world or a character is being written or restored. */
UCLASS(Abstract)
class MYTHIC_API UMythicSaveMark : public UUserWidget {
    GENERATED_BODY()

protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

private:
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<class UImage> Nib;

    TWeakObjectPtr<UMythicSaveGameSubsystem> Saves;

    UFUNCTION()
    void Began(const FString &SlotName);

    UFUNCTION()
    void Finished(const FString &SlotName, bool bSuccess);

    void Refresh();
    void Present(bool bBusy);
};
