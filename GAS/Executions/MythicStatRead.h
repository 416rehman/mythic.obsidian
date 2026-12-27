#pragma once

#include "Stats/MythicStat.h"

enum class EMythicStatSide : uint8 { Source, Target };

/** One stat a hit reads, and which of the two characters it reads it from. */
struct FMythicStatRead {
    FMythicStat Stat;
    EMythicStatSide Side = EMythicStatSide::Source;
};
