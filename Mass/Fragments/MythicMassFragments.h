
#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "MassEntityTypes.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicMassFragments.generated.h"


USTRUCT()
struct MYTHIC_API FMythicConditionFragment : public FMassFragment {
    GENERATED_BODY()

    FMythicConditionValues Values;
    int32 StatusSpill = INDEX_NONE;
};
static_assert(std::is_trivially_copyable_v<FMythicConditionFragment>);

namespace MythicPedFactory { struct FIdentityWriter; }

struct FMythicIdentityData {
    FMythicEntityId EntityId;
    FGameplayTag KindTag;
    FGameplayTag RoleTag;
    // Generation input only. Different people can share a seed.
    uint32 NameSeed = 0;
    FMythicFactionId Faction;
    FMythicFactionId TrueFaction;
    uint8 VisualArchetype = 0;
    uint8 DemographicFlags = 0;
};

USTRUCT()
struct MYTHIC_API FMythicIdentityFragment : public FMassFragment {
    GENERATED_BODY()

    const FMythicEntityId& GetEntityId() const { return Data.EntityId; }
    FGameplayTag GetKindTag() const { return Data.KindTag; }
    FGameplayTag GetRoleTag() const { return Data.RoleTag; }
    uint32 GetNameSeed() const { return Data.NameSeed; }
    FMythicFactionId GetFaction() const { return Data.Faction; }
    FMythicFactionId GetTrueFaction() const { return Data.TrueFaction; }
    uint8 GetVisualArchetype() const { return Data.VisualArchetype; }
    uint8 GetDemographicFlags() const { return Data.DemographicFlags; }
    bool IsSpy() const { return Data.Faction.Index != Data.TrueFaction.Index && Data.TrueFaction.IsValid(); }

    FVector SpawnOverridePos = FVector::ZeroVector;
    FMythicCellCoord Cell;
    uint8 VisibilityGroup = 0;
    uint8 ActionCategory = 0;
    bool bHasSpawnOverride = false;

private:
    friend struct MythicPedFactory::FIdentityWriter;
    FMythicIdentityData Data;
};
static_assert(std::is_trivially_copyable_v<FMythicIdentityFragment>);


USTRUCT()
struct MYTHIC_API FMythicGroupFragment : public FMassFragment {
    GENERATED_BODY()

    uint32 GroupId = 0;

    FGameplayTag ActivityTag;

    uint8 bIsLeader : 1;

    FMythicGroupFragment() : bIsLeader(0) {}
};


UENUM()
enum class EMythicSchedulePhase : uint8 {
    Work,
    Rest,
    Social,
    Travel,
    Idle
};

USTRUCT()
struct MYTHIC_API FMythicScheduleFragment : public FMassFragment {
    GENERATED_BODY()

    EMythicSchedulePhase Phase = EMythicSchedulePhase::Idle;

    FMythicCellCoord WorkCell;
    FMythicCellCoord HomeCell;
    FMythicCellCoord TravelOrigin;
    FMythicCellCoord TravelDestination;
    double TravelArrivalTime = 0.;

    bool CompleteTravelStep(FMythicCellCoord From, FMythicCellCoord To, double Now, double Duration) {
        if (TravelArrivalTime <= 0. || TravelOrigin != From || TravelDestination != To) {
            TravelOrigin = From;
            TravelDestination = To;
            TravelArrivalTime = Now + Duration;
            return false;
        }
        if (Now < TravelArrivalTime) {
            return false;
        }
        TravelArrivalTime = 0.;
        return true;
    }
};


enum class EMythicBodyAdmissionStage : uint8 {
    None,
    Requested,
    WaitingForNavigation,
    Occupied,
    Protected,
    Water,
    Observed,
    Preparing,
    InvalidBody,
    NoSpeciesBody,
    Active
};

enum class EMythicBodyAdmissionBlocker : uint8 {
    None,
    WaitingForScore,
    NoViewerInRange,
    NoBodyClass,
    PromotionBudget,
    HydratedBudget,
    BodyBudget,
    PlacementBudget,
    PreparationBudget,
    RetryCooldown,
    BodyWorkBudget
};

USTRUCT()
struct MYTHIC_API FMythicSignificanceFragment : public FMassFragment {
    GENERATED_BODY()

    float Score = 0.0f;

    EMythicSignificanceTier Tier = EMythicSignificanceTier::Tier0_Ambient;

    uint16 RelevantEventCount = 0;
    EMythicBodyAdmissionStage BodyAdmissionStage = EMythicBodyAdmissionStage::None;

    uint8 bDirty : 1;
    EMythicBodyAdmissionBlocker BodyPromotionBlocker = EMythicBodyAdmissionBlocker::None;
    EMythicBodyAdmissionBlocker BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::None;
    EMythicBodyAdmissionStage LastBodyPlacementStage = EMythicBodyAdmissionStage::None;
    uint8 BodyPlacementAttempts = 0;
    uint16 UnsharedWitnesses = 0;

    FMythicSignificanceFragment() : bDirty(true) {}

    void AddRelevantEvents(uint32 Count) {
        RelevantEventCount = static_cast<uint16>(FMath::Min<uint32>(MAX_uint16, RelevantEventCount + Count));
        bDirty = true;
    }

    // Only first-hand events can start a report. A listener must never echo one back as a new witness.
    void RecordWitness() {
        AddRelevantEvents(1);
        if (UnsharedWitnesses < MAX_uint16) {
            ++UnsharedWitnesses;
        }
    }

    void ClearEvents() {
        RelevantEventCount = 0;
        UnsharedWitnesses = 0;
    }
};


USTRUCT()
struct MYTHIC_API FMythicPsychodynamicFragment : public FMassFragment {
    GENERATED_BODY()

    float Pressure[PressureChannelCount] = {};

    double LastEventTime = 0.0;

    FMassEntityHandle FightTargetEntity;

    bool bDespaired = false;
};


USTRUCT()
struct MYTHIC_API FMythicPersonalityFragment : public FMassFragment {
    GENERATED_BODY()

    float VentWeights[static_cast<int32>(EMythicVentChannel::COUNT)] = {};
};

static constexpr int32 VentChannelCount = static_cast<int32>(EMythicVentChannel::COUNT);


USTRUCT()
struct MYTHIC_API FMythicCreatureFragment : public FMassFragment {
    GENERATED_BODY()

    uint8 SpeciesId = 0;
    bool bPlayerOwned = false;

    uint16 PackId = 0;

    float BaseAggression = 0.0f;

    float CurrentAggression = 0.0f;

    float EcologicalPressure = 0.0f;
    float HerdThreat = 0.0f;

    FMythicCellCoord DenCell;

    uint8 TerritorialRadius = 2;
    float LivestockRadius = 0.0f;

    float EncounterPressure() const { return FMath::Max(EcologicalPressure, HerdThreat); }
    bool IsDomestic() const { return LivestockRadius > 0.0f; }
};

USTRUCT()
struct MYTHIC_API FMythicPlacementFragment : public FMassFragment {
    GENERATED_BODY()

    float Facing = 0.f;
    bool bStationary = false;
    FGameplayTag NamedType;
};

USTRUCT()
struct MYTHIC_API FMythicEncounterRetirementFragment : public FMassFragment {
    GENERATED_BODY()

    double NextObserverCheck = 0.0;
};

enum class EMythicBodyReleaseCheck : uint8 { Cancel, Wait, CheckVisibility };

USTRUCT()
struct MYTHIC_API FMythicBodyReleaseFragment : public FMassFragment {
    GENERATED_BODY()

    double NextObserverCheck = 0.0;
    bool bPopulationRemoval = false;

    EMythicBodyReleaseCheck Evaluate(double Now, bool bDemand) const {
        if (!bPopulationRemoval && bDemand) return EMythicBodyReleaseCheck::Cancel;
        return Now < NextObserverCheck ? EMythicBodyReleaseCheck::Wait : EMythicBodyReleaseCheck::CheckVisibility;
    }
};


USTRUCT()
struct MYTHIC_API FMythicSocialFragment : public FMassFragment {
    GENERATED_BODY()

    // A budget can split one witness's contacts over several simulation steps.
    int32 NextContact = 0;
    uint16 ReportsInFlight = 0;
};

USTRUCT()
struct MYTHIC_API FMythicCombatCapsuleFragment : public FMassFragment {
    GENERATED_BODY()

    float Radius = 0.0f;
    float HalfHeight = 0.0f;
    float CenterHeightOffset = 0.0f;

    FVector CenterAt(const FVector& Feet) const {
        return Feet + FVector::UpVector * CenterHeightOffset;
    }
};
