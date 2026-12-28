#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "InputCoreTypes.h"
#include "UI/Dialogue/MythicSpeakerPage.h"
#include "UI/Nameplate/MythicEntityInspectTypes.h"

#include "MythicEntityInspectPage.generated.h"

class UMythicEntityInspectViewModel;
class UTextBlock;
class FMythicModalInputProcessor;

/** Blueprint-skinnable CommonUI page for a viewer-earned entity dossier. */
UCLASS(Abstract, BlueprintType, Blueprintable)
class MYTHIC_API UMythicEntityInspectPage : public UMythicSpeakerPage {
    GENERATED_BODY()

public:
    UMythicEntityInspectPage(const FObjectInitializer& Initializer);
    /** Called by the director only after this page owns the sanitized projection and attention handle. */
    void BeginInspectInputOwnership();
    /** Returns the page-owned viewer-safe Inspect view model. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Entity Inspect")
    UMythicEntityInspectViewModel *GetInspectViewModel() const {
        return ViewModel;
    }

    /**
     * Replaces the current sanitized dossier and notifies Blueprint to rebuild its bounded visual rows. The page must
     * not query actors, PlayerState, LivingWorld, factions, stats or social graphs from the callback.
     */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Entity Inspect")
    void ApplyInspectProjection(
        const FMythicEntityInspectProjection &Projection);

    /** Called after the page-owned view model receives a coherent new dossier. */
    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|Entity Inspect")
    void OnInspectProjectionChanged();

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeDestruct() override;
    virtual void NativeOnDeactivated() override;
    virtual bool NativeOnHandleBackAction() override;
    virtual UWidget* NativeGetDesiredFocusTarget() const override { return const_cast<UMythicEntityInspectPage *>(this); }
    virtual TOptional<FUIInputConfig> GetDesiredInputConfig() const override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> NameText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> RoleText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> FactionText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> RelationshipText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> StandingText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> ThreatText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> LevelText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> TraitsText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> HistoryText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> LikesText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> DislikesText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> ConnectionsText;

private:
    void StopInspectInput();
    void RequestInspectClose();
    bool RouteInspectKey(FKey Key,EInputEvent Event,bool bRepeat);
    void RefreshNativeBindings();

    TSharedPtr<FMythicModalInputProcessor> InspectInput;
    UPROPERTY(Transient, BlueprintReadOnly, Category = "Mythic|Entity Inspect",
              meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UMythicEntityInspectViewModel> ViewModel;
};
