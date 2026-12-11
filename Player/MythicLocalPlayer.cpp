// Copyright Epic Games, Inc. All Rights Reserved.

#include "MythicLocalPlayer.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Mythic.h"
#include "OnlineSubsystem.h"
#include "OnlineSubsystemNames.h"
#include "OnlineSubsystemUtils.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicLocalPlayer)

namespace
{
bool ShouldUseAutoLogin(bool bHasExplicitCredentials, bool bIsEOS, bool bSteamSignedIn)
{
	return bHasExplicitCredentials || (bIsEOS && bSteamSignedIn);
}

bool IsSteamUserSignedIn(int32 LocalUserNum)
{
	IOnlineSubsystem* PlatformSubsystem = IOnlineSubsystem::GetByPlatform();
	if (!PlatformSubsystem || PlatformSubsystem->GetSubsystemName() != STEAM_SUBSYSTEM) return false;
	IOnlineIdentityPtr Identity = PlatformSubsystem->GetIdentityInterface();
	return Identity && Identity->GetLoginStatus(LocalUserNum) == ELoginStatus::LoggedIn;
}
}

void UMythicLocalPlayer::LoginToOnlineService()
{
	if (LoginHandle.IsValid()) return;
	const int32 LocalUserNum = GetLocalPlayerIndex();
	if (LocalUserNum == INDEX_NONE) return;
	IOnlineSubsystem* Service = Online::GetSubsystem(GetWorld());
	IOnlineIdentityPtr Identity = Service ? Service->GetIdentityInterface() : nullptr;
	if (!Identity)
	{
		UE_LOG(Myth, Warning, TEXT("Online identity unavailable for local player %d"), LocalUserNum);
		return;
	}
	if (Identity->GetLoginStatus(LocalUserNum) == ELoginStatus::LoggedIn) return;

	FString AuthType;
	FParse::Value(FCommandLine::Get(), TEXT("AUTH_TYPE="), AuthType);
	const bool bHasExplicitCredentials = !AuthType.IsEmpty();
	const bool bEOS = Service->GetSubsystemName() == EOS_SUBSYSTEM;
	const bool bSteamSignedIn = !bHasExplicitCredentials && bEOS && IsSteamUserSignedIn(LocalUserNum);
	PendingIdentity = Identity;
	PendingUserNum = LocalUserNum;
	LoginHandle = Identity->AddOnLoginCompleteDelegate_Handle(LocalUserNum,
		FOnLoginCompleteDelegate::CreateWeakLambda(this, [this](int32 UserNum, bool bSuccess, const FUniqueNetId&, const FString&)
		{
			ClearLoginRequest();
			if (bSuccess)
			{
				UE_LOG(Myth, Log, TEXT("Online login succeeded for local player %d"), UserNum);
			}
			else
			{
				UE_LOG(Myth, Warning, TEXT("Online login failed for local player %d"), UserNum);
			}
		}));
	const bool bStarted = ShouldUseAutoLogin(bHasExplicitCredentials, bEOS, bSteamSignedIn)
		? Identity->AutoLogin(LocalUserNum)
		: Identity->Login(LocalUserNum, FOnlineAccountCredentials(TEXT("AccountPortal"), TEXT(""), TEXT("")));
	if (!bStarted && LoginHandle.IsValid())
	{
		ClearLoginRequest();
		UE_LOG(Myth, Warning, TEXT("Could not start online login for local player %d"), LocalUserNum);
	}
}

void UMythicLocalPlayer::ClearLoginRequest()
{
	if (IOnlineIdentityPtr Identity = PendingIdentity.Pin())
	{
		Identity->ClearOnLoginCompleteDelegate_Handle(PendingUserNum, LoginHandle);
	}
	LoginHandle.Reset();
	PendingIdentity.Reset();
	PendingUserNum = INDEX_NONE;
}

void UMythicLocalPlayer::PlayerRemoved()
{
	ClearLoginRequest();
	Super::PlayerRemoved();
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicOnlineLoginSelectionTest, "Mythic.Player.Online.LoginSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicOnlineLoginSelectionTest::RunTest(const FString&)
{
	TestTrue(TEXT("Explicit credentials take precedence without a platform account"), ShouldUseAutoLogin(true, true, false));
	TestTrue(TEXT("Explicit credentials also work with alternate online services"), ShouldUseAutoLogin(true, false, false));
	TestTrue(TEXT("EOS uses the signed-in Steam account"), ShouldUseAutoLogin(false, true, true));
	TestFalse(TEXT("EOS opens Account Portal without a signed-in Steam account"), ShouldUseAutoLogin(false, true, false));
	TestFalse(TEXT("An alternate service does not assume EOS token exchange"), ShouldUseAutoLogin(false, false, true));
	return true;
}
#endif

