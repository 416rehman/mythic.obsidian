#include "World/Sites/MythicSiteComponent.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "PhysicsEngine/BodySetup.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Sites/MythicWorldSites.h"
#include "WorldPartition/ActorInstanceGuids.h"
#if WITH_EDITOR
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Misc/DataValidation.h"
#include "World/Props/MythicPropCell.h"
#include "World/Props/MythicPropCellTransformer.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicSiteComponent)

namespace {
UMythicWorldSites* FindSites(const UActorComponent& Site) {
    const auto* World = Site.GetWorld();
    const auto* Living = World && World->GetNetMode() != NM_Client ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    return Living ? Living->GetSites() : nullptr;
}
}

FMythicSiteSpot UMythicSiteComponent::MakeSpot(const AActor& Prop) const {
    FMythicSiteSpot Spot;
    Spot.Id = FActorInstanceGuid::GetActorInstanceGuid(Prop);
    Spot.Pose = Prop.GetActorTransform();
    FBox Body(ForceInit);
    Prop.ForEachComponent<UStaticMeshComponent>(false, [&Body](UStaticMeshComponent* Mesh) {
        if (!Mesh->IsEditorOnly()) Body += MeasureMesh(*Mesh, Mesh->GetComponentTransform());
    });
    Spot.Anchor = FindAnchor(Spot.Pose, Body);
    return Spot;
}

FVector UMythicSiteComponent::FindAnchor(const FTransform& Pose, const FBox& Body) const {
    auto Anchor = Pose.TransformPosition(AimPoint);
    // At least a centimeter above the top. Clients round the point, and a line of sight that grazes the prop is blocked.
    if (AimPoint.IsZero() && Body.IsValid) Anchor.Z += FMath::CeilToDouble(Body.Max.Z - Anchor.Z) + 1.;
    return Anchor;
}

FBox UMythicSiteComponent::MeasureMesh(const UStaticMeshComponent& Mesh, const FTransform& Pose) {
    auto Body = Mesh.CalcBounds(Pose).GetBox();
    const auto* Shape = Mesh.GetStaticMesh().Get();
    if (const auto* Collision = Shape ? Shape->GetBodySetup() : nullptr) Body += Collision->AggGeom.CalcAABB(Pose);
    return Body;
}

void UMythicSiteComponent::BeginPlay() {
    Super::BeginPlay();
    if (auto* Sites = FindSites(*this)) Sites->Add(*this, MakeSpot(*GetOwner()));
}

void UMythicSiteComponent::EndPlay(const EEndPlayReason::Type Reason) {
    if (auto* Sites = FindSites(*this)) Sites->Remove(UMythicWorldSites::MakeId(FActorInstanceGuid::GetActorInstanceGuid(*GetOwner())));
    Super::EndPlay(Reason);
}

#if WITH_EDITOR
EDataValidationResult UMythicSiteComponent::IsDataValid(FDataValidationContext& Context) const {
    TArray<FText> Problems;
    FindProblems(Problems);
    for (const auto& Problem : Problems) Context.AddError(Problem);
    return CombineDataValidationResults(Super::IsDataValid(Context),
        Problems.IsEmpty() ? EDataValidationResult::Valid : EDataValidationResult::Invalid);
}

void UMythicSiteComponent::FindProblems(TArray<FText>& Problems) const {
    if (!UMythicEntityIdentityDefinition::ResolvePrimaryAssetId(Identity).IsValid()) {
        Problems.Add(NSLOCTEXT("MythicSite", "Identity", "Choose an Identity. It gives the name players read."));
    }
    const auto Ownership = GetOwnership();
    if (Ownership.BelongsTo == EMythicPropertyOf::Faction && !Ownership.Faction.IsValid()) {
        Problems.Add(NSLOCTEXT("MythicSite", "OwnerFaction", "Ownership says that it belongs to a faction. Choose which one."));
    }
    double Range = UE_BIG_NUMBER;
    for (TFieldIterator<FObjectProperty> It(GetClass()); It; ++It) {
        const auto* Action = Cast<UMythicContextActionDefinition>(It->GetObjectPropertyValue_InContainer(this));
        if (!Action || Action->RangePolicy != EMythicContextActionRangePolicy::DefinitionRange) continue;
        Range = FMath::Min<double>(Range, Action->MaximumRangeCentimeters);
    }
    for (int32 Index = 0; Index < Places.Num(); ++Index) {
        const double Distance = FVector::DistXY(Places[Index], AimPoint);
        if (Distance > Range) {
            Problems.Add(FText::Format(NSLOCTEXT("MythicSite", "PlaceOutOfRange",
                "Places entry {0} is {1} cm from the aim point, but an action here reaches only {2} cm. Move it closer."),
                Index, FMath::RoundToInt(Distance), FMath::RoundToInt(Range)));
        }
        if (Places.Find(Places[Index]) < Index) {
            Problems.Add(FText::Format(NSLOCTEXT("MythicSite", "PlaceTwice",
                "Places entry {0} is the same spot as an earlier one. Move it, so that two people do not stand in each other."), Index));
        }
    }
    UMythicPropCellTransformer::FindProblems(*this, Problems);
}

void UMythicSiteCell::Take(UActorComponent& Part, const FMythicSiteSpot& Spot) {
    auto* Source = Sources.FindByPredicate([&Part](const FMythicSiteSource& Row) {
        return UMythicPropCell::HasSameSettings(*Row.Settings, Part);
    });
    if (!Source) {
        // Repeated cooks need the same name.
        const auto Name = FString::Printf(TEXT("Site_%d"), Sources.Num());
        Part.Rename(*Name, this, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
        Source = &Sources.AddDefaulted_GetRef();
        Source->Settings = &Part;
    }
    Source->Spots.Add(Spot);
}
#endif
