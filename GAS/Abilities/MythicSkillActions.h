#pragma once

#include "GAS/Combat/MythicAttackActions.h"

namespace MythicMassCombat { class FShieldGrants; }
class AMythicCharacter_Player;
class UMythicGA_AbilityWindow;
class UMythicGA_Rune;
class UWorld;
struct FMythicSwingPlayback;

/** Calendar jumps must never release a cast or a cooldown early. */
class FMythicSkillActions {
    using FHandle = UE::MassAbilities::FActionHandle;
    using FParticipant = UE::MassAbilities::FParticipant;
    struct FSwingEvent {
        FHandle Handle;
        FParticipant Source;
        UE::MassAbilities::EActionStage Stage;
    };

    FMassAbilityProgram Program;
    UE::MassAbilities::FActionRuntime Actions{Program};
    TMap<TTuple<float, float>, int32> Definitions;
    TMap<FHandle, TWeakObjectPtr<UMythicGA_AbilityWindow>> Windows;
    TArray<FHandle> MotionChecks;
    MythicMassCombat::FAttackActions Attacks;
    TMap<FHandle, TWeakObjectPtr<AMythicCharacter_Player>> Swings;
    TArray<FSwingEvent> PendingSwings;
    TArray<FSimpleDelegate> Deferred;
    TArray<FSimpleDelegate> Ready;
    TMap<TWeakObjectPtr<UAnimMontage>, bool> ToolMontages;
    UE::MassAbilities::FTimeline Expirations;
    TMap<UE::MassAbilities::FEffectHandle, TWeakObjectPtr<UMythicGA_Rune>> Runes;
    TSharedPtr<MythicMassCombat::FShieldGrants> Shields;
    bool bDraining = false;

    int32 Define(const UMythicGA_AbilityWindow &Window);
    static FParticipant Source(const UMythicGA_AbilityWindow &Window);
    void Drain(FTimespan Through);
    void Release(FHandle Cast);
    static FParticipant SwingSource(const AMythicCharacter_Player &Player);
    bool PrepareWeapon(const AMythicCharacter_Player &Player);
    void QueueSwings(FTimespan Through);
    void DeliverSwing(FSwingEvent Event);

public:
    FMythicSkillActions();
    void Defer(FSimpleDelegate Callback) { Deferred.Add(MoveTemp(Callback)); }
    TSharedPtr<MythicMassCombat::FShieldGrants> ActiveShields() const { return Shields; }
    TSharedPtr<MythicMassCombat::FShieldGrants> ShieldGrants(const UWorld &World, float Duration);
    void Advance(const UWorld &World);
    void AfterMovement();
    UAnimMontage *SwingMontage(const UAttackFragment &Attack);
    bool StartSwing(AMythicCharacter_Player &Player, const UAttackFragment &Definition, const FMythicSwingPlayback &Playback);
    void StopSwing(FHandle Handle);
    FParticipant HoldDefense(const AMythicCharacter_Player &Player, FGuid Item, const UWeaponBlockFragment &Definition,
        FGameplayTagContainer &Granted);
    void StopDefense(FParticipant Owner, bool bInterrupted) { Attacks.Release(Owner, bInterrupted); }
    bool Start(UMythicGA_AbilityWindow &Window);
    bool Notify(const UMythicGA_AbilityWindow &Window, float Seconds, int32 Token);
    void Stop(UMythicGA_AbilityWindow &Window);
    void Watch(UMythicGA_Rune &Rune, const FMassAbilityCooldown &Timer);
    void Stop(UMythicGA_Rune &Rune);
};
