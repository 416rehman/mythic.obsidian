#pragma once

#include "NavAreas/NavArea.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "MythicDoorArea.generated.h"

/** The ground under a closed door or gate that a switch moves. NPCs with hands plan routes through it and open it on the way. */
UCLASS()
class MYTHIC_API UMythicDoorArea : public UNavArea {
    GENERATED_BODY()
};

/** The same while its lock is closed. NPCs try it only where no open way leads. */
UCLASS()
class MYTHIC_API UMythicLockedDoorArea final : public UMythicDoorArea {
    GENERATED_BODY()
};

/** For NPCs that cannot turn a handle. */
UCLASS()
class UMythicNoDoorsFilter final : public UNavigationQueryFilter {
    GENERATED_BODY()

    UMythicNoDoorsFilter();
};

/** For NPCs that a lock has just kept out. */
UCLASS()
class UMythicNoLocksFilter final : public UNavigationQueryFilter {
    GENERATED_BODY()

    UMythicNoLocksFilter();
};
