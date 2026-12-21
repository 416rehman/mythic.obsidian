#pragma once

#include "CoreMinimal.h"
#include "Abilities/GameplayAbility.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Iris/Serialization/NetSerializer.h"
#include "MythicGameplayEffectContextNetSerializer.generated.h"

/** Flattened replicated projection of Mythic fields layered on top of FGameplayEffectContext. */
USTRUCT()
struct MYTHIC_API FMythicGameplayEffectContextIrisWire {
    GENERATED_BODY()

    UPROPERTY() FGameplayTagContainer HitIntents;
    UPROPERTY() bool bDodged = false;
    UPROPERTY() float ShieldAbsorbed = 0.0f;
    UPROPERTY() float BonusDamageMultiplier = 1.0f;
    UPROPERTY() FGameplayTagContainer HitTags;

    UPROPERTY() FGameplayTag DamageOrigin;
    UPROPERTY() uint32 ReactionGeneration = 0;
    UPROPERTY() FGuid SourceActivationId;
    UPROPERTY() TWeakObjectPtr<UMythicStatusEffectDefinition> StatusDefinition;

    UPROPERTY() FName ActionId = NAME_None;
    UPROPERTY() FGuid ActionGroupId;
    UPROPERTY() FGuid ActionOccurrenceId;
    UPROPERTY() FGameplayTagContainer ActionFacets;

    UPROPERTY() bool bHasCause = false;
    UPROPERTY() FGameplayTag CauseOrigin;
    UPROPERTY() uint8 TriggerClause = 0;
    UPROPERTY() bool bCauseSameSource = false;
    UPROPERTY() TWeakObjectPtr<UGameplayAbility> CauseAbility;
    UPROPERTY() TWeakObjectPtr<UObject> CauseSourceObject;

    static void CaptureFrom(const FMythicGameplayEffectContext &Source, FMythicGameplayEffectContextIrisWire &OutWire);
    static void ApplyTo(const FMythicGameplayEffectContextIrisWire &Wire, FMythicGameplayEffectContext &OutTarget);
};

USTRUCT()
struct FMythicGameplayEffectContextNetSerializerConfig : public FNetSerializerConfig {
    GENERATED_BODY()
};

#if UE_WITH_IRIS
namespace UE::Net {
    UE_NET_DECLARE_SERIALIZER(FMythicGameplayEffectContextNetSerializer, MYTHIC_API);
}
#endif
