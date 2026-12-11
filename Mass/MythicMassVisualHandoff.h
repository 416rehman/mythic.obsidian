#pragma once

#include "CoreMinimal.h"

struct FMassEntityHandle;
struct FMassInstancedSkinnedMeshInfo;

namespace MythicMassVisualHandoff {
    void SetDrawVisibility(bool bVisible, bool bWasVisible, FTransform& Current, FTransform& Previous);
    bool HidePrimitive(FMassInstancedSkinnedMeshInfo& Info, FMassEntityHandle Entity);
}
