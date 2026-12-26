
#pragma once

#include "CoreMinimal.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "Mass/Fragments/MythicMassFragments.h"

namespace MythicNpcSpawner { struct FRole; }
class UMythicLivingWorldSubsystem;
class UMythicPersistentNPCRegistry;

class MYTHIC_API FMythicNPCGenerator {
public:
    static uint32 HashStep(uint32 Seed);

    static uint32 GenerateNameHash(uint8 FactionIndex, const FMythicCellCoord& Cell, int32 SpawnIndex);

    static FString ResolveName(const UMythicPersistentNPCRegistry *Registry, const FMythicEntityId &Id,
                               uint32 NameSeed, FMythicFactionId Faction);

    static FName ReconstructNameFromHash(uint32 NameHash, uint8 FactionIndex);

    static uint8 GenerateDemographicFlags(uint32 NameHash, bool bHasCivilians);

    static uint8 GenerateVisualArchetype(uint32 NameHash);

    static FMythicPersonalityFragment GeneratePersonality(
        uint32 NameHash,
        const FMythicIdeologyProfile& Ideology,
        const MythicNpcSpawner::FRole* Role);
    /** Follows from where somebody comes from, so changing sides or work later does not change who they are. */
    static FMythicPersonalityFragment FindPersonality(const UMythicLivingWorldSubsystem& Living, const FMythicIdentityFragment& Identity);
};
