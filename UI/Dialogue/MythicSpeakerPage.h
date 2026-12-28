// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "UI/MythicActivatableWidget.h"
#include "MythicSpeakerPage.generated.h"

class USizeBox;
struct FMythicEntityPresentationInstance;

/** Talk and Inspect share a local view of the actual speaker and the same reading controls. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicSpeakerPage : public UMythicReadingPage {
    GENERATED_BODY()

public:
    UMythicSpeakerPage(const FObjectInitializer &Initializer);

protected:
    void BeginReading(const FMythicEntityPresentationInstance &Speaker);
    virtual void NativeOnInitialized() override;
    virtual void NativeOnDeactivated() override;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> Conversation;
};
