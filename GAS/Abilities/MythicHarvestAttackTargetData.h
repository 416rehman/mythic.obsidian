#pragma once

#include "Abilities/GameplayAbilityTargetTypes.h"
#include "MythicHarvestAttackTargetData.generated.h"

/** The client nominates a stable node. Authority reconstructs its contact. */
USTRUCT()
struct FMythicHarvestAttackTargetData : public FGameplayAbilityTargetData {
    GENERATED_BODY()

    UPROPERTY()
    FGuid NodeGuid;

    virtual UScriptStruct *GetScriptStruct() const override { return StaticStruct(); }

    bool NetSerialize(FArchive &Ar, UPackageMap *, bool &bOutSuccess) {
        Ar << NodeGuid;
        bOutSuccess = !Ar.IsError() && NodeGuid.IsValid();
        return true;
    }
};

template <>
struct TStructOpsTypeTraits<FMythicHarvestAttackTargetData>
    : TStructOpsTypeTraitsBase2<FMythicHarvestAttackTargetData> {
    enum { WithNetSerializer = true, WithCopy = true };
};
