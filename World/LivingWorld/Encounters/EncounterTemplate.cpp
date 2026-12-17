#include "World/LivingWorld/Encounters/EncounterTemplate.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"

const FPrimaryAssetType UMythicNpcEncounterDefinition::PrimaryAssetType(TEXT("MythicNpcEncounter"));

FPrimaryAssetId UMythicNpcEncounterDefinition::GetPrimaryAssetId() const {
    return Encounter.EncounterTag.IsValid()
        ? FPrimaryAssetId(PrimaryAssetType, Encounter.EncounterTag.GetTagName()) : FPrimaryAssetId();
}

namespace MythicEncounters {
int32 DangerScaledEntityCount(int32 BaseCount, EMythicDangerTier Tier, int32 MaxEntityCount) {
    const int64 Count = static_cast<int64>(BaseCount) + static_cast<int32>(Tier);
    return static_cast<int32>(FMath::Clamp<int64>(Count, 1, FMath::Max(1, MaxEntityCount)));
}

const FMythicNpcProfile* DrawWildKind(TConstArrayView<const FMythicNpcProfile*> Kinds, double Fraction) {
    double Total = 0.;
    for (const auto* Kind : Kinds) Total += Kind->SpawnWeight;
    double Draw = Fraction * Total;
    for (const auto* Kind : Kinds) {
        Draw -= Kind->SpawnWeight;
        if (Draw < 0.) return Kind;
    }
    return nullptr;
}
}
