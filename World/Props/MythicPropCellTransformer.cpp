#include "World/Props/MythicPropCellTransformer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicPropCellTransformer)

#if WITH_EDITOR
#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LocalLightComponent.h"
#include "Engine/DecalActor.h"
#include "Engine/Level.h"
#include "Engine/StaticMeshActor.h"
#include "ISMPartition/ISMComponentBatcher.h"
#include "PhysicsEngine/BodySetup.h"
#include "World/Areas/MythicAreaComponent.h"
#include "World/Influence/MythicInfluenceSourceComponent.h"
#include "World/Influence/MythicInfluenceSubsystem.h"
#include "World/LivingWorld/Spawn/MythicSpawnPointComponent.h"
#include "World/Props/MythicPropCell.h"
#include "World/Props/MythicPropLayout.h"
#include "World/Props/MythicPropScheduleComponent.h"
#include "World/Props/MythicPropSubsystem.h"
#include "World/Sites/MythicSiteComponent.h"
#include "World/Switches/MythicMovingPartComponent.h"
#include "World/Switches/MythicSwitchComponent.h"
#include "WorldPartition/ActorInstanceGuids.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionRuntimeCellTransformerISM.h"

#define LOCTEXT_NAMESPACE "MythicProp"

namespace {
FText ReadName(const UActorComponent& Part) {
    auto Name = Part.GetName();
    Name.RemoveFromEnd(UActorComponent::ComponentTemplateNameSuffix);
    return FText::FromString(Name);
}

FText ReadName(const AActor& Prop) {
    return Prop.IsTemplate() ? Prop.GetClass()->GetDisplayNameText() : FText::FromString(Prop.GetActorLabel());
}

/** A part that is only a place with settings. */
bool IsPlace(const UActorComponent& Part) {
    return Part.IsA<UMythicAreaComponent>() || Part.IsA<UMythicSpawnPointComponent>();
}

bool CanShare(const UActorComponent& Part) {
    if (Part.IsEditorOnly() || FMythicPropLayout::Burns(Part) || Part.IsA<UMythicPropScheduleComponent>() || Part.IsA<UMythicSiteComponent>()
        || Part.IsA<UMythicInfluenceSourceComponent>()
        || IsPlace(Part) || Part.GetClass() == USceneComponent::StaticClass()) return true;
    // A decal that fades out over time also destroys the actor that holds it.
    if (const auto* Decal = Cast<UDecalComponent>(&Part)) return Decal->GetFadeStartDelay() + Decal->GetFadeDuration() <= 0.f;
    const bool bKnown = Part.GetClass() == UStaticMeshComponent::StaticClass() || Part.IsA<UMythicMovingPartComponent>();
    const auto* Mesh = Cast<UStaticMeshComponent>(&Part);
    return bKnown && Mesh->IsVisible() && !Mesh->BodyInstance.bSimulatePhysics;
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

/** The mesh whose collision would stop a player's sight of the aim point, or null. A moving part never does. */
const UStaticMeshComponent* FindMeshAroundAim(const AActor& Prop) {
    FVector Aim = FVector::ZeroVector;
    ForEachPart(Prop, [&Aim](const UActorComponent* Part) {
        if (const auto* Site = Cast<UMythicSiteComponent>(Part)) Aim = Site->AimPoint;
        return Aim.IsZero();
    });
    if (Aim.IsZero()) return nullptr;
    const UStaticMeshComponent* Found = nullptr;
    ForEachPart(Prop, [&](const UActorComponent* Part) {
        const auto* Mesh = Part->IsA<UMythicMovingPartComponent>() ? nullptr : Cast<UStaticMeshComponent>(Part);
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
    if (Native != AActor::StaticClass() && Native != ADecalActor::StaticClass() && !bPlacedMesh) return LOCTEXT("Native", "Its parent class runs code of its own.");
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
        Obstacle = FText::Format(LOCTEXT("Part", "{0} cannot be shared. A prop holds visible static meshes without physics, a Mythic Moving Part, lights, effects, decals that stay, a Mythic Influence Source, a Mythic Prop Schedule, a site such as Mythic Storage, an area such as Mythic Secret and a Mythic Spawn Point."),
            ReadName(*Part));
        return false;
    });
    return Obstacle;
}

void UMythicPropCellTransformer::FindProblems(const AActor& Prop, TArray<FText>& Problems) {
    if (const auto Obstacle = GetDefault<UMythicPropCellTransformer>()->FindObstacle(Prop); !Obstacle.IsEmpty()) {
        Problems.Add(FText::Format(LOCTEXT("StaysActor", "Every copy of {0} stays an actor in play. {1}"), ReadName(Prop), Obstacle));
    }
    bool bSwitch = false;
    ForEachPart(Prop, [&bSwitch](const UActorComponent* Part) {
        bSwitch |= Part->IsA<UMythicSwitchComponent>();
        return !bSwitch;
    });
    ForEachPart(Prop, [&Problems, bSwitch](const UActorComponent* Part) {
        const auto* Moving = Cast<UMythicMovingPartComponent>(Part);
        if (Moving && !bSwitch) {
            Problems.Add(FText::Format(LOCTEXT("NoSwitch", "Add a Mythic Switch to this prop. Nothing moves {0} without one."), ReadName(*Part)));
        }
        const auto* Scene = FMythicPropLayout::Burns(*Part) ? CastChecked<USceneComponent>(Part) : nullptr;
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
    TMap<FMythicPropMeshKey, FISMComponentBatcher> Meshes;
    UMythicPropCell* Cell = nullptr;
    UMythicSiteCell* Sites = nullptr;
    UMythicMovingPartCell* Moving = nullptr;
    for (auto& Slot : Level->Actors) {
        AActor* Prop = Slot;
        if (!Props.Contains(Prop)) continue;
        const auto* Schedule = Prop->FindComponentByClass<UMythicPropScheduleComponent>();
        TInlineComponentArray<USceneComponent*> Parts(Prop);
        for (auto* Part : Parts) Part->UpdateComponentToWorld();
        const auto TakePlace = [Level, &Sites](UActorComponent& Part, const FMythicSiteSpot& Place) {
            if (!Sites) {
                Sites = NewObject<UMythicSiteCell>(Level);
                Level->AddAssetUserData(Sites);
            }
            Sites->Take(Part, Place);
        };
        auto* Site = Prop->FindComponentByClass<UMythicSiteComponent>();
        // The site leaves its prop below, so the moving parts need its key first.
        const auto* Switch = Cast<UMythicSwitchComponent>(Site);
        const auto SwitchKey = Switch ? Switch->FindKey(*Prop) : FGuid();
        if (Site) TakePlace(*Site, Site->MakeSpot(*Prop));
        const FMythicSiteSpot Here{FActorInstanceGuid::GetActorInstanceGuid(*Prop), Prop->GetActorTransform()};
        if (auto* Influence = Prop->FindComponentByClass<UMythicInfluenceSourceComponent>()) TakePlace(*Influence, Here);
        // A part keeps its place when its parent moves to the cell.
        for (auto* Part : Parts) Part->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
        for (auto* Part : Parts) {
            if (Part->IsEditorOnly()) continue;
            if (auto* Leaf = Cast<UMythicMovingPartComponent>(Part)) {
                if (!Moving) {
                    Moving = NewObject<UMythicMovingPartCell>(Level);
                    Level->AddAssetUserData(Moving);
                }
                Moving->Take(*Leaf, {SwitchKey, Leaf->GetComponentTransform()});
            } else if (const auto* Mesh = Cast<UStaticMeshComponent>(Part)) {
                Meshes.FindOrAdd(FMythicPropMeshKey(*Mesh)).Add(Mesh);
            } else if (FMythicPropLayout::NeedsCamera(*Part)) {
                if (!Cell) {
                    Cell = NewObject<UMythicPropCell>(Level);
                    Level->AddAssetUserData(Cell);
                }
                const bool bTimed = Schedule && FMythicPropLayout::Burns(*Part);
                auto Spot = bTimed ? Schedule->MakeSpot(Prop->GetActorLocation()) : FMythicPropSpot();
                Spot.Pose = Part->GetComponentTransform();
                if (const auto* Light = Cast<ULocalLightComponent>(Part)) {
                    // A server never loads the light itself, but it has to know who stands in it.
                    auto& Lit = *NewObject<UMythicInfluenceSourceComponent>();
                    Lit.Influences = {UMythicInfluenceSubsystem::MakeLight(*Light)};
                    if (Schedule) Lit.DayTimes = Schedule->DayTimes;
                    if (Lit.Influences[0].IsValid()) TakePlace(Lit, {Here.Id, Spot.Pose});
                }
                Cell->Take(*Part, Spot);
            } else if (IsPlace(*Part)) {
                const FMythicSiteSpot Place{FActorInstanceGuid::GetActorInstanceGuid(*Prop), Part->GetComponentTransform()};
                Part->SetRelativeTransform(FTransform::Identity);
                TakePlace(*Part, Place);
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
