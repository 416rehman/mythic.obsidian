#include "World/Sites/MythicSiteComponent.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "PhysicsEngine/BodySetup.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Sites/MythicWorldSites.h"
#include "WorldPartition/ActorInstanceGuids.h"
#if WITH_EDITOR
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
    Spot.Anchor = Spot.Pose.TransformPosition(AimPoint);
    if (!AimPoint.IsZero()) return Spot;
    FBox Body(ForceInit);
    Prop.ForEachComponent<UStaticMeshComponent>(false, [&Body](UStaticMeshComponent* Mesh) {
        if (Mesh->IsEditorOnly()) return;
        const auto& Pose = Mesh->GetComponentTransform();
        Body += Mesh->CalcBounds(Pose).GetBox();
        if (const auto* Collision = Mesh->GetBodySetup()) Body += Collision->AggGeom.CalcAABB(Pose);
    });
    // At least a centimeter above the top. Clients round the point, and a line of sight that grazes the prop is blocked.
    if (Body.IsValid) Spot.Anchor.Z += FMath::CeilToDouble(Body.Max.Z - Spot.Anchor.Z) + 1.;
    return Spot;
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
    UMythicPropCellTransformer::FindProblems(*this, Problems);
}

void UMythicSiteCell::Take(UMythicSiteComponent& Site, const FMythicSiteSpot& Spot) {
    auto* Source = Sources.FindByPredicate([&Site](const FMythicSiteSource& Row) {
        return UMythicPropCell::HasSameSettings(*Row.Settings, Site);
    });
    if (!Source) {
        // Repeated cooks need the same name.
        const auto Name = FString::Printf(TEXT("Site_%d"), Sources.Num());
        Site.Rename(*Name, this, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
        Source = &Sources.AddDefaulted_GetRef();
        Source->Settings = &Site;
    }
    Source->Spots.Add(Spot);
}
#endif
