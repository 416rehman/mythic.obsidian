
#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Morality/MoralSignature.h"


enum class EMythicCrimeKind : uint8 { None, Theft, Trespass, ForbiddenMagic, Murder, Assault };

enum class EMythicViolenceDisposition : uint8 { None, Unlawful, SelfDefense, ExemptTarget, Unattributed, DefenseOfOthers };

/** True when somebody can be held to account: a player by their key, or an NPC by its identity. */
inline bool HasCulprit(const FString &PlayerKey, const FMythicEntityId &Id) {
    return !PlayerKey.IsEmpty() || Id.GetDomain() == EMythicEntityDomain::LivingWorld;
}

struct FMythicCrimeRecord {
    FGuid IncidentId;
    FMythicEntityId SubjectEntityId;
    FGameplayTag ActionTag;
    EMythicCrimeKind Kind = EMythicCrimeKind::None;
    int32 PerpEntityIndex = INDEX_NONE;

    int32 VictimEntityIndex = INDEX_NONE;

    FMythicFactionId PerpFaction;

    FString PerpPlayerKey;

    FMythicEntityId PerpEntityId;

    FMythicFactionId ViolatedFaction;

    EMythicMoralSeverity Severity = EMythicMoralSeverity::Condemn;

    FMythicMoralAction ActionMoralVector;

    FMythicCellCoord Cell;

    double WorldTime = 0.0;

    int32 DirectWitnessCount = 0;

    bool bVictimReported = false;

    TArray<FMythicEntityId, TInlineAllocator<4>> BystanderWitnessIds;

    uint8 PropagationHops = 0;

    float Confidence = 1.0f;

    bool bPropagated = false;
};


struct FMythicCrimeReportQueue {
    TArray<FMythicCrimeRecord> PendingReports;

    int32 Num() const { return PendingReports.Num(); }
    bool IsEmpty() const { return PendingReports.Num() == 0; }

    void FlushPropagated() {
        PendingReports.RemoveAll([](const FMythicCrimeRecord& R) { return R.bPropagated; });
    }
};
