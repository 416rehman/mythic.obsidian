#pragma once

#include "MassAbilityEffectRuntime.h"

class UMythicItemizationDataRegistrySubsystem;

namespace MythicMassCombat {
using namespace UE::MassAbilities;

struct FBalance {
    enum ESlot { Shield, Health, Count };
    FModifierValue Values[Count];

    float GetShield() const { return Values[Shield].Current; }
    float GetHealth() const { return Values[Health].Current; }
};

struct FImpactExecution {
    enum EEffect { ShieldFirst, Bypass, EffectCount };
    FMassAbilityProgram Program;
    FEffectRuntime Effects{Program};

    static bool Describe(const UMythicItemizationDataRegistrySubsystem &Registry, TArray<FMassAbilityParameter> &Profile,
        TArray<FMassEffectSpec> &Specs, FText &Error);
    bool Compile(const UMythicItemizationDataRegistrySubsystem &Registry, FText &Error);
    bool Pay(FMassAbilityRows Rows, FParticipant Source, FParticipant Target, uint64 Incident, bool bShield, float Total,
        TArray<FEffectSpend> *Receipts);
    bool Pay(FBalance &Balance, FParticipant Source, FParticipant Target, uint64 Incident, bool bShield, float Total);
};
}
