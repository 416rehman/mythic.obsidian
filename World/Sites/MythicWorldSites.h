#pragma once

#include "Mass/EntityHandle.h"
#include "UObject/PrimaryAssetId.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicWorldSites.generated.h"

struct FMassEntityManager;
struct FMythicSiteSpot;
class UMythicLivingWorldSubsystem;
class UMythicSiteComponent;

/** A fixed place players can act on without an actor, such as a pen's gate or a chest. */
struct MYTHIC_API FMythicWorldSite {
    FTransform Pose;
    FPrimaryAssetId Identity;
    /** Centimeters from the ground to the point players aim at. */
    uint16 AnchorHeight = 0;
    /** Answers for the actions players can take here. */
    TWeakObjectPtr<UObject> Provider;
    /** Null for a site made in play. */
    TWeakObjectPtr<const UMythicSiteComponent> Settings;
    /** Set while a viewer is near. */
    FMassEntityHandle View;

    /** The point players aim at. It is just above the prop, so the prop never hides it. */
    FVector GetAnchor() const { return Pose.GetLocation() + FVector(0., 0., AnchorHeight); }
};

/** Every site in the loaded part of the world, by place. Only sites near a viewer have a Mass row. */
UCLASS()
class MYTHIC_API UMythicWorldSites final : public UObject {
    GENERATED_BODY()

public:
    /** Raised before a site leaves, as when its streaming cell unloads. */
    DECLARE_MULTICAST_DELEGATE_OneParam(FOnLeaving, const FMythicEntityId&);
    FOnLeaving OnLeaving;

    /** Reads the sites of every loaded level and follows the ones that stream. */
    void Start();
    void Stop();

    static FMythicEntityId MakeId(const FGuid& Placement);
    bool Add(const UMythicSiteComponent& Settings, const FMythicSiteSpot& Spot);
    bool Add(const FMythicEntityId& Id, FMythicWorldSite Site);
    void Remove(const FMythicEntityId& Id);

    const FMythicWorldSite* Find(const FMythicEntityId& Id) const { return Sites.Find(Id); }
    FMassEntityHandle FindView(const FMythicEntityId& Id) const;
    bool IsEmpty() const { return Sites.IsEmpty(); }

    /** Visits the sites within Reach centimeters on the ground until Visit returns false. */
    void VisitNear(const FVector& Location, double Reach, TFunctionRef<bool(const FMythicEntityId&, const FMythicWorldSite&)> Visit) const;

    /** Shows one site at once. False when its identity cannot be shown. */
    bool Show(FMassEntityManager& Manager, const FMythicEntityId& Id);

    /** Shows the sites around the viewers and retires the rest. */
    void Update(FMassEntityManager& Manager, TConstArrayView<FVector> Eyes);

private:
    void AddLevel(ULevel* Level, UWorld* World);
    void RemoveLevel(ULevel* Level, UWorld* World);
    void Show(FMassEntityManager& Manager, TConstArrayView<FMythicEntityId> Arrivals);
    void Hide(FMassEntityManager& Manager, TConstArrayView<FMassEntityHandle> Retiring);

    TMap<FMythicEntityId, FMythicWorldSite> Sites;
    TMultiMap<FIntPoint, FMythicEntityId> Sectors;
    TSet<FIntPoint> VisibleSectors;
    TSet<FIntPoint> NextSectors;
    /** Sectors that gained a site since the last update. */
    TSet<FIntPoint> GrownSectors;
};
