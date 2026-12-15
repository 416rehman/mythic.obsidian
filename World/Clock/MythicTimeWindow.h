#pragma once

#include "CoreMinimal.h"
#include "MythicTimeWindow.generated.h"

USTRUCT(BlueprintType)
struct FMythicTimeWindow {
    GENERATED_BODY()

    /** Restrict spawns or shifts to these game hours. Clear to use the normal schedule. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Time")
    bool bEnabled = false;

    /** First hour included, 0 to 24. A later start than the end crosses midnight. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Time", meta = (ClampMin = "0.0", ClampMax = "24.0", EditCondition = "bEnabled"))
    float StartHour = 0.0f;

    /** First hour excluded, 0 to 24. A later end delays closing. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Time", meta = (ClampMin = "0.0", ClampMax = "24.0", EditCondition = "bEnabled"))
    float EndHour = 24.0f;

    bool Contains(float Hour) const {
        if (!bEnabled) return true;
        return StartHour <= EndHour ? Hour >= StartHour && Hour < EndHour : Hour >= StartHour || Hour < EndHour;
    }
};
