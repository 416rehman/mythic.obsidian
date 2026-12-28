// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "UI/MythicActivatableWidget.h"
#include "MythicSpeakerPage.generated.h"

class UScrollBox;
class USizeBox;
struct FMythicEntityPresentationInstance;

/** Talk and Inspect share a local view of the actual speaker and the same reading controls. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicSpeakerPage : public UMythicActivatableWidget {
    GENERATED_BODY()

public:
    UMythicSpeakerPage(const FObjectInitializer &Initializer);

protected:
    void BeginReading(const FMythicEntityPresentationInstance &Speaker);
    virtual void NativeOnInitialized() override;
    virtual void NativeOnDeactivated() override;
    virtual FReply NativeOnAnalogValueChanged(const FGeometry &Geometry, const FAnalogInputEvent &Event) override;
    virtual FReply NativeOnKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> Conversation;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UScrollBox> Transcript;

private:
    void ScrollReading(float Amount);
};
