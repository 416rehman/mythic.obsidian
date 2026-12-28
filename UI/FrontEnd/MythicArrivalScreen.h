// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "LoadingProcessInterface.h"
#include "MythicArrivalScreen.generated.h"

/** Keeps CommonLoadingScreen up between travel, possession and the local player's first outfit. */
UCLASS()
class UMythicArrivalScreen : public UActorComponent, public ILoadingProcessInterface {
    GENERATED_BODY()

public:
    virtual bool ShouldShowLoadingScreen(FString &Reason) const override;

private:
    mutable bool bRevealed = false;
    mutable TOptional<double> ArrivalDeadline;
};
