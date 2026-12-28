

#pragma once
#include "CommonActivatableWidget.h"
#include "GameplayTagContainer.h"
#include "MythicActivatableWidget.generated.h"

struct FUIInputConfig;
class UListView;
class UScrollBox;

DECLARE_DYNAMIC_DELEGATE(FInputActionExecutedDelegate);

USTRUCT(BlueprintType)
struct FInputActionBindingHandle
{
	GENERATED_BODY()

public:
	FUIActionBindingHandle Handle;
};

UENUM(BlueprintType)
enum class EMythicWidgetInputMode : uint8
{
    Default,
    GameAndMenu,
    Game,
    Menu
};

UCLASS(Blueprintable)
class MYTHIC_API UMythicActivatableWidget : public UCommonActivatableWidget
{
    GENERATED_BODY()

protected:
    static UWidget *EntryOrList(UListView *List);

    virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

    /**
     * A child named FocusRing lights while this widget is anywhere in the focus path. List entries and other
     * leaf widgets get a visible controller focus state by authoring that one child, no wiring per widget.
     */
    virtual void NativeOnAddedToFocusPath(const FFocusEvent &InFocusEvent) override;
    virtual void NativeOnRemovedFromFocusPath(const FFocusEvent &InFocusEvent) override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry& Geometry,const FKeyEvent& Event) override;

public:
	void RequestBack();

	/** In a menu, reading-order navigation takes precedence over a shared gameplay shortcut. */
	void ConfigureMenuDismissAction();
	/**
	 * Gives an active child page one chance to close local modal state before its owning screen handles Back.
	 * Ordinary pages return false so Back remains owned by the container that was pushed onto the CommonUI layer.
	 */
	virtual bool TryHandleNestedBackAction() { return false; }

	UFUNCTION(BlueprintCallable, Category = MythicActivatableWidget)
	void RegisterInputActionBinding(UInputAction* InputAction, EInputEvent InputType,
	                                const FInputActionExecutedDelegate& Callback, bool ShowInActionBar,
	                                FInputActionBindingHandle& BindingHandle);

	UFUNCTION(BlueprintCallable, Category = MythicActivatableWidget)
	void UnregisterInputBinding(FInputActionBindingHandle BindingHandle);

	UFUNCTION(BlueprintCallable, Category = MythicActivatableWidget)
	void UnregisterAllBindings();

    virtual TOptional<FUIInputConfig> GetDesiredInputConfig() const override;

private:
    FUIActionBindingHandle MenuDismissBinding;

    UPROPERTY()
	TArray<FUIActionBindingHandle> BindingHandles;

#if WITH_EDITOR
    virtual void ValidateCompiledWidgetTree(const UWidgetTree& BlueprintWidgetTree, class IWidgetCompilerLog& CompileLog) const override;
#endif

protected:
    /** The desired input mode to use while this UI is activated, for example do you want key presses to still reach the game/player controller? */
    UPROPERTY(EditDefaultsOnly, Category = Input)
    EMythicWidgetInputMode InputConfig = EMythicWidgetInputMode::GameAndMenu;

    /** The desired mouse behavior when the game gets input. */
    UPROPERTY(EditDefaultsOnly, Category = Input)
    EMouseCaptureMode GameMouseCaptureMode = EMouseCaptureMode::CapturePermanently;
};

/** A separately scrollable reading beside a focused list of choices. */
UCLASS(Abstract)
class MYTHIC_API UMythicReadingPage : public UMythicActivatableWidget {
    GENERATED_BODY()

protected:
    virtual FReply NativeOnAnalogValueChanged(const FGeometry &Geometry, const FAnalogInputEvent &Event) override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UScrollBox> Transcript;

private:
    void ScrollReading(float Amount);
};
