#pragma once

#include "Mass/EntityHandle.h"
#include "Mass/MythicNpcFlightPath.h"
#include "UObject/PrimaryAssetId.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "World/Farming/MythicCropLook.h"
#include "MythicWorldSites.generated.h"

struct FMassEntityManager;
struct FMythicNpcFrame;
struct FMythicSiteSpot;
class UMythicEntityIdentityDefinition;
class UMythicLivingWorldSubsystem;
class UMythicSiteComponent;

/** A fixed place players can act on without an actor, such as a pen's gate or a chest. */
struct MYTHIC_API FMythicWorldSite {
    FTransform Pose;
    FPrimaryAssetId Identity;
    /** Common point for aiming and reach. Authored sites put it just outside their collision. */
    FVector Anchor = FVector::ZeroVector;
    /** Height from the contact point to the top of a freestanding mesh. */
    uint16 ContactHalfHeight = 0;
    /** Answers for the actions players can take here. */
    TWeakObjectPtr<UObject> Provider;
    /** Null for a pen, which has no prop. */
    TWeakObjectPtr<const UMythicSiteComponent> Settings;
    /** The item that lies here or that a player put down as a prop. None for a place that the level or the world brought. */
    FName Item;
    /** True for an item on the ground, which has a mesh but no collision. */
    bool bLoose = false;
    /** The one player who can see this. Invalid when everyone can. */
    FMythicEntityId OnlyFor;
    /** What viewers see of a body that lies here, at rest. Null for every other site. */
    TSharedPtr<const FMythicNpcFrame> Body;
    /** True for a body with nothing left to take. */
    bool bEmpty = false;
    /** What grows on a farm plot. */
    TOptional<FMythicCropLook> Crop;
    /** How a dropped item reached this place. */
    TOptional<FMythicNpcFlightPath> Throw;
    /** Set while a viewer is near. */
    FMassEntityHandle View;

    /** A site that shows the Stationary Mesh of its identity, with the prompt just above it. */
    static FMythicWorldSite MakeStone(UMythicEntityIdentityDefinition& Identity, const FVector& Place, UObject& Provider);
};

/** Every site in the loaded part of the world, by place. Only sites near a viewer have a Mass row. */
UCLASS()
class MYTHIC_API UMythicWorldSites final : public UObject {
    GENERATED_BODY()

public:
    DECLARE_MULTICAST_DELEGATE_OneParam(FOnSiteChange, const FMythicEntityId&);

    /** Raised once a site can be found. */
    FOnSiteChange OnArrived;
    /** Raised before a site leaves, as when its streaming cell unloads. */
    FOnSiteChange OnLeaving;

    /** Reads the sites of every loaded level and follows the ones that stream. */
    void Start();
    void Stop();

    static FMythicEntityId MakeId(const FGuid& Placement);
    bool Add(const UMythicSiteComponent& Settings, const FMythicSiteSpot& Spot);
    bool Add(const FMythicEntityId& Id, FMythicWorldSite Site);
    void Remove(const FMythicEntityId& Id);
    /** Lets everyone see a site that one player could see. */
    void Reveal(const FMythicEntityId& Id);
    /** Tells viewers that nothing is left to take from a body. */
    void MarkEmpty(const FMythicEntityId& Id);
    /** Tells viewers what grows on a farm plot now. Nothing leaves it bare. */
    void ShowCrop(const FMythicEntityId& Id, const TOptional<FMythicCropLook>& Crop);

    const FMythicWorldSite* Find(const FMythicEntityId& Id) const { return Sites.Find(Id); }
    FMassEntityHandle FindView(const FMythicEntityId& Id) const;
    /** The site behind what a viewer sees, or null when it has left. */
    const FMythicWorldSite* Resolve(FMythicEntityPresentationInstance Subject, FMythicEntityId& Id) const;
    /** Whether this player may see what stands there. */
    bool IsFor(FMythicEntityPresentationInstance Subject, const AController* Viewer) const;
    bool IsEmpty() const { return Sites.IsEmpty(); }

    void VisitAll(TFunctionRef<void(const FMythicEntityId&, const FMythicWorldSite&)> Visit) const {
        for (const auto& [Id, Site] : Sites) Visit(Id, Site);
    }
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
