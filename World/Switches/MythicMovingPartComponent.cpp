#include "World/Switches/MythicMovingPartComponent.h"

#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "World/Switches/MythicMovingPartSubsystem.h"
#include "World/Switches/MythicSwitchComponent.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "PhysicsEngine/BodySetup.h"
#include "World/Props/MythicPropCell.h"
#include "World/Props/MythicPropCellTransformer.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicMovingPartComponent)

UMythicMovingPartComponent::UMythicMovingPartComponent() {
    Mobility = EComponentMobility::Movable;
    // The navigation mesh is built without the part. In play it blocks walking routes only where it stands.
    bCanEverAffectNavigation = false;
}

FTransform UMythicMovingPartComponent::FindPose(const FTransform& Rest, float Travel) const {
    FTransform Pose;
    Pose.Blend(FTransform::Identity, Moved, FMath::SmoothStep(0.f, 1.f, Travel));
    return Pose * Rest;
}

void UMythicMovingPartComponent::BeginPlay() {
    Super::BeginPlay();
    const auto* Switch = GetOwner()->FindComponentByClass<UMythicSwitchComponent>();
    auto* Parts = GetWorld()->GetSubsystem<UMythicMovingPartSubsystem>();
    if (Switch && Parts) Parts->Add(*this, Switch->FindKey(*GetOwner()));
}

void UMythicMovingPartComponent::EndPlay(const EEndPlayReason::Type Reason) {
    if (auto* Parts = GetWorld()->GetSubsystem<UMythicMovingPartSubsystem>()) Parts->Remove(*this);
    Super::EndPlay(Reason);
}

#if WITH_EDITOR
EDataValidationResult UMythicMovingPartComponent::IsDataValid(FDataValidationContext& Context) const {
    auto Result = Super::IsDataValid(Context);
    const auto Require = [&](bool bRight, const FText& Problem) {
        if (bRight) return;
        Context.AddError(Problem);
        Result = EDataValidationResult::Invalid;
    };
    Require(GetStaticMesh() != nullptr, NSLOCTEXT("MythicMovingPart", "Mesh", "Choose a Static Mesh for the moving part."));
    const auto* Body = GetStaticMesh() ? GetStaticMesh()->GetBodySetup() : nullptr;
    Require(!GetStaticMesh() || !IsQueryCollisionEnabled() || (Body && Body->AggGeom.GetElementCount() > 0), NSLOCTEXT("MythicMovingPart", "Shape",
        "Add simple collision to the mesh, or everybody walks through the part. If they should, set the part to No Collision."));
    Require(!Moved.Equals(FTransform::Identity), NSLOCTEXT("MythicMovingPart", "Moved",
        "Set Moved to where the part goes, such as a yaw of 90 for a door. It stands still now."));
    TArray<FText> Problems;
    UMythicPropCellTransformer::FindProblems(*this, Problems);
    for (const auto& Problem : Problems) Require(false, Problem);
    return Result;
}

void UMythicMovingPartCell::Take(UMythicMovingPartComponent& Part, const FMythicMovingPartSpot& Spot) {
    Part.SetRelativeTransform(FTransform::Identity);
    auto* Source = Sources.FindByPredicate([&Part](const FMythicMovingPartSource& Row) { return UMythicPropCell::HasSameSettings(*Row.Settings, Part); });
    if (!Source) {
        // Repeated cooks need the same name.
        const auto Name = FString::Printf(TEXT("MovingPart_%d"), Sources.Num());
        Part.Rename(*Name, this, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
        Source = &Sources.AddDefaulted_GetRef();
        Source->Settings = &Part;
    }
    Source->Spots.Add(Spot);
}
#endif
