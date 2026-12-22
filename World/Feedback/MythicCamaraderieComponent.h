#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "MassAbilities/Timeline.h"
#include "MythicCamaraderieComponent.generated.h"

class UGameplayEffect;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMythicOnCamaraderieChanged, int32, Stacks);

/** Gives a player the authored ally effect while teammates are near. */
UCLASS(ClassGroup = (Mythic), meta = (BlueprintSpawnableComponent))
class MYTHIC_API UMythicCamaraderieComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicCamaraderieComponent();

    /** Nearby allies counted by the live effect. Zero while no effect is active. */
    UFUNCTION(BlueprintPure, Category = "Coop|Camaraderie")
    int32 GetCamaraderieStacks() const { return CurrentStacks; }

    UPROPERTY(BlueprintAssignable, Category = "Coop|Camaraderie")
    FMythicOnCamaraderieChanged OnCamaraderieChanged;

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    // Only the owner receives it. PlayerState reaches every client, and the count reveals where allies are.
    UPROPERTY(ReplicatedUsing = OnRep_Stacks, BlueprintReadOnly, Category = "Coop|Camaraderie")
    int32 CurrentStacks = 0;

    UFUNCTION()
    void OnRep_Stacks();

private:
    void Sample();

    uint64 SampleCadenceHandle = 0;
    UE::MassAbilities::FEffectHandle Held;
    int32 SampledAllies = 0;

    UPROPERTY()
    TSubclassOf<UGameplayEffect> Effect;
};
