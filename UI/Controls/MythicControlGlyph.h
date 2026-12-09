#pragma once
#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "CommonInputTypeEnum.h"
#include "Input/MythicControlsSettings.h"
#include "MythicControlGlyph.generated.h"

class UMythicControlsComponent;
class UCommonActionWidget;
class UCommonInputSubsystem;
class UCommonTextBlock;
class UImage;
class USizeBox;

UCLASS(meta=(DisableNativeTick))
class MYTHIC_API UMythicControlGlyph : public UUserWidget {
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable) void SetControl(EMythicControl InControl);
    void SetDisplayInputType(ECommonInputType Type);
    UPROPERTY(EditAnywhere,BlueprintReadWrite) float GlyphHeight=22;

    /** A remapping screen can preview a key before it belongs to an Enhanced Input action. */
    static bool SetKeyPreview(UImage *Image, const UCommonInputSubsystem *Input,
                              const FKey &Key, ECommonInputType Type, float Height);
protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
private:
    void Refresh();
    void DeviceChanged(ECommonInputType);
    EMythicControl Control=EMythicControl::Count;
    TOptional<ECommonInputType> DisplayInputType;
    TWeakObjectPtr<UMythicControlsComponent> Controls;
    FDelegateHandle Changed;
    FDelegateHandle DeviceHandle;
    UPROPERTY() TObjectPtr<UCommonActionWidget> Modifier;
    UPROPERTY() TObjectPtr<UCommonActionWidget> Button;
    UPROPERTY() TObjectPtr<USizeBox> ModifierBox;
    UPROPERTY() TObjectPtr<USizeBox> ButtonBox;
    UPROPERTY() TObjectPtr<UImage> ModifierPreview;
    UPROPERTY() TObjectPtr<UImage> ButtonPreview;
    UPROPERTY() TObjectPtr<UCommonTextBlock> Plus;
    UPROPERTY() TObjectPtr<UCommonTextBlock> Unbound;
};
