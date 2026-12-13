#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "CoreMinimal.h"

class APlayerController;
class UWorld;

namespace MythicNpcPossessionTests {
bool Ready(UWorld &World);
bool RunAuthority(UWorld &World, APlayerController &Observer);
void Observe(APlayerController &Player, TSet<FString> &Observed);
}
#endif
