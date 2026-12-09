#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MythicSessionRuleValues.generated.h"

/** One live rule value. The same row shape replicates on the GameState and persists in the world save. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSessionRuleValue {
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "Session", meta = (Categories = "Session.Rule"))
    FGameplayTag Rule;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "Session")
    float Value = 0.0f;
};

/** The replicated rule table. Revision moves once per accepted change so a client can tell a redraw from a resend. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSessionRuleSet {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Session")
    TArray<FMythicSessionRuleValue> Values;

    UPROPERTY()
    uint32 Revision = 0;

    bool TryGet(const FGameplayTag &Rule, float &OutValue) const {
        for (const FMythicSessionRuleValue &Row : Values) {
            if (Row.Rule == Rule) {
                OutValue = Row.Value;
                return true;
            }
        }
        return false;
    }

    /** Returns true only when the stored value changed. */
    bool Set(const FGameplayTag &Rule, float Value) {
        for (FMythicSessionRuleValue &Row : Values) {
            if (Row.Rule == Rule) {
                if (Row.Value == Value) {
                    return false;
                }
                Row.Value = Value;
                return true;
            }
        }
        FMythicSessionRuleValue &Row = Values.AddDefaulted_GetRef();
        Row.Rule = Rule;
        Row.Value = Value;
        return true;
    }
};
