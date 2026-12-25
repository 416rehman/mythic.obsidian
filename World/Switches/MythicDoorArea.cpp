#include "World/Switches/MythicDoorArea.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicDoorArea)

UMythicNoDoorsFilter::UMythicNoDoorsFilter() {
    AddExcludedArea(UMythicDoorArea::StaticClass());
    AddExcludedArea(UMythicLockedDoorArea::StaticClass());
}

UMythicNoLocksFilter::UMythicNoLocksFilter() {
    AddExcludedArea(UMythicLockedDoorArea::StaticClass());
}
