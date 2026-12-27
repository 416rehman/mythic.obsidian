#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class APlayerController;
class FAutomationTestBase;
class UGameInstance;

/** A game world with players in it, each with a pawn of their own that looks along X. */
struct FViewerWorld {
    TStrongObjectPtr<UGameInstance> Game;
    TArray<APlayerController*> Viewers;
    /** Mass gathers the players once per frame, so wait for the next frame after this one. */
    const uint64 Created = GFrameCounter;

    FViewerWorld();
    ~FViewerWorld();
    bool Start(FAutomationTestBase& Test, int32 Count, double Separation);
};
#endif
