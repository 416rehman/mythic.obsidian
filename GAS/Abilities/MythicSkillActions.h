#pragma once

#include "MassAbilityRuntime.h"

class UMythicGA_AbilityWindow;
class UWorld;

/** One play-time queue per world. Calendar jumps must never release a cast early. */
class FMythicSkillActions {
    using FHandle = UE::MassAbilities::FActionHandle;
    using FParticipant = UE::MassAbilities::FParticipant;
    FMassAbilityProgram Program;
    UE::MassAbilities::FActionRuntime Actions{Program};
    TMap<TTuple<float, float, float>, int32> Definitions;
    TMap<FHandle, TWeakObjectPtr<UMythicGA_AbilityWindow>> Windows;
    bool bDraining = false;

    int32 Define(const UMythicGA_AbilityWindow &Window, bool bAwaitAim);
    static FParticipant Source(const UMythicGA_AbilityWindow &Window);
    void Drain(FTimespan Through);
    void Release(FHandle Cast);

public:
    FMythicSkillActions();
    void Advance(const UWorld &World);
    bool Start(UMythicGA_AbilityWindow &Window, bool bAwaitAim);
    bool Confirm(UMythicGA_AbilityWindow &Window);
    bool Notify(const UMythicGA_AbilityWindow &Window, float Seconds, int32 Token);
    void Stop(UMythicGA_AbilityWindow &Window);
};
