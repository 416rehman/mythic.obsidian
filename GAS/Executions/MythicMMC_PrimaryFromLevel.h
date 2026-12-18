// Copyright Stellar Games. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "GameplayModMagnitudeCalculation.h"
#include "MythicMMC_PrimaryFromLevel.generated.h"

/** Live combat XP belongs to the recipient, even when someone else grants the effect. */
UCLASS(Abstract)
class MYTHIC_API UMythicMMC_PrimaryFromLevel : public UGameplayModMagnitudeCalculation {
    GENERATED_BODY()

public:
    UMythicMMC_PrimaryFromLevel();
    float GrowthAtLevel(int32 Level) const;

    virtual float CalculateBaseMagnitude_Implementation(const FGameplayEffectSpec &Spec) const override;

protected:
    /** The authored growth curve this primary rides. Each subclass answers with its settings row. */
    virtual const struct FCurveTableRowHandle *GetGrowthCurve() const PURE_VIRTUAL(UMythicMMC_PrimaryFromLevel::GetGrowthCurve, return nullptr;);

    FGameplayEffectAttributeCaptureDefinition XpDef;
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
