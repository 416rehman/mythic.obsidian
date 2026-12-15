#include "World/LivingWorld/Encounters/EncounterTemplate.h"

const FPrimaryAssetType UMythicNpcEncounterDefinition::PrimaryAssetType(TEXT("MythicNpcEncounter"));

FPrimaryAssetId UMythicNpcEncounterDefinition::GetPrimaryAssetId() const {
    return Encounter.EncounterTag.IsValid()
        ? FPrimaryAssetId(PrimaryAssetType, Encounter.EncounterTag.GetTagName()) : FPrimaryAssetId();
}

namespace MythicEncounters {
int32 DangerScaledEntityCount(int32 BaseCount, EMythicDangerTier Tier, int32 MaxEntityCount) {
    const int32 DangerBonus = static_cast<int32>(Tier);
    return FMath::Clamp(BaseCount + DangerBonus, 1, FMath::Max(1, MaxEntityCount));
}
}
