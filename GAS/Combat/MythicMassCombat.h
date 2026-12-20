#pragma once

#include "GAS/Combat/MythicStrikeTarget.h"
#include "GAS/Executions/MythicMassImpact.h"
#include "MassAbilityRuntime.h"
#include "Templates/PimplPtr.h"

struct FMassEntityManager;
class UMythicCognitiveBrainSubsystem;
class UMythicLivingWorldSubsystem;

namespace MythicMassCombat {

struct FProfile;
struct FCombatant;

struct FStrike {
    FMythicStrikeTarget Attacker;
    FMythicStrikeTarget Victim;
    FActionHandle Handle;
    float Reach;
};

struct FKind {
    int32 Profile = INDEX_NONE;
    int32 Strike = INDEX_NONE;
};

class FCombat {
    UMythicLivingWorldSubsystem &Living;
    FImpactExecution Impacts;
    FActionRuntime Actions{Impacts.Program};
    TArray<TPimplPtr<FProfile>> Profiles;
    TMap<FGameplayTag, FKind> Kinds;
    TMap<FParticipant, FStrike> Strikes;
    TPimplPtr<FCombatant> Attacking;
    TPimplPtr<FCombatant> Defending;
    uint64 Sequence = 0;
    bool bReady = false;
    bool bRejected = false;

    bool Prepare();
    bool CanUse(FMassEntityManager &Manager, const FMythicStrikeTarget &Subject, bool bAttack) const;
    bool Read(FMassEntityManager &Manager, const FMythicStrikeTarget &Subject, double Now, FCombatant &Row);
    void Contact(FMassEntityManager &Manager, const FStrike &Strike, double Now);
    void Write(FMassEntityManager &Manager, FCombatant &Subject);
    void Resolve(FMassEntityManager &Manager, FCombatant &Source, FCombatant &Target, const FHitResult &Hit);

public:
    explicit FCombat(UMythicLivingWorldSubsystem &Owner) : Living(Owner) {}
    bool IsStriking(FMassEntityHandle Entity, const FMythicEntityId &Id, const FMythicStrikeTarget &Victim) const;
    bool CanStrike(FMassEntityManager &Manager, FMassEntityHandle Entity, const FMythicStrikeTarget &Victim) const;
    bool Start(FMassEntityManager &Manager, FMassEntityHandle Entity, const FMythicStrikeTarget &Victim);
    void Advance(FMassEntityManager &Manager, UMythicCognitiveBrainSubsystem &Brain, double Now);
    void Cancel(FMassEntityHandle Entity);
};
}
