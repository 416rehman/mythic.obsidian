// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CommonLocalPlayer.h"

#include "MythicLocalPlayer.generated.h"

class IOnlineIdentity;

UCLASS()
class MYTHIC_API UMythicLocalPlayer : public UCommonLocalPlayer
{
	GENERATED_BODY()

public:
	void LoginToOnlineService();
	virtual void PlayerRemoved() override;

private:
	void ClearLoginRequest();

	TWeakPtr<IOnlineIdentity, ESPMode::ThreadSafe> PendingIdentity;
	FDelegateHandle LoginHandle;
	int32 PendingUserNum = INDEX_NONE;
};
