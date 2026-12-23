#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "CoreMinimal.h"

class AActor;
class UMythicCombatComponent;
struct FMythicDamageInput;

namespace MythicCombatQA {
void RecordLife(const UMythicCombatComponent *ASC, const TCHAR *Event, const AActor *Source,
                const FMythicDamageInput *Input = nullptr, float HealthBefore = 0.f,
                float HealthPaid = 0.f, float ShieldPaid = 0.f, bool bOutOfHealth = false);
}

#endif
