#include "Mass/MythicMassVisualHandoff.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "MassSkinnedMeshRepresentationTypes.h"

void MythicMassVisualHandoff::SetDrawVisibility(bool bVisible, bool bWasVisible, FTransform& Current, FTransform& Previous) {
    if (!bVisible) Current.SetScale3D(FVector::ZeroVector);
    if (!bVisible || !bWasVisible) Previous = Current;
}

bool MythicMassVisualHandoff::HidePrimitive(FMassInstancedSkinnedMeshInfo& Info, FMassEntityHandle Entity) {
    const auto* Range = Info.GetLODSignificanceRange(0.f);
    if (!Range || !Range->InstancedSkinnedMeshSharedDataPtr) return false;
    bool bUpdateQueued = false;
    for (const auto& Key : Range->SkinnedMeshComponentRefs) {
        auto* Shared = Range->InstancedSkinnedMeshSharedDataPtr->GetAndMarkDirty(Key);
        auto* Component = Shared ? Shared->GetMutableInstancedSkinnedMeshComponent() : nullptr;
        bUpdateQueued |= Shared && Shared->GetEntitiesRequiringUpdate().Contains(Entity);
        const auto* Id = Shared ? Shared->GetEntityToPrimitiveIdMap().Find(Entity) : nullptr;
        FTransform Current;
        if (Id && Component && Component->GetInstanceTransform(*Id, Current)) {
            Current.SetScale3D(FVector::ZeroVector);
            Component->SetInstanceTransforms(*Id, Current, Current);
        }
    }
    return bUpdateQueued;
}
