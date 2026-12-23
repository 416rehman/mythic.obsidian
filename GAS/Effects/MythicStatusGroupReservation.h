#pragma once

#include "CoreMinimal.h"
#include "GameplayEffectTypes.h"
#include "MassAbilities/Timeline.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "MythicStatusGroupReservation.generated.h"

class UMythicCombatComponent;
class UMythicStatusEffectDefinition;
class UMythicEntityPresentationComponent;
struct FMythicTimedStatus;

/** Facts from a removed aggregate, not an entitlement to reapply damage or heal. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicStatusGroupRemoval {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly) bool bRemoved = false;
    UPROPERTY(BlueprintReadOnly) FGuid ReceiptId;
    UPROPERTY(BlueprintReadOnly) FGuid ActivationId;
    UPROPERTY(BlueprintReadOnly) FName ActionId;
    UPROPERTY(BlueprintReadOnly) FGuid ActionGroupId;
    UPROPERTY(BlueprintReadOnly) FGameplayTagContainer Facets;
    UPROPERTY(BlueprintReadOnly) TObjectPtr<UMythicStatusEffectDefinition> Definition;
    UPROPERTY(BlueprintReadOnly) int32 StackCount = 0;
    UPROPERTY(BlueprintReadOnly) float RemainingSeconds = 0;
    UPROPERTY(BlueprintReadOnly) float DamagePerTick = 0;
    UPROPERTY(BlueprintReadOnly) float ControlMagnitude = 0;
    // Private provenance. Do not expose a hidden applier or copy this into an offensive context.
    FGameplayEffectContextHandle RemovedContext;
};

/** A cleanse must remove the same group that was selected before the skill committed. */
class MYTHIC_API FMythicStatusGroupReservation : public TSharedFromThis<FMythicStatusGroupReservation> {
public:
    static TSharedPtr<FMythicStatusGroupReservation> Reserve(UMythicCombatComponent* Recipient,
        const TArray<const UMythicStatusEffectDefinition*>& Priority);
    ~FMythicStatusGroupReservation();
    FMythicStatusGroupRemoval Consume();
    bool IsCurrent() const;
    void Release();
private:
    bool ReadCurrent(FMythicTimedStatus &Out) const;
    void OnIncarnationEnded(UMythicEntityPresentationComponent&,const FMythicEntityPresentationInstance&) { bAvatarLeft = true; }
    TWeakObjectPtr<UMythicCombatComponent> Recipient;
    TWeakObjectPtr<AActor> Avatar;
    TWeakObjectPtr<UMythicEntityPresentationComponent> Presentation;
    FMythicEntityPresentationInstance Instance;
    TWeakObjectPtr<const UMythicStatusEffectDefinition> Definition;
    UE::MassAbilities::FEffectHandle Handle;
    FGameplayEffectContextHandle Context;
    bool bAvatarLeft = false;
    bool bReleased = false;
    bool bHadPresentation = false;
    FDelegateHandle IncarnationEnded;
};
