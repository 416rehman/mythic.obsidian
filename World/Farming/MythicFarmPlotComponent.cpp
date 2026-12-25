#include "World/Farming/MythicFarmPlotComponent.h"

#include "World/Farming/MythicFarms.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicFarmPlotComponent)

UObject* UMythicFarmPlotComponent::FindProvider(const UMythicLivingWorldSubsystem& Living) const {
    return Living.GetFarms();
}
