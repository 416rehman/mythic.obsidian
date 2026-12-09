#pragma once

#include "Components/Button.h"
#include "UI/MythicActivatableWidget.h"
#include "World/Death/MythicCorpseTypes.h"
#include "MythicCorpseLootWidget.generated.h"

class AMythicCorpse;
class UScrollBox;
class UTextBlock;

UCLASS()
class UMythicCorpseLootButton : public UButton {
    GENERATED_BODY()

public:
    void BindItem(AMythicCorpse &Source, const FMythicCorpseLootItem &Entry);

private:
    UFUNCTION()
    void TakeItem();

    TWeakObjectPtr<AMythicCorpse> Corpse;
    FMythicCorpseLootItem Item;
};

UCLASS()
class UMythicCorpseLootWidget : public UMythicActivatableWidget {
    GENERATED_BODY()

public:
    UMythicCorpseLootWidget();

    bool IsShowing(const AMythicCorpse *Source) const { return Corpse.Get() == Source; }
    void ShowContents(AMythicCorpse &Source, const TArray<FMythicCorpseLootItem> &Items, const FText &Status);

protected:
    virtual TSharedRef<SWidget> RebuildWidget() override;
    virtual void NativeTick(const FGeometry &Geometry, float DeltaSeconds) override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;

private:
    UFUNCTION()
    void CloseLoot();

    void RefreshContents();

    TWeakObjectPtr<AMythicCorpse> Corpse;
    TArray<FMythicCorpseLootItem> Contents;
    FText CurrentStatus;

    UPROPERTY(Transient)
    TObjectPtr<UScrollBox> Rows;

    UPROPERTY(Transient)
    TObjectPtr<UButton> CloseButton;

    UPROPERTY(Transient)
    TObjectPtr<UTextBlock> StatusLabel;
};
