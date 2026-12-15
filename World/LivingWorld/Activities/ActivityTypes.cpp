
#include "World/LivingWorld/Activities/ActivityTypes.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "Mass/Fragments/MythicMassFragments.h"

const FPrimaryAssetType UMythicNpcActivityDefinition::PrimaryAssetType(TEXT("MythicNpcActivity"));

FPrimaryAssetId UMythicNpcActivityDefinition::GetPrimaryAssetId() const {
    return Activity.ActivityTag.IsValid()
        ? FPrimaryAssetId(PrimaryAssetType, Activity.ActivityTag.GetTagName()) : FPrimaryAssetId();
}

namespace {
    bool SchedulePhaseSatisfies(EMythicActivitySchedulePhase Required, EMythicSchedulePhase Actual) {
        switch (Required) {
        case EMythicActivitySchedulePhase::Any:
            return true;
        case EMythicActivitySchedulePhase::Work:
            return Actual == EMythicSchedulePhase::Work;
        case EMythicActivitySchedulePhase::Rest:
            return Actual == EMythicSchedulePhase::Rest;
        case EMythicActivitySchedulePhase::Social:
            return Actual == EMythicSchedulePhase::Social;
        default:
            return false;
        }
    }
}

bool MythicActivities::ActivityEligible(const FMythicActivityDef &Def, const FMythicActivityContext &Ctx) {
    if (Def.RelativeWeight <= 0.0f) {
        return false;
    }

    if (!Def.EligibleRoles.IsEmpty()) {
        if (!Ctx.Role.IsValid() || !Ctx.Role.MatchesAny(Def.EligibleRoles)) {
            return false;
        }
    }

    if (Def.EligibleBiomes.Num() > 0 && !Def.EligibleBiomes.Contains(Ctx.Biome)) {
        return false;
    }

    if (Def.bRequiresWaterAdjacent && Ctx.Biome != EMythicBiome::Wetland) {
        return false;
    }

    if (Def.TimeWindow == EMythicActivityTimeWindow::Day && !Ctx.bIsDay) {
        return false;
    }
    if (Def.TimeWindow == EMythicActivityTimeWindow::Night && Ctx.bIsDay) {
        return false;
    }

    if (!SchedulePhaseSatisfies(Def.RequiredPhase, Ctx.Phase)) {
        return false;
    }

    if (Def.bRequiresNearbyMerchant && !Ctx.bHasNearbyMerchant) {
        return false;
    }

    return true;
}

int32 MythicActivities::PickActivityIndex(TConstArrayView<FMythicActivityDef> Activities,
                                                const FMythicActivityContext &Ctx) {
    float Total = 0.0f;
    for (const FMythicActivityDef &A : Activities) {
        if (ActivityEligible(A, Ctx)) {
            Total += FMath::Max(0.0f, A.RelativeWeight);
        }
    }
    if (Total <= UE_KINDA_SMALL_NUMBER) {
        return INDEX_NONE;
    }

    const uint32 Mixed = FMythicNPCGenerator::HashStep(Ctx.NameHash ^ 0x00AC1717u);
    const float Roll = (static_cast<float>(Mixed % 100003u) / 100003.0f) * Total;

    float Cumulative = 0.0f;
    int32 LastEligible = INDEX_NONE;
    for (int32 i = 0; i < Activities.Num(); ++i) {
        const FMythicActivityDef &A = Activities[i];
        if (!ActivityEligible(A, Ctx)) {
            continue;
        }
        const float W = FMath::Max(0.0f, A.RelativeWeight);
        if (W <= 0.0f) {
            continue;
        }
        LastEligible = i;
        Cumulative += W;
        if (Roll < Cumulative) {
            return i;
        }
    }

    return LastEligible;
}
