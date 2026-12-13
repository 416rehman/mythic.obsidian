#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "CoreMinimal.h"

class AActor;
class UAbilitySystemComponent;
struct FGameplayEffectModCallbackData;

namespace MythicCombatQA {
void RecordLife(const UAbilitySystemComponent *ASC, const TCHAR *Event, const AActor *Source,
                const FGameplayEffectModCallbackData *Data = nullptr, float HealthBefore = 0.f,
                float HealthPaid = 0.f, float ShieldPaid = 0.f, bool bOutOfHealth = false, bool bDirect = false);
}

#endif
