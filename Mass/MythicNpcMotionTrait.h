#pragma once

#include "MassEntityTraitBase.h"
#include "MythicNpcMotionTrait.generated.h"

UCLASS()
class MYTHIC_API UMythicNpcMotionTrait final : public UMassEntityTraitBase {
    GENERATED_BODY()

    virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
};
