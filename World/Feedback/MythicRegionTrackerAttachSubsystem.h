
#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "MythicRegionTrackerAttachSubsystem.generated.h"

class AGameModeBase;
class APlayerController;

UCLASS()
class MYTHIC_API UMythicRegionTrackerAttachSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;

private:
    void HandlePostLogin(AGameModeBase *GameMode, APlayerController *NewPlayer);

    bool IsAuthority() const;

    FDelegateHandle PostLoginHandle;
};
