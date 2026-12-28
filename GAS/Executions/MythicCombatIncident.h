#pragma once

#include "CoreMinimal.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "UObject/ObjectKey.h"
#include "Mass/EntityHandle.h"
#include "World/LivingWorld/Crime/MythicFactionLawTypes.h"

class UMythicActionEventSubsystem;
class UMythicClockSubsystem;
class UMythicLivingWorldSubsystem;
struct FMythicActionEvent;

namespace MythicCombat {
MYTHIC_API bool IsOutlawTarget(const FMythicFactionId &FactionId, FGameplayTag Role, const UMythicLivingWorldSubsystem *LivingWorld);
MYTHIC_API EMythicViolenceDisposition ClassifyNpcViolence(bool bExempt, bool bNpcInitiated);
MYTHIC_API FHitRollKey ReserveHit(AActor *Source, AActor *Target);

struct FMassVictim {
    FMythicEntityId Id;
    FMassEntityHandle Entity;
    FVector Location;
    FMythicFactionId Faction;
    FGameplayTag Role;
    bool bHuntable;
    bool bPractice;
};

struct FIncidentOutcome {
    FGuid IncidentId;
    FMythicWitnessClaim Claim;
    FMythicEntityId KillerId;
    EMythicViolenceDisposition Disposition = EMythicViolenceDisposition::Unattributed;
    bool bNpcInitiated = false;
    bool bPublicThreatPrecededAttack = false;
};

// The authority action queue owns this storage for exactly one world. No actor owns another actor's history.
class MYTHIC_API FIncidents {
public:
    FHitRollKey Reserve(UWorld &World, const FMythicEntityId &Source, const FMassVictim &Victim);
    void Accept(const FHitRollKey &Roll, const FMassVictim &Victim, float HealthLost, bool bLethal,
        EMythicActionCategory Category, AActor *Source);
    FIncidentOutcome CloseDeath(const FMythicEntityId &Source, const FMassVictim &Victim);
    FHitRollKey Reserve(AActor *Source, AActor &Target, const FMythicEntityId &SourceId = {});
    void Accept(AActor *Source, AActor &Victim, const FHitRollKey &Roll, float HealthLost,
                FStrikeReceipt *Strike = nullptr, EMythicActionCategory ActionCategory = EMythicActionCategory::Melee,
                const FMythicEntityId &SourceId = {});
    FMythicEntityId FallSource(AActor &Victim, const FStrikeReceipt &Strike) const;
    static AActor *ResolveSource(const UWorld &World, const FMythicEntityId &Id);
    FIncidentOutcome CloseDeath(AActor *Killer, AActor &Victim, const FMythicEntityId &SourceId);
    bool IsActive(const FGuid& Incident) const { return Active.Contains(Incident); }
    /** True while a fight goes on in which Who struck Target without having been struck first. */
    bool HasAttacked(const FMythicEntityId &Who, const FMythicEntityId &Target) const;
    void Flush();
    static FMythicEntityId Identify(AActor &Actor) { return Participant(&Actor).Id; }

private:
    struct FParticipant {
        FMythicEntityId Id;
        // World hazards and actors awaiting identity may share a frame. Their local keys never leave this world.
        FObjectKey Local;
        uint32 Group = 0;

        bool operator==(const FParticipant &) const = default;
        friend uint32 GetTypeHash(const FParticipant &Value) {
            if (Value.Group) return GetTypeHash(Value.Group);
            return Value.Id.IsValid() ? GetTypeHash(Value.Id) : GetTypeHash(Value.Local);
        }
    };
    struct FKey {
        FParticipant Source;
        FParticipant Victim;
        FMythicCellCoord Cell;

        bool operator==(const FKey &) const = default;
        friend uint32 GetTypeHash(const FKey &Key) {
            return HashCombineFast(HashCombineFast(GetTypeHash(Key.Source), GetTypeHash(Key.Victim)),
                                   GetTypeHash(Key.Cell));
        }
    };
    struct FEngagement {
        FKey Key;
        FGuid Older;
        FGuid Newer;
        FMythicEntityId Subject;
        FMythicFactionId SourceFaction;
        FMythicFactionId TargetFaction;
        double LastContact = 0.;
        double Damage = 0.;
        uint32 Attempts = 0;
        uint32 Hits = 0;
        EMythicActionCategory ActionCategory = EMythicActionCategory::Melee;
    };
    struct FReview {
        FMythicWitnessClaim Claim;
        /** What the law made of the first blow. The blows that follow are part of the same incident. */
        TOptional<FMythicFactionLawDecision> Judgement;
        EMythicViolenceDisposition Disposition = EMythicViolenceDisposition::None;
        /** When somebody who comes by may see a fight that nobody has reported yet. */
        double LookAgainAt = 0.;
        bool bNpcInitiated = false;
        bool bPublicThreatPrecededAttack = false;
    };

    static FParticipant Participant(AActor *Actor);
    FKey KeyFor(AActor *Source, AActor &Target, const FMythicEntityId &SourceId = {}) const;
    FKey KeyFor(const FParticipant &Source, const FParticipant &Victim, const FVector &Location, FMassEntityHandle Entity) const;
    FIncidentOutcome CloseDeath(const FKey &Key, const FParticipant &Dead);
    void RecordImpact(FGuid Id, const FMythicEntityId &Victim, FMythicFactionId Faction, AActor *Source,
        float HealthLost, EMythicActionCategory Category, FStrikeReceipt *Strike);
    void ReviewAssault(FGuid Id, AActor *Source, const FMassVictim &Victim, bool bLethal);
    /** True when somebody has already hit Target in a fight that still goes on. */
    bool HasStruck(const FMythicEntityId &Who, const FMythicEntityId &Target) const;
    void Bind(UWorld &World);
    FGuid Touch(const FKey &Key, double Now);
    void Settle(FGuid Id);
    void Expire();
    void Schedule(double Time);
    void Unlink(const FEngagement &Row);
    void Refresh(FGuid Id, FEngagement &Row, double Now);
    void CloseFor(const FParticipant &Subject);

    TWeakObjectPtr<UMythicLivingWorldSubsystem> LivingWorld;
    TWeakObjectPtr<UMythicClockSubsystem> Clock;
    double Window = 0.;
    uint64 Deadline = 0;
    // A single inactivity window keeps deadlines in last-contact order.
    FGuid Oldest;
    FGuid Newest;
    TMap<FKey, FGuid> ByPair;
    TMultiMap<FParticipant, FGuid> ByParticipant;
    TMap<FGuid, FEngagement> Active;
    TMap<FGuid, FReview> Reviews;
};
}
