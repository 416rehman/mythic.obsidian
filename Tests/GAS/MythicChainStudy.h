#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Tests/GAS/MythicEffectStudy.h"

namespace MythicGrantStudy {

struct FChainPulse {
    int32 Subject;
    int32 Parent;
    int32 Stacks;
};

struct FChainWave {
    TArray<FChainPulse> Pulses;
    int32 Applications = 0;
    int32 Pending = 0;
    int32 Cancelled = 0;
    int32 Wave = 0;
    int64 Time = 0;
    double ResolveMs = 0.;
    double VerifyMs = 0.;
};

class FIslandChain {
    struct FState;
    TUniquePtr<FState> State;

public:
    FIslandChain();
    ~FIslandChain();
    bool Prepare(UWorld &World, MythicEffectStudy::FMassSubjects &&Targets, FText &Error);
    bool Start(FTimespan At, FText &Error);
    bool Advance(FTimespan Through, TFunctionRef<void(const FChainWave &)> Publish);
    bool Done() const;
};

}
#endif
