#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "CoreMinimal.h"
#include "World/Entity/MythicEntityId.h"

class APlayerController;
class UWorld;

struct FMythicStakeProbe {
private:
    enum class EPhase : uint8 { Begin, Saved, Disconnect, Rejoin, Ally, OwnerRequest, Owner, ExpireRequest, Expiry, Settlement };

public:
    bool Started() const { return Phase != EPhase::Begin; }
    bool Poll(UWorld &World, TConstArrayView<APlayerController *> Players, const FString &StopFile);
    void Observe(APlayerController &Player, const FString &StopFile);

private:
    EPhase Phase = EPhase::Begin;
    FMythicEntityId Identity;
    FMythicEntityId Receipt;
    int32 HelperId = INDEX_NONE;
    int32 HelperBalance = 0;
    int32 Initial = 0;
    int32 Reserved = 0;
    uint64 Settlement = 0;
    double Start = 0.;
    int32 LastBalance = INDEX_NONE;
    bool bMarker = false;
    bool bOpened = false;
};
#endif
