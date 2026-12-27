#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Itemization/Inventory/InventoryProfile.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Death/MythicCorpseTypes.h"

#define LOCTEXT_NAMESPACE "MythicCorpseConfig"

const FMythicCorpseConfig& FMythicCorpseConfig::Get() {
    return UMythicWorldSimulationSettings::Get().Bodies;
}

float FMythicCorpseInfluence::ReadStrength(EMythicDecompStage Stage) const {
    switch (Stage) {
    case EMythicDecompStage::Fresh: return Fresh;
    case EMythicDecompStage::Bloated: return Bloated;
    case EMythicDecompStage::Decayed: return Decayed;
    default: return Skeletal;
    }
}

#if WITH_EDITOR
void FMythicCorpseConfig::FindProblems(TArray<FText>& Problems) const {
    if (Influences.ContainsByPredicate([](const auto& Influence) { return !Influence.Tag.IsValid() || Influence.Radius <= 0.f; })) {
        Problems.Add(LOCTEXT("Influence", "Bodies: every entry of Influences needs a tag and a radius above zero."));
    }
    if (!SearchAction.LoadSynchronous()) Problems.Add(LOCTEXT("NoSearch", "Bodies: set Search Action, or nobody can search bodies."));
    if (!SkinAction.LoadSynchronous()) Problems.Add(LOCTEXT("NoSkin", "Bodies: set Skin Action, or nobody can skin bodies."));
    if (!HuntingSkill.LoadSynchronous()) Problems.Add(LOCTEXT("NoSkill", "Bodies: set Hunting Skill, or everybody skins like a beginner."));
    if (!Slots.LoadSynchronous()) Problems.Add(LOCTEXT("NoSlots", "Bodies: set Slots, or bodies cannot show their goods."));
    for (int32 Index = 1; Index < StageAges.Num(); ++Index) {
        if (StageAges[Index] <= StageAges[Index - 1]) {
            Problems.Add(FText::Format(LOCTEXT("StageAges", "Bodies: entry {0} of Stage Ages must be later than the one before it."), Index));
        }
    }
    if (Throw.ReferenceBodyMassIndex <= 0.f) {
        Problems.Add(LOCTEXT("NoReferenceBuild", "Bodies: set Reference Body Mass Index in Throw above 0, or heavy people fly as far as slim ones."));
    }
    for (const auto& [Frame, Rig] : Rigs) {
        const auto* Mesh = Rig.Mesh.LoadSynchronous();
        const auto* Stance = Rig.Stance.LoadSynchronous();
        const FText Name = FText::FromName(Frame);
        if (!Mesh || !Mesh->GetPhysicsAsset()) {
            Problems.Add(FText::Format(LOCTEXT("NoPhysics", "Bodies: rig {0} needs a mesh with a Physics Asset, or its people fall without physics."), Name));
            continue;
        }
        if (!Stance || Stance->GetSkeleton() != Mesh->GetSkeleton()) {
            Problems.Add(FText::Format(LOCTEXT("WrongStance", "Bodies: rig {0} needs a Stance made for the skeleton of its mesh."), Name));
        }
        if (Rig.BodyMassIndex <= 0.f) {
            Problems.Add(FText::Format(LOCTEXT("NoBuild", "Bodies: set the Body Mass Index of rig {0} above 0, or heavy people sink into the ground."), Name));
        }
        for (const FName Bone : {Bones.Pelvis, Bones.Chest, Bones.Head, Bones.LeftUpperArm, Bones.RightUpperArm, Bones.LeftForearm,
            Bones.RightForearm, Bones.LeftCalf, Bones.RightCalf, Bones.LeftFoot, Bones.RightFoot}) {
            if (Mesh->GetRefSkeleton().FindBoneIndex(Bone) == INDEX_NONE) {
                Problems.Add(FText::Format(LOCTEXT("NoBone", "Bodies: the mesh of rig {0} has no bone '{1}'. Correct its name in Bones."), Name, FText::FromName(Bone)));
            }
        }
    }
}
#endif

FMythicCorpseMotion FMythicCorpseMotion::Resolve(const FMythicLethalBodyImpact& Impact, const FVector& VictimVelocity,
    const FVector& Forward, float MassKg, uint32 Seed, const FMythicCorpseMotionSettings& Settings) {
    FMythicCorpseMotion Result;
    Result.Seed = Seed;
    Result.CarriedVelocity = VictimVelocity.ContainsNaN() ? FVector::ZeroVector
        : (VictimVelocity * Settings.MomentumRetention).GetClampedToMaxSize(Settings.MaxCarriedSpeed);
    const bool bHasImpact = Impact.Source != EMythicCorpseImpactSource::None && !Impact.Direction.ContainsNaN() && !Impact.Direction.IsNearlyZero();
    if (bHasImpact) {
        const float EffectiveMassKg = FMath::IsFinite(MassKg) ? FMath::Clamp(MassKg, 45.f, 250.f) : Settings.ReferenceMassKg;
        const float Strength = .65f + .75f * FMath::Clamp(Impact.DamageFraction, 0.f, 1.75f) + (Impact.bCritical ? .2f : 0.f);
        const float WeaponImpulse = FMath::IsFinite(Impact.WeaponImpactScale) ? FMath::Clamp(Impact.WeaponImpactScale, 0.f, 3.f) : 1.f;
        const FRandomStream HitVariation(static_cast<int32>(HashCombineFast(Seed, 0xb35a27u)));
        const float Speed = FMath::Clamp(Settings.ImpactSpeed * Strength * WeaponImpulse * Settings.ReferenceMassKg / EffectiveMassKg
            * HitVariation.FRandRange(.9f, 1.12f), 0.f, Settings.MaxImpactSpeed);
        Result.ImpactVelocity = Impact.Direction.GetSafeNormal() * Speed;
        const float Lift = Speed * HitVariation.FRandRange(.035f, .12f);
        Result.ImpactVelocity.Z = FMath::Clamp(Result.ImpactVelocity.Z + Lift, -145.0, 85.0);
        Result.ImpactVelocity = Result.ImpactVelocity.GetClampedToMaxSize(Settings.MaxImpactSpeed);
        Result.QuantizedWeaponImpactScale = FMath::RoundToInt(WeaponImpulse * 64.f);
        Result.ContactSide = FMath::RoundToInt(FMath::Clamp(Impact.Contact.X, -1.0, 1.0) * 100.0);
        Result.ContactHeight = FMath::RoundToInt(FMath::Clamp(Impact.Contact.Y, -1.0, 1.0) * 100.0);
        Result.Source = Impact.Source;
    }
    FVector Direction = (Result.CarriedVelocity + Result.ImpactVelocity).GetSafeNormal2D();
    const bool bStationary = Direction.IsNearlyZero();
    if (bStationary) {
        Direction = Forward.GetSafeNormal2D();
        if (Direction.IsNearlyZero() || Direction.ContainsNaN()) Direction = FVector::ForwardVector;
    }
    const FRandomStream Variation(static_cast<int32>(Seed));
    const float Spread = bStationary ? 68.f : Settings.ImpactYawVariation;
    Result.FallDirection = Direction.RotateAngleAxis(Variation.FRandRange(-Spread, Spread), FVector::UpVector);
    return Result;
}

FMythicCorpsePresentation FMythicCorpseMotion::ResolvePresentation(const FMythicCorpseMotionSettings& Settings) const {
    const FVector Forward = FallDirection.IsNearlyZero() ? FVector::ForwardVector : FallDirection.GetSafeNormal2D();
    const float HitStrength = FMath::Clamp(static_cast<float>(ImpactVelocity.Size2D()) / Settings.MaxImpactSpeed, 0.f, 1.f);
    const float MotionStrength = FMath::Clamp(static_cast<float>((CarriedVelocity + ImpactVelocity).Size2D())
        / Settings.MaxLaunchSpeed, 0.f, 1.f);
    const FRandomStream Variation(static_cast<int32>(HashCombineFast(Seed, 0xc7b763u)));
    const float Bank = Variation.FRandRange(-1.15f, 1.15f) + ContactSide * .008f;
    const float Twist = Variation.FRandRange(-1.05f, 1.05f) + ContactSide * .004f;
    const float TipSpeed = Variation.FRandRange(2.4f, 3.2f) + 1.65f * FMath::Max(HitStrength, MotionStrength);

    FMythicCorpsePresentation Result;
    Result.LaunchVelocity = (CarriedVelocity + ImpactVelocity).GetClampedToMaxSize(Settings.MaxLaunchSpeed);
    Result.AngularVelocity = FVector::CrossProduct(FVector::UpVector, Forward) * TipSpeed
        + Forward * Bank + FVector::UpVector * Twist;
    Result.GroundSlide = FMath::Lerp(8.f, 80.f, MotionStrength) * Variation.FRandRange(.74f, 1.16f);
    Result.GroundBankDegrees = FMath::Clamp(Bank * 18.f, -36.f, 36.f);
    return Result;
}

#undef LOCTEXT_NAMESPACE
