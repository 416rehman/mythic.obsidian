#pragma once

#include "MassAbilityRuntime.h"

class UMythicGA_AbilityWindow;
class UMythicGA_Rune;
class UWorld;

/** Calendar jumps must never release a cast or a cooldown early. */
class FMythicSkillActions {
    using FHandle = UE::MassAbilities::FActionHandle;
    using FParticipant = UE::MassAbilities::FParticipant;
    FMassAbilityProgram Program;
    UE::MassAbilities::FActionRuntime Actions{Program};
    TMap<TTuple<float, float, float>, int32> Definitions;
    TMap<FHandle, TWeakObjectPtr<UMythicGA_AbilityWindow>> Windows;
    TArray<FHandle> MotionChecks;
    UE::MassAbilities::FTimeline Expirations;
    TMap<UE::MassAbilities::FEffectHandle, TWeakObjectPtr<UMythicGA_Rune>> Runes;
    bool bDraining = false;

    int32 Define(const UMythicGA_AbilityWindow &Window, bool bAwaitAim);
    static FParticipant Source(const UMythicGA_AbilityWindow &Window);
    void Drain(FTimespan Through);
    void Release(FHandle Cast);

public:
    FMythicSkillActions();
    void Advance(const UWorld &World);
    void AfterMovement();
    bool Start(UMythicGA_AbilityWindow &Window, bool bAwaitAim);
    bool Confirm(UMythicGA_AbilityWindow &Window);
    bool Notify(const UMythicGA_AbilityWindow &Window, float Seconds, int32 Token);
    void Stop(UMythicGA_AbilityWindow &Window);
    void Watch(UMythicGA_Rune &Rune, const FMassAbilityCooldown &Timer);
    void Stop(UMythicGA_Rune &Rune);
};
