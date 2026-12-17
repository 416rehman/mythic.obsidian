#pragma once

#include "Core/CameraNode.h"
#include "Core/CameraParameters.h"
#include "Nodes/CameraNodeTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "MythicOcclusionMaterialCameraNode.generated.h"

class UMaterialInterface;
class UPrimitiveComponent;

UCLASS(meta=(CameraNodeCategories="Collision"))
class MYTHIC_API UMythicOcclusionMaterialCameraNode : public UCameraNode {
    GENERATED_BODY()
public:
    UMythicOcclusionMaterialCameraNode();
    UPROPERTY(EditAnywhere, Category="Occlusion") TObjectPtr<UMaterialInterface> OcclusionTransparencyMaterial;
    UPROPERTY(EditAnywhere, Category="Occlusion") FFloatCameraParameter OcclusionSphereRadius;
    UPROPERTY(EditAnywhere, Category="Occlusion") TEnumAsByte<ECollisionChannel> OcclusionChannel = ECC_Camera;
    UPROPERTY(EditAnywhere, Category="Occlusion Target") ECameraNodeOriginPosition OcclusionTargetPosition = ECameraNodeOriginPosition::Pawn;
    UPROPERTY(EditAnywhere, Category="Occlusion Target") ECameraNodeSpace OcclusionTargetOffsetSpace = ECameraNodeSpace::World;
    UPROPERTY(EditAnywhere, Category="Occlusion Target") FVector3dCameraParameter OcclusionTargetOffset;
protected:
    virtual FCameraNodeEvaluatorPtr OnBuildEvaluator(FCameraNodeEvaluatorBuilder& Builder) const override;
};

/** Holds the materials displaced by local camera rigs across garbage collection, streaming and overlapping views. */
UCLASS()
class UMythicCameraOcclusionSubsystem : public UWorldSubsystem {
    GENERATED_BODY()
public:
    virtual void Deinitialize() override;
    int32 GetNumOccludedComponents() const { return Overrides.Num(); }
    bool IsFading(const AActor& Actor) const;
    void Apply(UPrimitiveComponent& Component, UMaterialInterface& Fade);
    void Release(TWeakObjectPtr<UPrimitiveComponent> Component, UMaterialInterface& Fade);
private:
    struct FOverride {
        TArray<TStrongObjectPtr<UMaterialInterface>> Originals;
        TArray<TWeakObjectPtr<UMaterialInterface>> Views;
    };
    TMap<TWeakObjectPtr<UPrimitiveComponent>, FOverride> Overrides;
};
