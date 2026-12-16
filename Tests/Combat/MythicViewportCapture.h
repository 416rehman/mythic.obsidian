#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING && !UE_SERVER
#include "CoreMinimal.h"

struct FMythicViewportCapture {
    void Record(const FString& StopFile);
    void StopRecording();

private:
    struct FRecording;
    TSharedPtr<FRecording> Recording;
};
#endif
