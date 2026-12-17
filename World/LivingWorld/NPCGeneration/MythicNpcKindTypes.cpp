#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"

#include "World/Entity/MythicEntityId.h"
#include "Components/SkinnedMeshComponent.h"
#include "Misc/Crc.h"

void FMythicNpcProfile::RefreshSeed() {
    // Catalog order changes when a new kind ships. Existing homes and coats must not move with it.
    KindSeed = FCrc::StrCrc32(*KindTag.ToString().ToLower());
}

uint32 FMythicNpcVariation::IdentitySeed(const FMythicEntityId &Entity, uint32 KindSeed, TOptional<uint32> GenerationSeed) {
    const FGuid &Guid = Entity.GetAuthorityGuid();
    const uint32 Identity = GenerationSeed.IsSet() ? GenerationSeed.GetValue()
        : HashCombine(HashCombine(Guid.A, Guid.B), HashCombine(Guid.C, Guid.D));
    const uint32 Seed = HashCombine(Identity, HashCombine(static_cast<uint8>(Entity.GetDomain()), KindSeed));
    return Seed == 0 ? 1u : Seed;
}

bool FMythicNpcVariation::IsValid() const {
    if (Coats.Num() > TNumericLimits<decltype(FMythicNpcIndividual::CoatIndex)>::Max()) return false;
    if (!(YoungFraction >= 0.f && OlderFraction >= 0.f && YoungFraction + OlderFraction <= 1.f)) return false;
    const auto Ordered = [](FVector2D Range) {
        return Range.X <= Range.Y && Range.Y <= TNumericLimits<float>::Max();
    };
    for (const auto Range : {YoungScale, AdultScale, OlderScale}) {
        if (!Ordered(Range) || static_cast<float>(Range.X) <= 0.f) return false;
    }
    if (!Ordered(Temperament) || Temperament.X < 0. || !FMath::IsFinite(BaseCoatWeight) || BaseCoatWeight < 0.f) return false;
    bool bHasCoat = BaseCoatWeight > 0.f;
    for (const auto& Coat : Coats) {
        if (!FMath::IsFinite(Coat.Weight) || Coat.Weight < 0.f) return false;
        bHasCoat |= Coat.Weight > 0.f;
    }
    return !bEnabled || bHasCoat;
}

FMythicNpcIndividual FMythicNpcVariation::Roll(uint32 Seed) const {
    FMythicNpcIndividual Result;
    if (!bEnabled || Seed == 0) {
        return Result;
    }

    FRandomStream AgeRoll(HashCombine(Seed, 0x372ad8c9u));
    const float Age = AgeRoll.FRand();
    const FVector2D *Scale = &AdultScale;
    if (Age < YoungFraction) {
        Result.Age = EMythicNpcAge::Young;
        Scale = &YoungScale;
    } else if (Age >= 1.0f - OlderFraction) {
        Result.Age = EMythicNpcAge::Older;
        Scale = &OlderScale;
    }
    Result.BodyScale = static_cast<float>(FMath::Lerp(Scale->X, Scale->Y, AgeRoll.FRand()));

    FRandomStream TemperRoll(HashCombine(Seed, 0x01de3ab7u));
    Result.Temperament = static_cast<float>(FMath::Lerp(Temperament.X, Temperament.Y, TemperRoll.FRand()));

    if (Coats.IsEmpty()) return Result;
    double TotalWeight = BaseCoatWeight;
    for (const auto& Coat : Coats) TotalWeight += Coat.Weight;
    FRandomStream CoatRoll(HashCombine(Seed, 0xc7d6413bu));
    double Pick = CoatRoll.FRand() * TotalWeight - BaseCoatWeight;
    if (Pick < 0.) return Result;
    for (int32 Index = 0; Index < Coats.Num(); ++Index) {
        Pick -= Coats[Index].Weight;
        if (Pick < 0.0f) {
            Result.CoatIndex = static_cast<uint8>(Index + 1);
            break;
        }
    }
    return Result;
}

void FMythicNpcVariation::ApplyCoat(USkinnedMeshComponent &Mesh, uint8 Index) const {
    if (const FMythicNpcCoat *Coat = FindCoat(Index)) {
        const int32 MaterialCount = FMath::Min(Coat->Materials.Num(), Mesh.GetNumMaterials());
        for (int32 Slot = 0; Slot < MaterialCount; ++Slot) {
            if (Coat->Materials[Slot]) {
                Mesh.SetMaterial(Slot, Coat->Materials[Slot]);
            }
        }
    }
}
