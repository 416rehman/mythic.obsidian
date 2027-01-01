#include "MythicAppearanceMeshComponent.h"
#include "Algo/Unique.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Character/Appearance/MythicStance.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Settings/MythicPopulationSettings.h"

namespace {
// The stock Polyart parts round bind translations independently on export.
constexpr double AmbientBindTranslationTolerance = .002;
}

UMaterialInstanceDynamic* UMythicAppearanceMeshComponent::GetPaletteMaterial(int32 Slot,UMaterialInterface* Base) {
    if (Slot<0 || !Base) return nullptr;
    if (auto* Existing=PaletteMaterials.FindRef(Slot).Get()) {
        // Part bindings are immutable for this component. Updating this exact
        // instance also updates what the camera will restore after occlusion.
        return ensure(Existing->Parent==Base)?Existing:nullptr;
    }
    auto* Material=UMaterialInstanceDynamic::Create(Base,this);
    PaletteMaterials.Add(Slot,Material);
    SetMaterial(Slot,Material);
    return Material;
}

void UMythicAppearanceMeshComponent::Paint(const UMythicAppearanceCatalog& Catalog, const FMythicAppearancePartState& Look, const FMythicBodyShape& Body) {
    const auto* Part = Catalog.FindPart(Look.Part);
    if (!Part || !GetSkeletalMeshAsset()) return;
    TMap<int32, UMaterialInstanceDynamic*, TInlineSetAllocator<MythicAppearanceLimits::Channels>> Painted;
    for (const auto& Binding : Part->Materials) {
        const int32 Slot = GetMaterialIndex(Binding.Slot);
        if (Slot == INDEX_NONE) continue;
        auto* Material = Painted.FindRef(Slot);
        if (!Material) {
            Material = GetPaletteMaterial(Slot, Binding.Material.IsNull() ? GetSkeletalMeshAsset()->GetMaterials()[Slot].MaterialInterface.Get() : Binding.Material.Get());
            if (!Material) continue;
            Material->ClearParameterValues();
            UMythicPopulationSettings::Get().BaseCloth.Apply(*Material, Part->Id, Binding.Slot);
            Painted.Add(Slot, Material);
        }
        const auto* Color = Look.Colors.FindByPredicate([&Binding](const auto& Entry) { return Entry.Channel == Binding.Channel; });
        const auto* Palette = Color ? Catalog.FindPalette(Color->Palette, Binding.PaletteDomain) : nullptr;
        if (Palette) Palette->Apply(*Material, Body);
    }
}

bool UMythicAppearanceMeshComponent::ShareAmbientPoseWith(USkeletalMeshComponent& Leader) {
    const USkeletalMesh* FollowerMesh = GetSkeletalMeshAsset();
    const USkeletalMesh* LeaderMesh = Leader.GetSkeletalMeshAsset();
    if (!FollowerMesh || !LeaderMesh || !LeaderMesh->GetSkeleton() || FollowerMesh->GetSkeleton() != LeaderMesh->GetSkeleton()
        || FollowerMesh->HasActiveClothingAssets() || FollowerMesh->GetPostProcessAnimBlueprint() || !FollowerMesh->GetMorphTargets().IsEmpty()) {
        return false;
    }

    const FSkeletalMeshRenderData* RenderData = FollowerMesh->GetResourceForRendering();
    if (!RenderData || RenderData->LODRenderData.IsEmpty()) {
        return false;
    }

    const FReferenceSkeleton& FollowerSkeleton = FollowerMesh->GetRefSkeleton();
    const FReferenceSkeleton& LeaderSkeleton = LeaderMesh->GetRefSkeleton();
    TBitArray<> RequiredFollowerBones(false, FollowerSkeleton.GetNum());
    for (const FSkeletalMeshLODRenderData& LOD : RenderData->LODRenderData) {
        for (FBoneIndexType RequiredBone : LOD.RequiredBones) {
            if (!RequiredFollowerBones.IsValidIndex(RequiredBone)) {
                return false;
            }
            for (int32 Bone = RequiredBone; Bone != INDEX_NONE && !RequiredFollowerBones[Bone]; Bone = FollowerSkeleton.GetParentIndex(Bone)) {
                RequiredFollowerBones[Bone] = true;
            }
        }
    }

    TArray<FBoneIndexType> LeaderBones;
    for (TConstSetBitIterator<> It(RequiredFollowerBones); It; ++It) {
        const int32 FollowerBone = It.GetIndex();
        const int32 LeaderBone = LeaderSkeleton.FindBoneIndex(FollowerSkeleton.GetBoneName(FollowerBone));
        if (LeaderBone == INDEX_NONE) {
            return false;
        }
        const FTransform& LeaderBind = LeaderSkeleton.GetRefBonePose()[LeaderBone];
        const FTransform& FollowerBind = FollowerSkeleton.GetRefBonePose()[FollowerBone];
        if (!LeaderBind.GetTranslation().Equals(FollowerBind.GetTranslation(), AmbientBindTranslationTolerance)
            || !LeaderBind.GetRotation().Equals(FollowerBind.GetRotation(), UE_KINDA_SMALL_NUMBER)
            || !LeaderBind.GetScale3D().Equals(FollowerBind.GetScale3D(), UE_KINDA_SMALL_NUMBER)) {
            return false;
        }
        const int32 FollowerParent = FollowerSkeleton.GetParentIndex(FollowerBone);
        const int32 LeaderParent = LeaderSkeleton.GetParentIndex(LeaderBone);
        if (FollowerParent == INDEX_NONE ? LeaderParent != INDEX_NONE
            : LeaderParent == INDEX_NONE || FollowerSkeleton.GetBoneName(FollowerParent) != LeaderSkeleton.GetBoneName(LeaderParent)) {
            return false;
        }
        LeaderBones.Add(static_cast<FBoneIndexType>(LeaderBone));
    }
    if (LeaderBones.IsEmpty()) {
        return false;
    }

    AmbientLeaderBones = MoveTemp(LeaderBones);
    // The head evaluates the union of follower bones, so each follower can keep its own render LOD.
    bIgnoreLeaderPoseComponentLOD = true;
    SetLeaderPoseComponent(&Leader, true, false);
    SetComponentTickEnabled(false);
    return true;
}

void UMythicAppearanceMeshComponent::GetAdditionalRequiredBonesForLeader(int32 LODIndex, TArray<FBoneIndexType>& InOutRequiredBones) const {
    Super::GetAdditionalRequiredBonesForLeader(LODIndex, InOutRequiredBones);
    if (!AmbientLeaderBones.IsEmpty()) {
        InOutRequiredBones.Append(AmbientLeaderBones);
        InOutRequiredBones.Sort();
        InOutRequiredBones.SetNum(Algo::Unique(InOutRequiredBones), EAllowShrinking::No);
    }
}

void UMythicAppearanceMeshComponent::FinalizeBoneTransform() {
    // The visible parts copy the head pose after the buffers flip. The movement mesh stays untouched.
    if (bNeedToFlipSpaceBaseBuffers) {
        if (const auto Support = Stance.Pin()) Support->Fit(GetEditableComponentSpaceTransforms());
    }
    Super::FinalizeBoneTransform();
}
