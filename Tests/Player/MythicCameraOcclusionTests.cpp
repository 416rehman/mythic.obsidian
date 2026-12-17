#if WITH_DEV_AUTOMATION_TESTS
#include "Player/MythicOcclusionMaterialCameraNode.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "UObject/GarbageCollection.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCameraOcclusionRestoreTest, "Mythic.Camera.Occlusion.StreamedMaterials",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCameraOcclusionRestoreTest::RunTest(const FString&) {
    TStrongObjectPtr<UWorld> World(NewObject<UWorld>());
    TStrongObjectPtr<UMythicCameraOcclusionSubsystem> Occlusion(NewObject<UMythicCameraOcclusionSubsystem>(World.Get()));
    TStrongObjectPtr<UStaticMeshComponent> Mesh(NewObject<UStaticMeshComponent>());
    Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    if (!TestTrue(TEXT("World mesh has a material slot"), Mesh->GetNumMaterials() > 0)) return false;
    auto* Base = UMaterial::GetDefaultMaterial(MD_Surface);
    TWeakObjectPtr<UMaterialInterface> Original(UMaterialInstanceDynamic::Create(Base, Mesh.Get()));
    TStrongObjectPtr<UMaterialInstanceDynamic> First(UMaterialInstanceDynamic::Create(Base, World.Get()));
    TStrongObjectPtr<UMaterialInstanceDynamic> Second(UMaterialInstanceDynamic::Create(Base, World.Get()));
    Mesh->SetMaterial(0, Original.Get());
    TStrongObjectPtr<UInstancedStaticMeshComponent> Instances(NewObject<UInstancedStaticMeshComponent>());
    Instances->SetStaticMesh(Mesh->GetStaticMesh());
    auto* SharedMaterial = Instances->GetMaterial(0);
    Occlusion->Apply(*Instances, *First);
    TestTrue(TEXT("One hit cannot fade the entire batch"), Instances->GetMaterial(0) == SharedMaterial
        && Occlusion->GetNumOccludedComponents() == 0);
    Occlusion->Apply(*Mesh, *First);
    Occlusion->Apply(*Mesh, *Second);
    CollectGarbage(RF_NoFlags);
    TestTrue(TEXT("Streaming GC retains the displaced dynamic material"), Original.IsValid());
    Occlusion->Release(Mesh.Get(), *First);
    TestTrue(TEXT("An overlapping camera retains its fade"), Mesh->GetMaterial(0) == Second.Get());
    Occlusion->Release(Mesh.Get(), *Second);
    TestTrue(TEXT("The last camera restores the same live material"), Original.IsValid() && Mesh->GetMaterial(0) == Original.Get());
    Occlusion->Apply(*Mesh, *First);
    Mesh->SetMaterial(0, Base);
    Occlusion->Release(Mesh.Get(), *First);
    TestTrue(TEXT("Camera cleanup preserves a newly assigned gameplay material"), Mesh->GetMaterial(0) == Base);
    return true;
}
#endif
