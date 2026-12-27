// Copyright Stellar Games. All Rights Reserved.
#pragma once

#include "GAS/Effects/MythicEffect.h"
#include "MythicMMC_PrimaryFromLevel.generated.h"

/** A primary stat grows with the character's combat level. */
UCLASS(Abstract)
class MYTHIC_API UMythicMMC_PrimaryFromLevel : public UMythicStatCalculation {
    GENERATED_BODY()

public:
    float GrowthAtLevel(int32 Level) const;
    virtual bool Bind(const FMythicEffectModifier &Mod, TArray<FMythicStat> &Keys, UE::MassAbilities::FModifierCalculation &Out) const override;

protected:
    /** The authored growth curve this primary rides. Each subclass answers with its settings row. */
    virtual const struct FCurveTableRowHandle *GetGrowthCurve() const PURE_VIRTUAL(UMythicMMC_PrimaryFromLevel::GetGrowthCurve, return nullptr;);
};

UCLASS()
class MYTHIC_API UMythicMMC_PowerFromLevel : public UMythicMMC_PrimaryFromLevel {
    GENERATED_BODY()

protected:
    virtual const FCurveTableRowHandle *GetGrowthCurve() const override;
};

UCLASS()
class MYTHIC_API UMythicMMC_StrengthFromLevel : public UMythicMMC_PrimaryFromLevel {
    GENERATED_BODY()

protected:
    virtual const FCurveTableRowHandle *GetGrowthCurve() const override;
};
