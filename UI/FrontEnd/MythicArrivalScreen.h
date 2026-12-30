// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "Blueprint/UserWidgetPool.h"
#include "Components/ActorComponent.h"
#include "LoadingProcessInterface.h"
#include "UI/MythicActivatableWidget.h"
#include "MythicArrivalScreen.generated.h"

class UCommonTextBlock;
class ULoadingScreenManager;
class UMythicBoundActionButton;
class UNamedSlot;
class UVerticalBox;
class UWidgetTree;

/** Keeps CommonLoadingScreen up between travel, possession and the local player's first outfit. */
UCLASS()
class UMythicArrivalScreen : public UActorComponent, public ILoadingProcessInterface {
    GENERATED_BODY()

public:
    virtual bool ShouldShowLoadingScreen(FString &Reason) const override;
    virtual FText GetLoadingScreenStatus() const override;

private:
    mutable bool bRevealed = false;
    mutable TOptional<double> OutfitDeadline;
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicTravelScreen : public UMythicActivatableWidget {
    GENERATED_BODY()

protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;

private:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UVerticalBox> StatusBlock;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> TravelDestination;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> TravelState;
    TWeakObjectPtr<ULoadingScreenManager> Loader;
    FText DefaultStatus;
    UPROPERTY(Transient) TObjectPtr<UWidgetTree> BlockingView;
    TSharedPtr<struct FMythicTravelPause> StreamingPause;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ConnectionArea;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UNamedSlot> ConnectionSlot;
    UPROPERTY(Transient) FUserWidgetPool CommandPool;
    UPROPERTY(Transient) TObjectPtr<UMythicBoundActionButton> CancelButton;

    void UpdateCancel();
    void ReleaseCancel();
    void PrepareBlockingView();

    void ChangeStatus();
    void PresentStatus();
};
