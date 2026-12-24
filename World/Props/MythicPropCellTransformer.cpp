#include "World/Props/MythicPropCellTransformer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicPropCellTransformer)

#if WITH_EDITOR
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LocalLightComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMeshActor.h"
#include "FXSystemComponent.h"
#include "ISMPartition/ISMComponentBatcher.h"
#include "ISMPartition/ISMComponentDescriptor.h"
#include "PhysicsEngine/BodySetup.h"
#include "World/Props/MythicPropCell.h"
#include "World/Props/MythicPropScheduleComponent.h"
#include "World/Props/MythicPropSubsystem.h"
#include "World/Sites/MythicSiteComponent.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionRuntimeCellTransformerISM.h"

#define LOCTEXT_NAMESPACE "MythicProp"

namespace {
/** Meshes that can share one component. The engine's description leaves out the last three settings. */
struct FMeshKey {
    explicit FMeshKey(const UStaticMeshComponent& Mesh)
        : StepUp(Mesh.CanCharacterStepUpOn), DrawDistance(Mesh.LDMaxDrawDistance), Tags(Mesh.ComponentTags) {
        Shared.InitFrom(&Mesh);
    }

    void InitComponent(UInstancedStaticMeshComponent& Instances) const {
        Shared.InitComponent(&Instances);
        Instances.CanCharacterStepUpOn = StepUp;
        Instances.ComponentTags = Tags;
        if (DrawDistance > 0.f) Instances.SetCullDistances(0, FMath::CeilToInt32(DrawDistance));
    }

    bool operator==(const FMeshKey& Other) const = default;
    friend uint32 GetTypeHash(const FMeshKey& Key) { return GetTypeHash(Key.Shared); }

    FISMComponentDescriptor Shared;
    TEnumAsByte<ECanBeCharacterBase> StepUp;
    float DrawDistance;
    TArray<FName> Tags;
};

FText ReadName(const UActorComponent& Part) {
    auto Name = Part.GetName();
    Name.RemoveFromEnd(UActorComponent::ComponentTemplateNameSuffix);
    return FText::FromString(Name);
}

FText ReadName(const AActor& Prop) {
    return Prop.IsTemplate() ? Prop.GetClass()->GetDisplayNameText() : FText::FromString(Prop.GetActorLabel());
}

bool Burns(const UActorComponent& Part) {
    return Part.IsA<ULocalLightComponent>() || Part.IsA<UFXSystemComponent>();
}

bool CanShare(const UActorComponent& Part) {
    if (Part.IsEditorOnly() || Burns(Part) || Part.IsA<UMythicPropScheduleComponent>() || Part.IsA<UMythicSiteComponent>()
        || Part.GetClass() == USceneComponent::StaticClass()) return true;
    const auto* Mesh = ExactCast<UStaticMeshComponent>(&Part);
    return Mesh && Mesh->IsVisible() && !Mesh->BodyInstance.bSimulatePhysics;
}

void ForEachPart(const AActor& Prop, TFunctionRef<bool(const UActorComponent*)> Visit) {
    if (Prop.IsTemplate()) {
        AActor::ForEachComponentOfActorClassDefault(Prop.GetClass(), UActorComponent::StaticClass(), Visit);
        return;
    }
    for (const auto* Part : Prop.GetComponents()) {
        if (Part && !Visit(Part)) return;
    }
}

/** The mesh whose collision would stop a player's sight of the aim point, or null. */
const UStaticMeshComponent* FindMeshAroundAim(const AActor& Prop) {
    FVector Aim = FVector::ZeroVector;
    ForEachPart(Prop, [&Aim](const UActorComponent* Part) {
        if (const auto* Site = Cast<UMythicSiteComponent>(Part)) Aim = Site->AimPoint;
        return Aim.IsZero();
    });
    if (Aim.IsZero()) return nullptr;
    const UStaticMeshComponent* Found = nullptr;
    ForEachPart(Prop, [&](const UActorComponent* Part) {
        const auto* Mesh = Cast<UStaticMeshComponent>(Part);
        const auto* Body = Mesh && Mesh->GetStaticMesh() ? Mesh->GetStaticMesh()->GetBodySetup() : nullptr;
        if (!Body || Mesh->GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block) return true;
        const auto Pose = Prop.IsTemplate() ? Mesh->GetRelativeTransform() : Mesh->GetComponentTransform().GetRelativeTransform(Prop.GetActorTransform());
        if (Body->GetShortestDistanceToPoint(Aim, Pose, true) <= 0.f) Found = Mesh;
        return !Found;
    });
    return Found;
}
}

FText UMythicPropCellTransformer::FindObstacle(const AActor& Prop) const {
    const auto* Native = GetParentNativeClass(Prop.GetClass());
    const bool bPlacedMesh = Native == AStaticMeshActor::StaticClass() && Prop.IsRootComponentStatic();
    if (Native != AActor::StaticClass() && !bPlacedMesh) return LOCTEXT("Native", "Its parent class runs code of its own.");
    if (Prop.GetIsReplicated()) return LOCTEXT("Replicated", "It replicates. Turn off Replicates.");
    if (Prop.IsHidden() || Prop.IsEditorOnly() || Prop.IsChildActor() || !Prop.Children.IsEmpty()
        || Prop.ActorHasTag(NAME_CellTransformerIgnoreActor)) return LOCTEXT("Excluded", "It is hidden, for the editor only, part of another actor or tagged to stay out.");
    for (const auto* Class = Prop.GetClass(); Class != Native; Class = Class->GetSuperClass()) {
        if (IsBlueprintActorWithLogic(Class->GetDefaultObject<AActor>())) {
            return FText::Format(LOCTEXT("Graph", "{0} has a graph. Remove its nodes, functions, interfaces and dispatchers. A Mythic Prop Schedule can switch its lights and effects."),
                Class->GetDisplayNameText());
        }
    }
    FText Obstacle;
    ForEachPart(Prop, [&Obstacle](const UActorComponent* Part) {
        if (CanShare(*Part)) return true;
        Obstacle = FText::Format(LOCTEXT("Part", "{0} cannot be shared. A prop holds visible static meshes without physics, lights, effects, a Mythic Prop Schedule and a site such as Mythic Storage."),
            ReadName(*Part));
        return false;
    });
    return Obstacle;
}

void UMythicPropCellTransformer::FindProblems(const AActor& Prop, TArray<FText>& Problems) {
    if (const auto Obstacle = GetDefault<UMythicPropCellTransformer>()->FindObstacle(Prop); !Obstacle.IsEmpty()) {
        Problems.Add(FText::Format(LOCTEXT("StaysActor", "Every copy of {0} stays an actor in play. {1}"), ReadName(Prop), Obstacle));
    }
    ForEachPart(Prop, [&Problems](const UActorComponent* Part) {
        const auto* Scene = Burns(*Part) ? CastChecked<USceneComponent>(Part) : nullptr;
        if (Scene && UMythicPropSubsystem::ReadDrawDistance(*Scene) <= 0.f) {
            Problems.Add(FText::Format(LOCTEXT("Unlimited", "Set a max draw distance on {0}. Without one, every loaded copy stays on however far away it is."),
                ReadName(*Part)));
        }
        return true;
    });
    if (const auto* Mesh = FindMeshAroundAim(Prop)) {
        Problems.Add(FText::Format(LOCTEXT("Aim", "Move Aim Point outside {0}, such as in front of it. Inside its collision, the prop hides its own prompt."),
            ReadName(*Mesh)));
    }
    auto* Partition = Prop.IsTemplate() ? nullptr : Prop.GetWorld()->GetWorldPartition();
    if (Partition && !Partition->HasRuntimeCellTransformerOfType(StaticClass())) {
        Problems.Add(FText::Format(LOCTEXT("Map", "{0} keeps every prop as an actor. In World Settings, add Mythic Props to Runtime Cells Transformer Stack."),
            FText::FromString(Prop.GetWorld()->GetName())));
    }
}

void UMythicPropCellTransformer::FindProblems(const UActorComponent& Part, TArray<FText>& Problems) {
    // A component inside a Blueprint has no owner. Its class default object stands in for one.
    const auto* Class = Part.GetTypedOuter<UClass>();
    const auto* Prop = Part.GetOwner() ? Part.GetOwner() : Class ? Cast<AActor>(Class->GetDefaultObject()) : nullptr;
    if (Prop) FindProblems(*Prop, Problems);
}

TSet<AActor*> UMythicPropCellTransformer::FindProps(const ULevel& Level) const {
    TSet<AActor*> Props;
    for (AActor* Actor : Level.Actors) {
        if (IsValid(Actor) && FindObstacle(*Actor).IsEmpty()) Props.Add(Actor);
    }
    // An attached actor follows its parent, so a group is shared whole or not at all.
    for (int32 Count = 0; Count != Props.Num();) {
        Count = Props.Num();
        for (AActor* Actor : Level.Actors) {
            AActor* Parent = IsValid(Actor) ? Actor->GetAttachParentActor() : nullptr;
            if (!Parent || Props.Contains(Actor) == Props.Contains(Parent)) continue;
            Props.Remove(Actor);
            Props.Remove(Parent);
        }
    }
    return Props;
}

void UMythicPropCellTransformer::Transform(ULevel* Level) {
    const auto Props = FindProps(*Level);
    TMap<FMeshKey, FISMComponentBatcher> Meshes;
    UMythicPropCell* Cell = nullptr;
    UMythicSiteCell* Sites = nullptr;
    for (auto& Slot : Level->Actors) {
        AActor* Prop = Slot;
        if (!Props.Contains(Prop)) continue;
        const auto* Schedule = Prop->FindComponentByClass<UMythicPropScheduleComponent>();
        auto Spot = Schedule ? Schedule->MakeSpot(Prop->GetActorLocation()) : FMythicPropSpot();
        TInlineComponentArray<USceneComponent*> Parts(Prop);
        for (auto* Part : Parts) Part->UpdateComponentToWorld();
        if (auto* Site = Prop->FindComponentByClass<UMythicSiteComponent>()) {
            if (!Sites) {
                Sites = NewObject<UMythicSiteCell>(Level);
                Level->AddAssetUserData(Sites);
            }
            Sites->Take(*Site, Site->MakeSpot(*Prop));
        }
        // A part keeps its place when its parent moves to the cell.
        for (auto* Part : Parts) Part->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
        for (auto* Part : Parts) {
            if (Part->IsEditorOnly()) continue;
            if (const auto* Mesh = Cast<UStaticMeshComponent>(Part)) {
                Meshes.FindOrAdd(FMeshKey(*Mesh)).Add(Mesh);
            } else if (Burns(*Part)) {
                if (!Cell) {
                    Cell = NewObject<UMythicPropCell>(Level);
                    Level->AddAssetUserData(Cell);
                }
                Spot.Pose = Part->GetComponentTransform();
                Cell->Take(*Part, Spot);
            }
        }
        Slot = nullptr;
    }
    Level->Actors.Remove(nullptr);
    if (Meshes.IsEmpty()) return;

    auto* Host = NewObject<AWorldPartitionAutoInstancedActor>(Level);
    for (const auto& [Key, Batch] : Meshes) {
        auto* Instances = NewObject<UInstancedStaticMeshComponent>(Host);
        Key.InitComponent(*Instances);
        Batch.InitComponent(Instances);
        Instances->SetMobility(EComponentMobility::Static);
        Instances->SetWorldTransform(FTransform::Identity);
        if (!Host->GetRootComponent()) Host->SetRootComponent(Instances);
        Host->AddInstanceComponent(Instances);
    }
    Level->Actors.Add(Host);
}

#undef LOCTEXT_NAMESPACE
#endif
