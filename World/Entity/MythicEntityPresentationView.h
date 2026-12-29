#pragma once

#include "World/Entity/MythicEntityPresentationState.h"

struct FMythicNpcView;
class UItemDefinition;

// Resolve afresh for each read. A Mass bubble can drop or replace the backing row between frames.
class MYTHIC_API FMythicEntityPresentationView {
public:
    FMythicEntityPresentationView(UWorld* World, FMythicEntityPresentationInstance Instance,
        UMythicEntityPresentationComponent* KnownComponent = nullptr);

    bool IsValid() const { return Component || Npc; }
    bool IsVisible() const;
    bool IsNpcFighting() const;
    /** True for a chest, a stall or an item on the ground, which has no actor. */
    bool IsSite() const;
    bool IsBody() const;
    /** True for a body with nothing left to take. */
    bool IsEmptyBody() const;
    /** What this is when it is an item on the ground, or null. */
    const UItemDefinition* GetLooseItem() const;
    AActor* GetOwner() const;
    UMythicEntityPresentationComponent* GetComponent() const { return Component; }
    FMythicEntityPresentationInstance GetPresentationInstance() const;
    FVector GetPresentationAnchorWorldLocation() const;
    FVector GetInteractionWorldLocation() const;
    static FVector LookPoint(const AActor* Body, const FVector& Contact, const FVector& Eye, const FVector& Forward);
    /** How far it spreads around that point, in centimeters. */
    float GetContactRadius() const;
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
