#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "World/Death/MythicCorpseConfig.h"

namespace {
bool FitsRagdollRig(const USkeletalMeshComponent& Pose, const USkeletalMesh& Rig, const UPhysicsAsset& PhysicsAsset) {
    const USkeletalMesh* SourceMesh = Pose.GetSkeletalMeshAsset();
    if (!SourceMesh || !Pose.IsRegistered() || Pose.GetComponentSpaceTransforms().IsEmpty()) {
        return false;
    }
    const FReferenceSkeleton& Source = SourceMesh->GetRefSkeleton();
    const FReferenceSkeleton& Target = Rig.GetRefSkeleton();
    for (const USkeletalBodySetup* Body : PhysicsAsset.SkeletalBodySetups) {
        if (!Body) {
            return false;
        }
        int32 SourceBone = Source.FindBoneIndex(Body->BoneName);
        int32 TargetBone = Target.FindBoneIndex(Body->BoneName);
        if (SourceBone == INDEX_NONE || TargetBone == INDEX_NONE) {
            return false;
        }
        for (; SourceBone != INDEX_NONE && TargetBone != INDEX_NONE;
            SourceBone = Source.GetParentIndex(SourceBone), TargetBone = Target.GetParentIndex(TargetBone)) {
            if (Source.GetBoneName(SourceBone) != Target.GetBoneName(TargetBone)) {
                return false;
            }
        }
        if (SourceBone != TargetBone) {
            return false;
        }
    }
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFittedPoseDriverTest, "Mythic.Appearance.FittedPoseDriver",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicFittedPoseDriverTest::RunTest(const FString&) {
    auto* Catalog = UMythicAppearanceCatalog::Get();
    if (!TestNotNull(TEXT("Configured appearance catalog"), Catalog)) return false;
    const auto Init = UWorld::InitializationValues().CreateNavigation(false).CreateAISystem(false);
    auto* World = UWorld::CreateWorld(EWorldType::Editor, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("Fitted pose world"), World)) return false;
    auto* Owner = World->SpawnActor<AActor>();
    auto* Renderer = NewObject<UMythicAppearanceRenderer>(Owner);
    Renderer->Catalog = Catalog;
    for (bool bFemale : {false, true}) {
        Renderer->RenderedState = {};
        Renderer->CurrentParts.Reset();
        if (!TestTrue(TEXT("Real catalog resolves an ambient body"), Catalog->ResolveAmbientOutfit(314, bFemale, true, Renderer->RenderedState))) continue;
        USkeletalMeshComponent* Head = nullptr;
        for (const auto& Row : Renderer->RenderedState.Parts) {
            const auto* Definition = Catalog->FindPart(Row.Part);
            if (!TestNotNull(TEXT("Rendered part exists in catalog"), Definition)) continue;
            auto* Part = NewObject<USkeletalMeshComponent>(Owner);
            Renderer->CurrentParts.Add(Definition->Id, Part);
            if (Definition->Region != FName(TEXT("Head"))) continue;
            Head = Part;
            Head->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Head->SetSkeletalMeshAsset(Definition->Mesh.LoadSynchronous());
            Head->RegisterComponentWithWorld(World);
            Head->RefreshBoneTransforms();
        }
        auto* Pose = Renderer->GetWorldPoseDriver();
        TestTrue(TEXT("Selected driver is the actual equipped fitted head"), Head && Pose == Head);
        const auto* Model = FMythicCorpseConfig::Get().Rigs.Find(Renderer->RenderedState.Frame);
        const auto* Rig = Model ? Model->Mesh.LoadSynchronous() : nullptr;
        const auto* Physics = Rig ? Rig->GetPhysicsAsset() : nullptr;
        TestTrue(TEXT("Fitted head and corpse rig share the physics bone chains"), Pose && Rig && Physics && FitsRagdollRig(*Pose, *Rig, *Physics));
        if (Head) Head->DestroyComponent();
    }
    World->DestroyWorld(false);
    return true;
}
#endif
