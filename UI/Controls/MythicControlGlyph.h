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
    void ShowKey(EMythicControl Action, bool bGamepad, FKey Key);

    /** Show a remapped gameplay chord even while a menu owns its keys. */
    void SetBindingHint(bool bPreview);

    /** Keeps the extra rim on the committing key through device changes. Guard completes it only when accepted. */
    void SetGesture(bool bSustained, bool bActive);
    void SetHoldProgress(float Progress, float Seconds);
    UPROPERTY(EditAnywhere,BlueprintReadWrite) float GlyphHeight=22;

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
private:
    static bool SetKeyPreview(UImage *Image, const UCommonInputSubsystem *Input,
                              const FKey &Key, ECommonInputType Type, float Height);
    void Refresh();
    void DeviceChanged(ECommonInputType);
    bool bSustainedPress = false;
    void RefreshGesture();
    float GestureProgress = 0.f;
    EMythicControl Control=EMythicControl::Count;
    TOptional<ECommonInputType> DisplayInputType;
    TOptional<FKey> PreviewKey;
    bool bBindingHint = false;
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
