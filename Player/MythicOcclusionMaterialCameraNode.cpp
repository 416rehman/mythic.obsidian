#include "Player/MythicOcclusionMaterialCameraNode.h"

#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Core/BuiltInCameraVariables.h"
#include "Core/CameraEvaluationContext.h"
#include "Core/CameraNodeEvaluatorBuilder.h"
#include "Core/CameraParameterReader.h"
#include "Core/CameraSystemEvaluator.h"
#include "Core/RootCameraNode.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"

void UMythicCameraOcclusionSubsystem::Deinitialize() {
    TArray<TWeakObjectPtr<UPrimitiveComponent>> Components;
    Overrides.GetKeys(Components);
    for (const auto& Key : Components) {
        const auto Views = Overrides.FindChecked(Key).Views;
        for (int32 Index = Views.Num() - 1; Index >= 0; --Index)
            if (auto* Fade = Views[Index].Get()) Release(Key, *Fade);
    }
    Overrides.Reset();
    Super::Deinitialize();
}

bool UMythicCameraOcclusionSubsystem::IsFading(const AActor& Actor) const {
    for (const auto& Entry : Overrides) {
        if (const auto* Part = Entry.Key.Get(); Part && Part->GetOwner() == &Actor) return true;
    }
    return false;
}

void UMythicCameraOcclusionSubsystem::Apply(UPrimitiveComponent& Component, UMaterialInterface& Fade) {
    // A component material override would fade every instance in the batch.
    if (Component.IsA<UInstancedStaticMeshComponent>() || Component.IsA<UInstancedSkinnedMeshComponent>()) return;
    const int32 Count = Component.GetNumMaterials();
    if (Count == 0) return;
    auto& Entry = Overrides.FindOrAdd(&Component);
    if (Entry.Views.Contains(&Fade)) return;
    auto* Previous = Entry.Views.IsEmpty() ? nullptr : Entry.Views.Last().Get();
    Entry.Views.Add(&Fade);
    Entry.Originals.SetNum(Count);
    for (int32 Slot = 0; Slot < Count; ++Slot) {
        auto* Material = Component.GetMaterial(Slot);
        if (!Previous || Material != Previous) Entry.Originals[Slot].Reset(Material);
        Component.SetMaterial(Slot, &Fade);
    }
}

void UMythicCameraOcclusionSubsystem::Release(TWeakObjectPtr<UPrimitiveComponent> Key, UMaterialInterface& Fade) {
    auto* Entry = Overrides.Find(Key);
    if (!Entry || Entry->Views.IsEmpty()) return;
    const bool bOnTop = Entry->Views.Last() == &Fade;
    Entry->Views.Remove(&Fade);
    if (auto* Component = Key.Get(); bOnTop && Component && !Component->IsBeingDestroyed()) {
        const int32 Count = FMath::Min(Component->GetNumMaterials(), Entry->Originals.Num());
        for (int32 Slot = 0; Slot < Count; ++Slot) {
            if (Component->GetMaterial(Slot) != &Fade) continue;
            auto* Material = Entry->Views.IsEmpty() ? Entry->Originals[Slot].Get() : Entry->Views.Last().Get();
            Component->SetMaterial(Slot, IsValid(Material) ? Material : nullptr);
        }
    }
    if (Entry->Views.IsEmpty()) Overrides.Remove(Key);
}

namespace UE::Cameras {
class FMythicOcclusionEvaluator : public FCameraNodeEvaluator {
    UE_DECLARE_CAMERA_NODE_EVALUATOR(, FMythicOcclusionEvaluator)
public:
    ~FMythicOcclusionEvaluator() {
        if (auto* System = Occlusion.Get(); System && Fade.IsValid())
            for (const auto& Key : Hidden) System->Release(Key, *Fade);
    }
protected:
    void OnInitialize(const FCameraNodeEvaluatorInitializeParams& Params, FCameraNodeEvaluationResult&) override {
        SetNodeEvaluatorFlags(ECameraNodeEvaluatorFlags::None);
        const auto* Node = GetCameraNodeAs<UMythicOcclusionMaterialCameraNode>();
        Radius.Initialize(Node->OcclusionSphereRadius);
        Offset.Initialize(Node->OcclusionTargetOffset);
        if (Params.EvaluationContext && Node->OcclusionTransparencyMaterial) {
            auto* PC = Params.EvaluationContext->GetPlayerController();
            UObject* Owner = Params.EvaluationContext->GetOwner();
            UWorld* World = PC ? PC->GetWorld() : (Owner ? Owner->GetWorld() : nullptr);
            if (!World) return;
            Fade.Reset(UMaterialInstanceDynamic::Create(Node->OcclusionTransparencyMaterial, Owner));
            Occlusion = World->GetSubsystem<UMythicCameraOcclusionSubsystem>();
        }
    }

    void OnRun(const FCameraNodeEvaluationParams& Params, FCameraNodeEvaluationResult& Result) override {
        auto* System = Occlusion.Get();
        if (!System || !Fade.IsValid() || !Params.EvaluationContext || Params.EvaluationType != ECameraNodeEvaluationType::Standard) return;
        auto* World = System->GetWorld();
        FTraceDatum Hits;
        if (Pending.IsValid() && World->QueryTraceData(Pending, Hits)) {
            TSet<TWeakObjectPtr<UPrimitiveComponent>> Next;
            for (const auto& Hit : Hits.OutHits) Collect(Hit.GetComponent(), Next);
            for (const auto& Key : Hidden) if (!Next.Contains(Key)) System->Release(Key, *Fade);
            for (const auto& Key : Next) if (!Hidden.Contains(Key) && Key.IsValid()) System->Apply(*Key.Get(), *Fade);
            Hidden = MoveTemp(Next);
        }
        const auto* Node = GetCameraNodeAs<UMythicOcclusionMaterialCameraNode>();
        FCameraRigEvaluationInfo ActiveRig;
        if (Params.Evaluator && Params.Evaluator->GetRootNodeEvaluator())
            Params.Evaluator->GetRootNodeEvaluator()->GetActiveCameraRigInfo(ActiveRig);
        const auto& Active = ActiveRig.EvaluationContext ? ActiveRig.EvaluationContext : Params.EvaluationContext;
        const auto* PC = Active->GetPlayerController();
        const APawn* Pawn = PC ? PC->GetPawnOrSpectator() : nullptr;
        const auto CameraSpace = [&](ECameraNodeSpace Space, FTransform& Transform) {
            switch (Space) {
            case ECameraNodeSpace::Pawn:
                if (!Pawn) return false;
                Transform = Pawn->GetActorTransform();
                break;
            case ECameraNodeSpace::Pivot: {
                const auto& Pivot = FBuiltInCameraVariables::Get().YawPitchDefinition;
                const auto* Joint = Result.CameraRigJoints.GetJoints().FindByPredicate([&](const FCameraRigJoint& J){ return J.VariableID == Pivot; });
                Transform = Joint ? Joint->Transform : Active->GetInitialResult().CameraPose.GetTransform();
                break;
            }
            case ECameraNodeSpace::ActiveContext: Transform = Active->GetInitialResult().CameraPose.GetTransform(); break;
            case ECameraNodeSpace::OwningContext: Transform = Params.EvaluationContext->GetInitialResult().CameraPose.GetTransform(); break;
            case ECameraNodeSpace::CameraPose: Transform = Result.CameraPose.GetTransform(); break;
            case ECameraNodeSpace::World: Transform = FTransform::Identity; break;
            default: return false;
            }
            return true;
        };
        // Both engine enums share the same five origins. World exists only for offsets.
        static_assert(uint8(ECameraNodeOriginPosition::Pawn) == uint8(ECameraNodeSpace::Pawn));
        FTransform Target;
        if (!CameraSpace(static_cast<ECameraNodeSpace>(Node->OcclusionTargetPosition), Target)) return;
        FVector End = Target.GetLocation();
        const FVector Delta = Offset.Get(Result.VariableTable);
        FTransform OffsetSpace;
        if (!Delta.IsZero() && CameraSpace(Node->OcclusionTargetOffsetSpace, OffsetSpace))
            End += OffsetSpace.TransformVectorNoScale(Delta);
        FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicCameraOcclusion), false, Pawn);
        // The camera stays on its character when control passes to a mount.
        if (const auto* Camera = Cast<UActorComponent>(Active->GetOwner()); Camera && Camera->GetOwner() != Pawn) {
            Query.AddIgnoredActor(Camera->GetOwner());
        }
        Pending = World->AsyncSweepByChannel(EAsyncTraceType::Multi, Result.CameraPose.GetLocation(), End, FQuat::Identity,
            Node->OcclusionChannel, FCollisionShape::MakeSphere(FMath::Max(0.f, Radius.Get(Result.VariableTable))), Query);
    }
private:
    static void Collect(UPrimitiveComponent* Component, TSet<TWeakObjectPtr<UPrimitiveComponent>>& Out) {
        if (!IsValid(Component) || Out.Contains(Component)) return;
        Out.Add(Component);
        for (USceneComponent* Child : Component->GetAttachChildren()) Collect(Cast<UPrimitiveComponent>(Child), Out);
    }
    TCameraParameterReader<float> Radius;
    TCameraParameterReader<FVector3d> Offset;
    TWeakObjectPtr<UMythicCameraOcclusionSubsystem> Occlusion;
    TStrongObjectPtr<UMaterialInstanceDynamic> Fade;
    TSet<TWeakObjectPtr<UPrimitiveComponent>> Hidden;
    FTraceHandle Pending;
};
UE_DEFINE_CAMERA_NODE_EVALUATOR(FMythicOcclusionEvaluator)
}

UMythicOcclusionMaterialCameraNode::UMythicOcclusionMaterialCameraNode() {
    OcclusionSphereRadius.Value = 10.f;
}

FCameraNodeEvaluatorPtr UMythicOcclusionMaterialCameraNode::OnBuildEvaluator(FCameraNodeEvaluatorBuilder& Builder) const {
    return Builder.BuildEvaluator<UE::Cameras::FMythicOcclusionEvaluator>();
}
