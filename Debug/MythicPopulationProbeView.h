#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Containers/UnrealString.h"
#include "Math/Vector.h"

class AMythicNPCCharacter;
class APlayerController;
struct FMassEntityHandle;
struct FMythicIdentityFragment;
struct FMythicPlacementParams;
enum class EMythicSpawnPlacementResult : uint8;
class FJsonObject;
class UMeshComponent;
class USkinnedAsset;
class UWorld;

namespace MythicPopulationProbe {
void SampleHumanoidView(FJsonObject& Out, UWorld& World, APlayerController& Viewer, const FString& FocusInstance, bool& bCatalogSampled);
void SampleMaterials(FJsonObject& Out, const UMeshComponent& Mesh, const USkinnedAsset& Asset);
void SampleNativeGestures(UWorld& World, const FString& File);
void RecordResidentPlacement(UWorld& World, const FMassEntityHandle& Entity, const FMythicIdentityFragment& Identity,
    const FMythicPlacementParams& Params, const FVector& Center, const AMythicNPCCharacter* Body, EMythicSpawnPlacementResult Result);
}
#endif
