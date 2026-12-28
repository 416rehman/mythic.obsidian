#pragma once
#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "MythicAbilityReticleWidget.generated.h"

/** Passive pointer for the aim position used by the current ability. Never takes CommonUI focus. */
UCLASS(Blueprintable)
class MYTHIC_API UMythicAbilityReticleWidget : public UUserWidget {
    GENERATED_BODY()
public:
    explicit UMythicAbilityReticleWidget(const FObjectInitializer& Initializer);
protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

    void PlaceAimPoint(const TOptional<FVector2D> &Position);

    /** Use a centered pivot and automatic size in the full player canvas. The brush controls the sight artwork. */
    UPROPERTY(BlueprintReadOnly, Category = "Aim", meta = (BindWidget))
    TObjectPtr<class UImage> AimPoint;
};
