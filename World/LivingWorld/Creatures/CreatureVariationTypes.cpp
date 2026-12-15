#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"

#include "World/Entity/MythicEntityId.h"
#include "Components/SkinnedMeshComponent.h"

uint32 FMythicCreatureVariationProfile::IdentitySeed(const FMythicEntityId &Entity, uint8 KindIndex, TOptional<uint32> GenerationSeed) {
    const FGuid &Guid = Entity.GetAuthorityGuid();
    const uint32 Identity = GenerationSeed.IsSet() ? GenerationSeed.GetValue()
        : HashCombine(HashCombine(Guid.A, Guid.B), HashCombine(Guid.C, Guid.D));
    const uint32 Seed = HashCombine(Identity, HashCombine(static_cast<uint8>(Entity.GetDomain()), KindIndex));
    return Seed == 0 ? 1u : Seed;
}

FTransform FMythicCreatureVariationProfile::MeshOffset(const FTransform &DefaultMesh, float ForwardYaw, float BodyScale) {
    const FQuat Yaw(FVector::UpVector, FMath::DegreesToRadians(ForwardYaw));
    return FTransform(Yaw * DefaultMesh.GetRotation(), Yaw.RotateVector(DefaultMesh.GetLocation()) * BodyScale,
                      DefaultMesh.GetScale3D() * BodyScale);
}

FMythicCreatureIndividual FMythicCreatureVariationProfile::Roll(uint32 Seed) const {
    FMythicCreatureIndividual Result;
    if (!bEnabled || Seed == 0) {
        return Result;
    }

    FRandomStream AgeRoll(HashCombine(Seed, 0x372ad8c9u));
    const float Age = AgeRoll.FRand();
    const FVector2D *Scale = &AdultScale;
    if (Age < YoungFraction) {
        Result.Age = EMythicCreatureAge::Young;
        Scale = &YoungScale;
    } else if (Age >= 1.0f - OlderFraction) {
        Result.Age = EMythicCreatureAge::Older;
        Scale = &OlderScale;
    }
    Result.BodyScale = FMath::Clamp(static_cast<float>(FMath::Lerp(Scale->X, Scale->Y, AgeRoll.FRand())), .50f, 1.25f);

    FRandomStream TemperRoll(HashCombine(Seed, 0x01de3ab7u));
    Result.Temperament = FMath::Clamp(static_cast<float>(FMath::Lerp(Temperament.X, Temperament.Y, TemperRoll.FRand())), .50f, 1.50f);

    const int32 CoatCount = FMath::Min(Coats.Num(), static_cast<int32>(MAX_uint8));
    const float BaseWeight = FMath::Max(0.0f, BaseCoatWeight);
    float TotalWeight = BaseWeight;
    for (int32 Index = 0; Index < CoatCount; ++Index) {
        TotalWeight += FMath::Max(0.0f, Coats[Index].Weight);
    }
    if (CoatCount == 0 || TotalWeight <= UE_SMALL_NUMBER) {
        return Result;
    }
    FRandomStream CoatRoll(HashCombine(Seed, 0xc7d6413bu));
    float Pick = CoatRoll.FRand() * TotalWeight - BaseWeight;
    if (Pick < 0.0f) {
        return Result;
    }
    for (int32 Index = 0; Index < CoatCount; ++Index) {
        Pick -= FMath::Max(0.0f, Coats[Index].Weight);
        if (Pick < 0.0f) {
            Result.CoatIndex = static_cast<uint8>(Index + 1);
            break;
        }
    }
    return Result;
}

void FMythicCreatureVariationProfile::ApplyCoat(USkinnedMeshComponent &Mesh, uint8 Index) const {
    if (const FMythicCreatureCoat *Coat = FindCoat(Index)) {
        const int32 MaterialCount = FMath::Min(Coat->Materials.Num(), Mesh.GetNumMaterials());
        for (int32 Slot = 0; Slot < MaterialCount; ++Slot) {
            if (Coat->Materials[Slot]) {
                Mesh.SetMaterial(Slot, Coat->Materials[Slot]);
            }
        }
    }
}
