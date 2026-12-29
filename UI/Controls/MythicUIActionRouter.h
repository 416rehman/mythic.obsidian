#pragma once

#include "Input/CommonUIActionRouterBase.h"
#include "MythicUIActionRouter.generated.h"

class UMythicCollectionBar;

/** Keep CommonUI acceptance in menus; gameplay receives its original physical key. */
UCLASS()
class MYTHIC_API UMythicUIActionRouter : public UCommonUIActionRouterBase {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Subsystems) override;
    virtual ERouteUIInputResult ProcessInput(FKey Key, EInputEvent InputEvent) const override;
    static bool IsPointerMoving(ULocalPlayer *Local);
    void SetCollection(UMythicCollectionBar *Bar);

protected:
    virtual TSharedRef<FCommonAnalogCursor> MakeAnalogCursor() const override final;

private:
    TWeakObjectPtr<UMythicCollectionBar> Collection;
    void OnPlayerFocus(const FFocusEvent &Event, const FWeakWidgetPath &, const TSharedPtr<SWidget> &Previous,
                       const FWidgetPath &, const TSharedPtr<SWidget> &Target);
#if WITH_EDITOR
    void RestoreViewportInput();
#endif
    bool IsBackKey(const FKey &Key) const;
    UCommonActivatableWidget *FindActiveMenu() const;
};
