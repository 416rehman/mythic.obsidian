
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
    /** Zero for a child, up to GetOldest. */
    static int32 GetAgeGroup(uint8 DemographicFlags) { return DemographicFlags >> 5; }
    static uint8 WithAgeGroup(uint8 DemographicFlags, int32 AgeGroup) {
        return static_cast<uint8>((AgeGroup << 5) | (DemographicFlags & 0x1F));
    }
    static int32 GetOldest();

    static uint8 GenerateVisualArchetype(uint32 NameHash);

    static FMythicPersonalityFragment GeneratePersonality(
        uint32 NameHash,
        const FMythicIdeologyProfile& Ideology,
        const MythicNpcSpawner::FRole* Role);
    /** Follows from where somebody comes from, so changing sides or work later does not change who they are. */
    static FMythicPersonalityFragment FindPersonality(const UMythicLivingWorldSubsystem& Living, const FMythicIdentityFragment& Identity);
    /** The same for somebody who may have no body right now. */
    static FMythicPersonalityFragment FindPersonality(const UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id);
};
