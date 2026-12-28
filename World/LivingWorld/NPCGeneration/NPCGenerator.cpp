
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Settings/MythicIdentitySettings.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "Algo/BinarySearch.h"
#include "Containers/StringView.h"
#include "GameplayTagContainer.h"
#include "Misc/StringBuilder.h"

uint32 FMythicNPCGenerator::HashStep(uint32 Seed) {
    Seed = (Seed ^ 61u) ^ (Seed >> 16u);
    Seed *= 9u;
    Seed = Seed ^ (Seed >> 4u);
    Seed *= 0x27d4eb2du;
    Seed = Seed ^ (Seed >> 15u);
    return Seed;
}

uint32 FMythicNPCGenerator::GenerateNameHash(uint8 FactionIndex, const FMythicCellCoord& Cell, int32 SpawnIndex) {
    uint32 Hash = static_cast<uint32>(FactionIndex);
    Hash = HashCombine(Hash, GetTypeHash(Cell));
    Hash = HashCombine(Hash, static_cast<uint32>(SpawnIndex));
    Hash = HashStep(Hash);
    return Hash;
}

FString FMythicNPCGenerator::ResolveName(const UMythicPersistentNPCRegistry *Registry, const FMythicEntityId &Id,
                                        uint32 NameSeed, FMythicFactionId Faction) {
    if (Registry) {
        if (const auto *Resident = Registry->FindResident(Id); Resident && !Resident->Name.IsEmpty()) return Resident->Name;
        if (const auto *Record = Registry->FindIdentityRecord(Id); Record && Record->Origin.IsSet()) {
            NameSeed = Record->NameSeed;
            Faction = Record->Origin.Faction;
        }
    }
    return ReconstructNameFromHash(NameSeed, Faction.Index).ToString();
}

FName FMythicNPCGenerator::ReconstructNameFromHash(uint32 NameHash, uint8 FactionIndex) {
    const auto &Settings = UMythicIdentitySettings::Get();
    const auto &Cultures = Settings.NameCultures;
    if (!ensure(!Cultures.IsEmpty() && Settings.MiddleSyllableRolls > 0)) return NAME_None;

    const int32 Index = FactionIndex % Cultures.Num();
    const auto &Culture = Cultures[Index];
    if (!ensure(!Culture.Starts.IsEmpty() && !Culture.Ends.IsEmpty())) return NAME_None;
    const uint32 EndSeed = HashStep(NameHash);
    const uint32 MiddleSeed = HashStep(EndSeed);
    TStringBuilder<NAME_SIZE> Name;
    Name << Culture.Starts[NameHash % Culture.Starts.Num()];
    if (static_cast<int32>(MiddleSeed % Settings.MiddleSyllableRolls) < Settings.MiddleSyllableHits) {
        const auto &Choices = Cultures[(Index + 1) % Cultures.Num()].Ends;
        if (!ensure(!Choices.IsEmpty() && Settings.MiddleSyllableLength > 0)) return NAME_None;
        Name.Append(FStringView(Choices[HashStep(MiddleSeed) % Choices.Num()]).Left(Settings.MiddleSyllableLength));
    }
    Name << Culture.Ends[EndSeed % Culture.Ends.Num()];
    if (!ensure(Name.Len() > 0 && Name.Len() < NAME_SIZE)) return NAME_None;
    return FName(Name.ToView());
}

uint8 FMythicNPCGenerator::GenerateDemographicFlags(uint32 NameHash, bool bHasCivilians) {
    const auto &Settings = UMythicIdentitySettings::Get();
    const auto &Bounds = bHasCivilians ? Settings.CivilianAgeBounds : Settings.ServiceAgeBounds;
    if (!ensure(!Bounds.IsEmpty() && Bounds.Last() > 0)) return 0;
    const uint32 H = HashStep(NameHash ^ 0xDEADBEEF);
    const uint8 Gender = static_cast<uint8>(H & 1u);
    const int32 Roll = static_cast<int32>((H >> 1) % Bounds.Last());
    const int32 AgeBracket = Algo::UpperBound(Bounds, Roll);
    return static_cast<uint8>((AgeBracket << 5) | (Gender << 4));
}

int32 FMythicNPCGenerator::GetOldest() {
    return UMythicIdentitySettings::Get().CivilianAgeBounds.Num() - 1;
}

uint8 FMythicNPCGenerator::GenerateVisualArchetype(uint32 NameHash) {
    const int32 Count = UMythicIdentitySettings::Get().VisualArchetypeCount;
    if (!ensure(Count > 0 && Count <= MAX_uint8 + 1)) return 0;
    return static_cast<uint8>(HashStep(NameHash ^ 0xCAFEBABE) % Count);
}

FMythicPersonalityFragment FMythicNPCGenerator::FindPersonality(const UMythicLivingWorldSubsystem& Living, const FMythicIdentityFragment& Identity) {
    const auto* Registry = Living.GetPersistentNPCRegistry();
    const auto* Record = Registry ? Registry->FindIdentityRecord(Identity.GetEntityId()) : nullptr;
    if (Record && Record->Origin.IsSet()) return FindPersonality(Living, Identity.GetEntityId());
    const UMythicFactionDatabase::FReadScope Factions(*Living.GetFactionDatabase());
    const auto* Faction = Factions.Find(Identity.GetFaction());
    return GeneratePersonality(Identity.GetNameSeed(), Faction ? Faction->Ideology : FMythicIdeologyProfile(),
        Living.GetRoleCatalog().Find(Identity.GetRoleTag()));
}

FMythicPersonalityFragment FMythicNPCGenerator::FindPersonality(const UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id) {
    const auto* Registry = Living.GetPersistentNPCRegistry();
    const auto* Record = Registry ? Registry->FindIdentityRecord(Id) : nullptr;
    if (!Record) return {};
    const UMythicFactionDatabase::FReadScope Factions(*Living.GetFactionDatabase());
    const auto* Faction = Factions.Find(Record->Origin.Faction);
    return GeneratePersonality(Record->NameSeed, Faction ? Faction->Ideology : FMythicIdeologyProfile(),
        Living.GetRoleCatalog().Find(Record->Origin.Role));
}

FMythicPersonalityFragment FMythicNPCGenerator::GeneratePersonality(
    uint32 NameHash,
    const FMythicIdeologyProfile& Ideology,
    const MythicNpcSpawner::FRole* Role) {
    FMythicPersonalityFragment Personality;
    uint32 H = HashStep(NameHash ^ 0x12345678);

    constexpr float BaseWeight = 0.3f;

    Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Fight)] =
        BaseWeight + Ideology.Violence * 0.25f - Ideology.Mercy * 0.1f;

    Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Flee)] =
        BaseWeight - Ideology.Violence * 0.15f + (1.0f - Ideology.Loyalty) * 0.1f;

    Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Enforce)] =
        BaseWeight + Ideology.Authority * 0.3f;

    Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Report)] =
        BaseWeight + Ideology.Authority * 0.15f - Ideology.Deception * 0.15f;

    Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Exploit)] =
        BaseWeight + Ideology.Theft * 0.2f + Ideology.Deception * 0.15f;

    Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Tend)] =
        BaseWeight + Ideology.Mercy * 0.25f + Ideology.Sanctity * 0.1f;

    Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Rally)] =
        BaseWeight - Ideology.Authority * 0.1f + Ideology.Loyalty * 0.15f;

    Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Submit)] =
        BaseWeight + Ideology.Authority * 0.2f - Ideology.Violence * 0.1f;

    if (Role) {
        for (const auto& [Channel, Delta] : Role->Responses) {
            Personality.VentWeights[static_cast<int32>(Channel)] += Delta;
        }
    }

    constexpr int32 VentCount = static_cast<int32>(EMythicVentChannel::COUNT);
    for (int32 i = 0; i < VentCount; ++i) {
        H = HashStep(H);
        const float Variance = (static_cast<float>(H % 300) / 1000.0f) - 0.15f;
        Personality.VentWeights[i] += Variance;
    }

    H = HashStep(H);
    for (int32 i = 0; i < VentCount; ++i) {
        H = HashStep(H);
        if ((H % 100) < 5) {
            const bool bHighOutlier = (H % 2) == 0;
            Personality.VentWeights[i] = bHighOutlier ? 0.9f : 0.05f;
        }
    }

    for (int32 i = 0; i < VentCount; ++i) {
        Personality.VentWeights[i] = FMath::Clamp(Personality.VentWeights[i], 0.0f, 1.0f);
    }

    return Personality;
}
