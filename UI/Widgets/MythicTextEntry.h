// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CommonUserWidget.h"
#include "MythicTextEntry.generated.h"

class UEditableText;
class UImage;

/** Free text in the front end and collection bars. The native editor owns input and selection. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicTextEntry : public UCommonUserWidget {
    GENERATED_BODY()

public:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UEditableText> Editor;

protected:
    virtual void NativeConstruct() override;
    virtual void NativeOnAddedToFocusPath(const FFocusEvent &Event) override;
    virtual void NativeOnRemovedFromFocusPath(const FFocusEvent &Event) override;
    virtual void NativeOnMouseEnter(const FGeometry &Geometry, const FPointerEvent &Event) override;
    virtual void NativeOnMouseLeave(const FPointerEvent &Event) override;
    virtual FReply NativeOnMouseButtonDown(const FGeometry &Geometry, const FPointerEvent &Event) override;

private:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Pigment;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Nib;
    void ShowState(bool bSound);
    bool bEditing = false;
    bool bPointed = false;
};
