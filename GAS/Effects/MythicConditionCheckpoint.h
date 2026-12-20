#pragma once

#include "GAS/AttributeSets/Shared/MythicCondition.h"

class UMythicStatusRegistry;

/** The authority copies a live body or its Mass row. No presentation, timer or pool key enters the archive. */
struct FMythicConditionCheckpoint {
    static constexpr int32 SaveVersion = 9;
    // The worker traverses contiguous native rows. Only the authority needs the lookup for a late Mass binding.
    TArray<FMythicCondition> Rows;
    TMap<FMythicEntityId, int32> BySubject;

    FMythicCondition &Add(const FMythicEntityId &Id);
    bool Take(const FMythicEntityId &Id, FMythicCondition &Out);

    void Serialize(FArchive &Ar);
    static bool Valid(const FMythicCondition &Condition, const UMythicStatusRegistry *Statuses, double Epoch);
};
