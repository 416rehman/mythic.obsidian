#pragma once

#include "Input/CommonUIActionRouterBase.h"
#include "MythicUIActionRouter.generated.h"

class UMythicHUDLayout;

/** Keep CommonUI acceptance in menus; gameplay receives its original physical key. */
UCLASS()
class MYTHIC_API UMythicUIActionRouter : public UCommonUIActionRouterBase {
    GENERATED_BODY()

public:
    virtual ERouteUIInputResult ProcessInput(FKey Key, EInputEvent InputEvent) const override;
    bool TryRouteViewportMenuBack(const FKey &Key, EInputEvent InputEvent) const;

protected:
    virtual TSharedRef<FCommonAnalogCursor> MakeAnalogCursor() const override;

private:
    bool IsBackKey(const FKey &Key) const;
    UCommonActivatableWidget *FindActiveMenu() const;
    UWidget *FindUnstackedMenu(APlayerController &Controller, UMythicHUDLayout *&HUDMenuHost) const;
};
