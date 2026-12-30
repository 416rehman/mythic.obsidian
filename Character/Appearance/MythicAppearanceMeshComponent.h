#pragma once

#include "CoreMinimal.h"
#include "Components/SkeletalMeshComponent.h"
#include "MythicAppearanceMeshComponent.generated.h"

class UMaterialInstanceDynamic;
class UMythicAppearanceCatalog;
class FMythicPortraitStance;
struct FMythicAppearancePartState;
struct FMythicBodyShape;

/** Own the underlying palette even while a camera temporarily replaces the slot. */
UCLASS(Transient)
class MYTHIC_API UMythicAppearanceMeshComponent : public USkeletalMeshComponent {
    GENERATED_BODY()
public:
    UMaterialInstanceDynamic* GetPaletteMaterial(int32 Slot, UMaterialInterface* Base);
    UMaterialInstanceDynamic* FindPaletteMaterial(int32 Slot) const { return PaletteMaterials.FindRef(Slot); }
    /** Colors this part. Several colors can share one material. */
    void Paint(const UMythicAppearanceCatalog& Catalog, const FMythicAppearancePartState& Look, const FMythicBodyShape& Body);
    bool ShareAmbientPoseWith(USkeletalMeshComponent& Leader);
    virtual void GetAdditionalRequiredBonesForLeader(int32 LODIndex, TArray<FBoneIndexType>& InOutRequiredBones) const override;
    void SetStance(const TSharedPtr<FMythicPortraitStance>& Pose) { Stance = Pose; }
    virtual void FinalizeBoneTransform() override;

private:
    TWeakPtr<FMythicPortraitStance> Stance;

    // Outer alone is not a GC reference. GameplayCameras retains original materials
    // as raw pointers while occluded, so mesh lifetime must retain these instances.
    UPROPERTY(Transient) TMap<int32,TObjectPtr<UMaterialInstanceDynamic>> PaletteMaterials;
    TArray<FBoneIndexType> AmbientLeaderBones;
};
