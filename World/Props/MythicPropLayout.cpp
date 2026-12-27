#include "World/Props/MythicPropLayout.h"

#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LocalLightComponent.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMesh.h"
#include "FXSystemComponent.h"
#include "PhysicsEngine/BodySetup.h"
#include "World/Influence/MythicInfluenceSourceComponent.h"
#include "World/Props/MythicPropScheduleComponent.h"
#include "World/Sites/MythicSiteComponent.h"

FMythicPropMeshKey::FMythicPropMeshKey(const UStaticMeshComponent& Mesh)
    : StepUp(Mesh.CanCharacterStepUpOn), DrawDistance(Mesh.LDMaxDrawDistance), Tags(Mesh.ComponentTags) {
    Shared.InitFrom(&Mesh);
}

void FMythicPropMeshKey::InitComponent(UInstancedStaticMeshComponent& Instances) const {
    Shared.InitComponent(&Instances);
    Instances.CanCharacterStepUpOn = StepUp;
    Instances.ComponentTags = Tags;
    if (DrawDistance > 0.f) Instances.SetCullDistances(0, FMath::CeilToInt32(DrawDistance));
}

bool FMythicPropLayout::Burns(const UActorComponent& Part) {
    return Part.IsA<ULocalLightComponent>() || Part.IsA<UFXSystemComponent>();
}

bool FMythicPropLayout::NeedsCamera(const UActorComponent& Part) {
    return Burns(Part) || Part.IsA<UDecalComponent>();
}

TArray<FAreaNavModifier> FMythicPropLayout::FindObstacles(const FTransform& Pose) const {
    TArray<FAreaNavModifier> Obstacles;
    for (const auto& [Mesh, Place] : Meshes) {
        if (Mesh->CanEverAffectNavigation()) AddObstacles(*Mesh, Place * Pose, Obstacles);
    }
    return Obstacles;
}

void FMythicPropLayout::AddObstacles(const UStaticMeshComponent& Mesh, const FTransform& Pose, TArray<FAreaNavModifier>& Obstacles,
    TSubclassOf<UNavArea> Area) {
    const auto* Shape = Mesh.GetStaticMesh().Get();
    const auto* Collision = Shape ? Shape->GetBodySetup() : nullptr;
    if (!Collision || !Mesh.IsQueryCollisionEnabled() || Mesh.GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block) return;
    const auto Block = [&](const FBox& Box) {
        Obstacles.Add(FAreaNavModifier(Box, Pose, Area).SetIncludeAgentHeight(true));
    };
    const auto& Shapes = Collision->AggGeom;
    for (const auto& Box : Shapes.BoxElems) Block(Box.CalcAABB(FTransform::Identity, 1.f));
    for (const auto& Sphere : Shapes.SphereElems) Block(Sphere.CalcAABB(FTransform::Identity, 1.f));
    for (const auto& Capsule : Shapes.SphylElems) Block(Capsule.CalcAABB(FTransform::Identity, 1.f));
    for (const auto& Hull : Shapes.ConvexElems) Block(Hull.CalcAABB(FTransform::Identity, FVector::OneVector));
}

FMythicPropLayout::FMythicPropLayout(UClass& Prop) {
    auto* Blueprint = Cast<UBlueprintGeneratedClass>(&Prop);
    TArray<const UBlueprintGeneratedClass*> Classes;
    UBlueprintGeneratedClass::GetGeneratedClassesHierarchy(&Prop, Classes);
    TMap<FName, FTransform> Places;
    TOptional<FTransform> Root;
    TFunction<void(const USCS_Node&, const FTransform*)> Add = [&](const USCS_Node& Node, const FTransform* Parent) {
        const auto* Part = Node.GetActualComponentTemplate(Blueprint);
        auto Pose = Parent ? *Parent : FTransform::Identity;
        if (const auto* Scene = Cast<USceneComponent>(Part)) {
            if (Parent) {
                Pose = Scene->GetRelativeTransform() * *Parent;
            } else {
                // The root stands where the copy stands, so only its scale counts.
                Pose.SetScale3D(Scene->GetRelativeScale3D());
                Root = Pose;
            }
        }
        Places.Add(Node.GetVariableName(), Pose);
        for (const auto* Child : Node.GetChildNodes()) Add(*Child, &Pose);
        if (!Part || Part->IsEditorOnly()) return;
        if (NeedsCamera(*Part)) {
            Flames.Add({CastChecked<USceneComponent>(Part), Pose});
        } else if (const auto* Mesh = Cast<UStaticMeshComponent>(Part)) {
            Meshes.Add({Mesh, Pose});
            Body += UMythicSiteComponent::MeasureMesh(*Mesh, Pose);
        } else if (const auto* PartSite = Cast<UMythicSiteComponent>(Part)) {
            Site = PartSite;
        } else if (const auto* PartSchedule = Cast<UMythicPropScheduleComponent>(Part)) {
            Schedule = PartSchedule;
        } else if (const auto* PartInfluence = Cast<UMythicInfluenceSourceComponent>(Part)) {
            Influence = PartInfluence;
        }
    };
    // A child Blueprint attaches its parts to those of its parent, so parents come first.
    for (int32 Index = Classes.Num() - 1; Index >= 0; --Index) {
        const auto* Script = Classes[Index]->SimpleConstructionScript.Get();
        if (!Script) continue;
        for (const auto* Node : Script->GetRootNodes()) {
            const auto* Parent = Places.Find(Node->ParentComponentOrVariableName);
            Add(*Node, Parent ? Parent : Root.GetPtrOrNull());
        }
    }
}
