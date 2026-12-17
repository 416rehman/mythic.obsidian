#pragma once

#include "World/Entity/MythicEntityPresentationState.h"

struct FMythicNpcView;

// Resolve afresh for each read. A Mass bubble can drop or replace the backing row between frames.
class MYTHIC_API FMythicEntityPresentationView {
public:
    FMythicEntityPresentationView(UWorld* World, FMythicEntityPresentationInstance Instance,
        UMythicEntityPresentationComponent* KnownComponent = nullptr);

    bool IsValid() const { return Component || Npc; }
    bool IsVisible() const;
    bool IsNpcFighting() const;
    AActor* GetOwner() const;
    UMythicEntityPresentationComponent* GetComponent() const { return Component; }
    FMythicEntityPresentationInstance GetPresentationInstance() const;
    FVector GetPresentationAnchorWorldLocation() const;
    FVector GetInteractionWorldLocation() const;
    FMythicPublicIdentitySnapshot GetPublicIdentitySnapshot() const;
    FGameplayTag GetBestiaryPage() const;
    FMythicPublicVitalitySnapshot GetPublicVitalitySnapshot() const;
    float GetPublicHealthFraction() const;
    TConstArrayView<FMythicObservableFactItem> GetObservableFactsView() const;
    TConstArrayView<FMythicPublicStatusPresentationItem> GetPublicStatusesView() const;

private:
    UWorld* World;
    UMythicEntityPresentationComponent* Component = nullptr;
    const FMythicNpcView* Npc = nullptr;
    TOptional<FMythicObservableFactItem> Behavior;
};
