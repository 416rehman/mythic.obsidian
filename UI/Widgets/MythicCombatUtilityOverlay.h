#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/UserWidgetPool.h"
#include "Input/MythicCombatUtilityComponent.h"
#include "UI/MythicHUDSalience.h"
#include "MythicCombatUtilityOverlay.generated.h"

class UCanvasPanel;
class UCommonTextBlock;
class UImage;
class UMythicEntityAttentionSubsystem;
class UMythicEntityPresentationComponent;
class UMythicEntityPresentationRegistry;

struct FMythicSignalPlacement {
    FVector2D Centre;
    FVector2D Direction;

    static FMythicSignalPlacement Fit(FVector2D Offset, bool bBehind, FVector2D ViewCentre, FVector2D Reach,
                                       FVector2D Size, TConstArrayView<FBox2D> Taken);
};

UCLASS(meta = (DisableNativeTick))
class MYTHIC_API UMythicPartySignalWidget : public UUserWidget {
    GENERATED_BODY()
public:
    void Show(const FMythicPartyPing &Call, bool bAlways);
    static bool IsUrgent(const FMythicPartyPing &Call);
    static bool ShouldShow(const FMythicPartyPing &Call, EMythicHUDMode Mode);
    void YieldToAction(bool bCovered);
    void Place(const FMythicSignalPlacement &Layout, float Remaining);
    FGuid Id;
    int32 LastPalette = INDEX_NONE;

private:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> LifeRing;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Mark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Bearing;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Contact;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Command;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Ink;
    bool bConcealed = true;
    bool bEdge = false;
    bool bTarget = false;
    bool bContact = false;
    bool bKeepWords = false;
    bool bWordsVisible = true;
};

UCLASS(meta = (DisableNativeTick))
class MYTHIC_API UMythicCombatUtilityOverlay : public UUserWidget {
    GENERATED_BODY()
public:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    void ReleaseSlateResources(bool bReleaseChildren) override;
    UFUNCTION(BlueprintPure, Category = "Combat Utility")
    int32 GetActivePingCount() const;

protected:
    /** One widget per live signal. Inactive widgets can show a new signal once their fade has ended. */
    UPROPERTY(EditDefaultsOnly, Category = "Signals")
    TSubclassOf<UMythicPartySignalWidget> SignalClass;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCanvasPanel> Field;

private:
    UFUNCTION() void RefreshProjection();
    void HandleAttentionChanged(uint64 Revision);
    void HandleRegistryChanged(const FMythicEntityPresentationInstance &, UMythicEntityPresentationComponent *);
    void Unbind();
    double ServerTime() const;
    UMythicPartySignalWidget *Acquire();
    UMythicPartySignalWidget *AddMarker();
    void Retire();
    void PlaceSignals();
    void SetProjectionActive(bool bActive);
    TWeakObjectPtr<UGameViewportClient> Viewport;
    FDelegateHandle DrawHandle;
    UPROPERTY(Transient) FUserWidgetPool SignalPool{*this};
    TWeakObjectPtr<UMythicCombatUtilityComponent> BoundUtility;
    TWeakObjectPtr<UMythicEntityAttentionSubsystem> BoundAttention;
    TWeakObjectPtr<UMythicEntityPresentationRegistry> BoundRegistry;
    FDelegateHandle AttentionHandle, RegisteredHandle, UnregisteredHandle, SoundHandle;
    TArray<FMythicPartyPing> Pings;
    TArray<FBox2D> Occupied;
    TArray<UMythicPartySignalWidget *> Active;
    UPROPERTY(Transient) TArray<TObjectPtr<UMythicPartySignalWidget>> Markers;
    bool bChoosing = false;
};
