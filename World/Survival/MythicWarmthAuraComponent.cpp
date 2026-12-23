#include "MythicWarmthAuraComponent.h"

#include "SurvivalTags.h"
#include "GAS/MythicCombatComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Controller.h"
#include "GAS/MythicTagComponent.h"

UMythicWarmthAuraComponent::UMythicWarmthAuraComponent() {
    PrimaryComponentTick.bCanEverTick = false;

    InitSphereRadius(WarmthRadius);
    SetCollisionProfileName(TEXT("OverlapAllDynamic"));
    SetGenerateOverlapEvents(true);
}

void UMythicWarmthAuraComponent::BeginPlay() {
    Super::BeginPlay();

    SetSphereRadius(WarmthRadius);

    if (!GetOwner() || !GetOwner()->HasAuthority()) {
        return;
    }

    OnComponentBeginOverlap.AddDynamic(this, &UMythicWarmthAuraComponent::OnAuraBeginOverlap);
    OnComponentEndOverlap.AddDynamic(this, &UMythicWarmthAuraComponent::OnAuraEndOverlap);

    TArray<AActor *> Overlapping;
    GetOverlappingActors(Overlapping, APawn::StaticClass());
    for (AActor *Actor : Overlapping) {
        if (UMythicCombatComponent *ASC = ResolvePlayerASC(Actor)) {
            UMythicTagComponent::Add(*ASC, FGameplayTagContainer(TAG_Status_Warm));
            WarmedASCs.Add(ASC);
        }
    }
}

void UMythicWarmthAuraComponent::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    for (const TWeakObjectPtr<UMythicCombatComponent> &WeakASC : WarmedASCs) {
        if (UMythicCombatComponent *ASC = WeakASC.Get()) {
            UMythicTagComponent::Remove(*ASC, FGameplayTagContainer(TAG_Status_Warm));
        }
    }
    WarmedASCs.Reset();

    if (GetOwner() && GetOwner()->HasAuthority()) {
        OnComponentBeginOverlap.RemoveDynamic(this, &UMythicWarmthAuraComponent::OnAuraBeginOverlap);
        OnComponentEndOverlap.RemoveDynamic(this, &UMythicWarmthAuraComponent::OnAuraEndOverlap);
    }

    Super::EndPlay(EndPlayReason);
}

void UMythicWarmthAuraComponent::OnAuraBeginOverlap(UPrimitiveComponent *, AActor *OtherActor,
                                                    UPrimitiveComponent *, int32,
                                                    bool, const FHitResult &) {
    UMythicCombatComponent *ASC = ResolvePlayerASC(OtherActor);
    if (!ASC || WarmedASCs.Contains(ASC)) {
        return;
    }
    UMythicTagComponent::Add(*ASC, FGameplayTagContainer(TAG_Status_Warm));
    WarmedASCs.Add(ASC);
}

void UMythicWarmthAuraComponent::OnAuraEndOverlap(UPrimitiveComponent *, AActor *OtherActor,
                                                  UPrimitiveComponent *, int32) {
    UMythicCombatComponent *ASC = ResolvePlayerASC(OtherActor);
    if (!ASC || !WarmedASCs.Contains(ASC)) {
        return;
    }
    UMythicTagComponent::Remove(*ASC, FGameplayTagContainer(TAG_Status_Warm));
    WarmedASCs.Remove(ASC);
}

UMythicCombatComponent *UMythicWarmthAuraComponent::ResolvePlayerASC(AActor *Actor) {
    return UMythicCombatComponent::Find(Cast<APawn>(Actor));
}
