#pragma once

#include "AbilitySystemInterface.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "Net/UnrealNetwork.h"
#include "MythicAbilityNetworkTestTypes.generated.h"

/** The full replication control needs its own owner. A live NPC husk must stay server-only. */
UCLASS(NotBlueprintable, Hidden, Transient, NotPlaceable)
class AMythicAbilityNetworkReference final : public AActor, public IAbilitySystemInterface {
    GENERATED_BODY()

public:
    AMythicAbilityNetworkReference() {
        PrimaryActorTick.bCanEverTick = false;
        bAlwaysRelevant = true;
        SetActorEnableCollision(false);
        SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
        ASC = CreateDefaultSubobject<UMythicAbilitySystemComponent>(TEXT("AbilitySystemComponent"));
        ASC->SetIsReplicated(true);
        ASC->SetReplicationMode(EGameplayEffectReplicationMode::Full);
        CreateDefaultSubobject<UMythicAttributeSet_Offense>(TEXT("OffenseAttributes"));
    }

    virtual UAbilitySystemComponent *GetAbilitySystemComponent() const override { return ASC; }

    virtual void PostInitializeComponents() override {
        Super::PostInitializeComponents();
        ASC->InitAbilityActorInfo(this, this);
    }

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override {
        Super::GetLifetimeReplicatedProps(OutLifetimeProps);
        DOREPLIFETIME_CONDITION(AMythicAbilityNetworkReference, Index, COND_InitialOnly);
    }

    UPROPERTY()
    TObjectPtr<UMythicAbilitySystemComponent> ASC;

    UPROPERTY(Replicated)
    int32 Index = INDEX_NONE;
};
