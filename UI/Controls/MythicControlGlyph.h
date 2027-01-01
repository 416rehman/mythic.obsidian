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

UCLASS(Abstract, Blueprintable, meta = (DisableNativeTick))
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
    /** Height of a binding preview in design units. Keep it within the key's line and test larger text. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Binding", meta=(ClampMin="1"))
    float GlyphHeight = 0.f;

    /** Fraction of the key occupied by the assign symbol. Smaller leaves more quiet space inside the key. */
    UPROPERTY(EditDefaultsOnly, Category="Binding", meta=(ClampMin="0", ClampMax="1"))
    float AssignScale = 0.f;

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
private:
    bool SetKeyPreview(UImage *Image, const UCommonInputSubsystem *Input,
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
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UOverlay> Preview;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Ground;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> Button;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> ButtonBox;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> ButtonPreview;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Unbound;
};
