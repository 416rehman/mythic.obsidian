
#include "Itemization/Inventory/Fragments/Passive/PlaceableFragment.h"

#if WITH_EDITOR
#include "Itemization/Storage/MythicContainerComponent.h"
#include "Misc/DataValidation.h"
#include "World/Props/MythicPropCellTransformer.h"
#include "World/Props/MythicPropLayout.h"
#endif

const UPlaceableFragment *UPlaceableFragment::Find(const UMythicItemInstance *Item) {
    UItemDefinition *Definition = Item ? Item->GetItemDefinition() : nullptr;
    return Definition ? UItemDefinition::GetFragment<UPlaceableFragment>(Definition) : nullptr;
}

float UPlaceableFragment::GetMinSurfaceNormalZ() const {
    const float ClampedDegrees = FMath::Clamp(MaxGroundSlopeDegrees, 0.0f, 90.0f);
    return FMath::Cos(FMath::DegreesToRadians(ClampedDegrees));
}

EPlaceablePlacementResult UPlaceableFragment::EvaluatePlacement(const FPlaceablePlacementQuery &Query) const {
    return EvaluatePlacement(Query, MaxPlacementReach, GetMinSurfaceNormalZ(), bRequireGroundSurface);
}

EPlaceablePlacementResult UPlaceableFragment::EvaluatePlacement(const FPlaceablePlacementQuery &Query,
                                                                const float MaxReach,
                                                                const float MinSurfaceNormalZ,
                                                                const bool bRequireGround) {
    if (bRequireGround && !Query.bDidHitSurface) {
        return EPlaceablePlacementResult::NoSurface;
    }

    if (Query.DistanceFromInstigator > MaxReach) {
        return EPlaceablePlacementResult::OutOfReach;
    }

    if (bRequireGround && Query.SurfaceNormalZ < MinSurfaceNormalZ) {
        return EPlaceablePlacementResult::SurfaceTooSteep;
    }

    if (Query.bHasBlockingOverlap) {
        return EPlaceablePlacementResult::Obstructed;
    }

    return EPlaceablePlacementResult::Valid;
}

EPlaceableDeployResult UPlaceableFragment::PlanDeploy(const bool bAuthorizedInventory,
                                                      const bool bSlotHasPlaceableItem,
                                                      const bool bHasDeployedClass,
                                                      const EPlaceablePlacementResult Placement) {
    if (!bAuthorizedInventory) {
        return EPlaceableDeployResult::NotAuthorized;
    }

    if (!bSlotHasPlaceableItem) {
        return EPlaceableDeployResult::SlotEmpty;
    }

    if (!bHasDeployedClass) {
        return EPlaceableDeployResult::NoDeployedClass;
    }

    if (Placement != EPlaceablePlacementResult::Valid) {
        return EPlaceableDeployResult::PlacementInvalid;
    }

    return EPlaceableDeployResult::Deployed;
}

FPlaceablePlacementQuery UPlaceableFragment::BuildPlacementQuery(const bool bDidHit,
                                                                const FVector &ImpactPoint,
                                                                const FVector &ImpactNormal,
                                                                const FVector &TraceEnd,
                                                                const FVector &InstigatorLocation,
                                                                const bool bHasBlockingOverlap) {
    FPlaceablePlacementQuery Query;
    Query.bDidHitSurface = bDidHit;

    const FVector CandidatePoint = bDidHit ? ImpactPoint : TraceEnd;

    Query.SurfaceNormalZ = bDidHit ? ImpactNormal.Z : 1.0f;

    Query.DistanceFromInstigator = FVector::Dist2D(InstigatorLocation, CandidatePoint);

    Query.bHasBlockingOverlap = bHasBlockingOverlap;
    return Query;
}

FPlaceablePreview UPlaceableFragment::DescribePlacement(const EPlaceablePlacementResult Result) {
    FPlaceablePreview Preview;
    switch (Result) {
    case EPlaceablePlacementResult::Valid:
        Preview.bCanConfirm = true;
        Preview.TintColor = FLinearColor::Green;
        Preview.Reason = FText::GetEmpty();
        break;
    case EPlaceablePlacementResult::NoSurface:
        Preview.bCanConfirm = false;
        Preview.TintColor = FLinearColor::Red;
        Preview.Reason = NSLOCTEXT("Placeable", "PlacementNoSurface", "No surface to place on");
        break;
    case EPlaceablePlacementResult::OutOfReach:
        Preview.bCanConfirm = false;
        Preview.TintColor = FLinearColor::Red;
        Preview.Reason = NSLOCTEXT("Placeable", "PlacementOutOfReach", "Out of reach");
        break;
    case EPlaceablePlacementResult::SurfaceTooSteep:
        Preview.bCanConfirm = false;
        Preview.TintColor = FLinearColor::Red;
        Preview.Reason = NSLOCTEXT("Placeable", "PlacementTooSteep", "Surface too steep");
        break;
    case EPlaceablePlacementResult::Obstructed:
        Preview.bCanConfirm = false;
        Preview.TintColor = FLinearColor::Red;
        Preview.Reason = NSLOCTEXT("Placeable", "PlacementObstructed", "Blocked");
        break;
    default:
        Preview.bCanConfirm = false;
        Preview.TintColor = FLinearColor::Red;
        break;
    }
    return Preview;
}

FText UPlaceableFragment::DescribeDeployFailure(const EPlaceableDeployResult DeployResult,
                                                const EPlaceablePlacementResult PlacementResult) {
    switch (DeployResult) {
    case EPlaceableDeployResult::NotAuthorized:
        return NSLOCTEXT("Placeable", "DeployNotAuthorized", "You can't build here");
    case EPlaceableDeployResult::PlacementInvalid:
        return DescribePlacement(PlacementResult).Reason;
    case EPlaceableDeployResult::Deployed:
    case EPlaceableDeployResult::SlotEmpty:
    case EPlaceableDeployResult::NoDeployedClass:
    default:
        return FText::GetEmpty();
    }
}

#if WITH_EDITOR
EDataValidationResult UPlaceableFragment::IsDataValid(FDataValidationContext &Context) const {
    TArray<FText> Problems;
    UClass *Prop = DeployedActorClass.LoadSynchronous();
    if (!HasDeployment()) {
        Problems.Add(NSLOCTEXT("Placeable", "NoDeployment", "Choose a Deployed Actor Class or tick Livestock Pen. An item needs exactly one of them."));
    } else if (Prop) {
        UMythicPropCellTransformer::FindProblems(*Prop->GetDefaultObject<AActor>(), Problems);
        const auto *Site = FMythicPropLayout(*Prop).Site;
        const auto *Container = Cast<UMythicContainerComponent>(Site);
        if (Container && !Container->Stock.Tables.IsEmpty()) {
            Problems.Add(FText::Format(NSLOCTEXT("Placeable", "FreeGoods", "Clear the stock tables of {0}. Putting it down again would fill it for free."),
                Prop->GetDisplayNameText()));
        }
        if (!Site) {
            Problems.Add(FText::Format(NSLOCTEXT("Placeable", "NoSite", "Give {0} a site such as Mythic Storage. Players use its prompt, and pack it up there."),
                Prop->GetDisplayNameText()));
        }
    } else if (!bLivestockPen) {
        Problems.Add(NSLOCTEXT("Placeable", "MissingProp", "The Deployed Actor Class no longer exists. Choose another."));
    }
    for (const FText &Problem : Problems) Context.AddError(Problem);
    return CombineDataValidationResults(Super::IsDataValid(Context),
        Problems.IsEmpty() ? EDataValidationResult::Valid : EDataValidationResult::Invalid);
}
#endif
