#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Containers/UnrealString.h"
class FJsonObject;
class UWorld;
struct FMythicEntityPresentationInstance;
enum class EMythicNpcRig : uint8;

namespace MythicPopulationProbe {
void SampleNpcView(FJsonObject& Out, UWorld& World, const FString& FocusInstance, bool& bCatalogSampled);
void SampleJumpTracks(FJsonObject& Out, UWorld& World, const FMythicEntityPresentationInstance& Instance, EMythicNpcRig Rig);
}
#endif
