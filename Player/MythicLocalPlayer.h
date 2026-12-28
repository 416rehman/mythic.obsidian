// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CommonLocalPlayer.h"

#include "MythicLocalPlayer.generated.h"

class IOnlineIdentity;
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
	FMythicLoginResult OnLoginResult;
    FMythicComparisonChoice GearComparison;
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
	void SetCameraPreview(const UObject& Owner, bool bPreview) {
		if (bPreview) CameraPreview = &Owner;
		else if (CameraPreview == &Owner) CameraPreview.Reset();
	}

private:
	mutable TSharedPtr<FMythicMenuView> MenuView;
	TWeakObjectPtr<const UObject> CameraPreview;

	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> SubjectGrade;

	void StartLogin(EMythicLoginRoute Route);
	void ClearLoginRequest();

	TWeakPtr<IOnlineIdentity, ESPMode::ThreadSafe> PendingIdentity;
	FDelegateHandle LoginHandle;
	int32 PendingUserNum = INDEX_NONE;
	EMythicLoginRoute PendingRoute = EMythicLoginRoute::Automatic;
};
