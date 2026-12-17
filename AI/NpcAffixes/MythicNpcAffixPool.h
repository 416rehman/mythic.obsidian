#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "MythicNpcAffixTypes.h"
#include "MythicNpcAffixPool.generated.h"

UCLASS(BlueprintType)
class MYTHIC_API UMythicNpcAffixPool : public UDataAsset {
    GENERATED_BODY()

public:
    /** The selector draws from this list. Leave it empty to use the default affixes. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Affix")
    TArray<FMythicNpcAffixDef> Defs;

    static const TArray<FMythicNpcAffixDef> &Resolve(const UMythicNpcAffixPool *Asset);
};
