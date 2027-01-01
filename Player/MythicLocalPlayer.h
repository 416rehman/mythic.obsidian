// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CommonLocalPlayer.h"
#include "Character/Appearance/MythicAppearanceTypes.h"

#include "MythicLocalPlayer.generated.h"

class IOnlineIdentity;
class UMaterialInstanceDynamic;
class UWidget;
struct FMythicMenuView;

DECLARE_MULTICAST_DELEGATE_OneParam(FMythicLoginResult, bool);

/** The local player's choice survives browsing, menu changes and temporary gaps in equipment. */
struct MYTHIC_API FMythicComparisonChoice
{
    bool IsEnabled() const { return PreferredSlot != INDEX_NONE; }
    int32 Resolve(TConstArrayView<int32> Occupied) const;
    void Advance(TConstArrayView<int32> Occupied);

private:
    int32 PreferredSlot = INDEX_NONE;
};

enum class EMythicLoginRoute : uint8
{
	Automatic,
	StoredToken,
	AccountPortal
};

UCLASS()
class MYTHIC_API UMythicLocalPlayer : public UCommonLocalPlayer
{
	GENERATED_BODY()

public:
	void LoginToOnlineService();
	bool IsSigningIn() const { return LoginHandle.IsValid(); }
	bool IsRestoringLogin() const { return IsSigningIn() && PendingRoute != EMythicLoginRoute::AccountPortal; }
	FMythicLoginResult OnLoginResult;
    FMythicComparisonChoice GearComparison;

    /** The controller hearing the reason goes away before the title can show it. */
    struct FVisitNotice {
        FText Title;
        FText Reason;
    };
    bool HasVisitNotice() const { return !VisitNotice.Reason.IsEmpty(); }
    bool KeepVisitNotice(const FText &Title, const FText &Reason);
    FVisitNotice TakeVisitNotice();
    void PrepareVisit(const FMythicFirstVisit &Visit);
    void CancelVisit();
    TOptional<FMythicFirstVisit> TakeVisit();

    void WatchWind(UMaterialInstanceDynamic &Brush);
    void ReleaseWind(UMaterialInstanceDynamic &Brush);
    /** Resume a recipe if the next station also offers it. */
    TWeakObjectPtr<const class UConversionRecipe> LastRecipe;
	virtual void PlayerRemoved() override;
	virtual void GetViewPoint(FMinimalViewInfo& OutViewInfo) const override;
	virtual FSceneView* CalcSceneView(FSceneViewFamily* ViewFamily, FVector& OutViewLocation,
		FRotator& OutViewRotation, FViewport* Viewport, FViewElementDrawer* ViewDrawer = nullptr,
		int32 StereoViewIndex = INDEX_NONE) override;

	/** Local scene framing only. A closing widget may release only the shot it opened. */
	void FrameCharacter(const UObject& Owner);
	void FrameConversation(const UObject& Owner, const FVector& Subject, const struct FMythicEntityPresentationInstance& Speaker);
    void AlignMenuView(const UObject& Owner, float Centre, UWidget* IncomingPage = nullptr, UWidget* PageActions = nullptr);
	void ReleaseMenuView(const UObject& Owner, bool bKeepPanelVisible = false);
	bool IsFramingPlayer(const APawn& Pawn) const;
    void SetCameraPreview(const UObject &Owner, bool bPreview, bool bFromEyes = false,
                          FVector2D Sides = FVector2D::ZeroVector, const UWidget *Actions = nullptr);
    TOptional<bool> PreviewFromEyes() const {
        return CameraPreview.IsValid() ? TOptional<bool>(bEyeLevel) : TOptional<bool>();
    }

private:
    FVisitNotice VisitNotice;
    TOptional<FMythicFirstVisit> PendingVisit;
    FUniqueNetIdRepl VisitingUser;
	mutable TSharedPtr<FMythicMenuView> MenuView;
    void UpdateWindView(const FVector &Camera, double ViewYaw);
    TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> WindBrushes;
    FLinearColor WindView = FLinearColor::Transparent;
    FIntPoint PreviousViewSize = FIntPoint::ZeroValue;
    TWeakObjectPtr<const UObject> CameraPreview;
    bool bEyeLevel = false;
    TWeakObjectPtr<APlayerController> PausedPreview;
    FVector2D PreviewSides = FVector2D::ZeroVector;
    float PreviewBlend = 0.f;
    TWeakObjectPtr<const UWidget> PreviewActions;
    double FootLine = 1.;

	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> SubjectGrade;

    void FramePreview(FMinimalViewInfo &View) const;

	void StartLogin(EMythicLoginRoute Route);
	void ClearLoginRequest();

	TWeakPtr<IOnlineIdentity, ESPMode::ThreadSafe> PendingIdentity;
	FDelegateHandle LoginHandle;
	int32 PendingUserNum = INDEX_NONE;
	EMythicLoginRoute PendingRoute = EMythicLoginRoute::Automatic;
};
