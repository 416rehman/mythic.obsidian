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

int32 FMythicComparisonChoice::Resolve(TConstArrayView<int32> Occupied) const
{
    if (!IsEnabled() || Occupied.IsEmpty()) return INDEX_NONE;
    return Occupied.Contains(PreferredSlot) ? PreferredSlot : Occupied[0];
}

void FMythicComparisonChoice::Advance(TConstArrayView<int32> Occupied)
{
    if (Occupied.IsEmpty()) return;
    const int32 Next = Occupied.IndexOfByKey(Resolve(Occupied)) + 1;
    PreferredSlot = Occupied.IsValidIndex(Next) ? Occupied[Next] : INDEX_NONE;
}

namespace
{
// The engine's AutoLogin covers launcher and command-line credentials and Steam, so a Steam player's Epic link is used.
// Other desktop players sign in silently with the token the EOS SDK stored last time, and see Account Portal only once.
EMythicLoginRoute SelectLoginRoute(bool bHasExplicitCredentials, bool bIsEOS, bool bSteamSignedIn)
{
	if (bHasExplicitCredentials || (bIsEOS && bSteamSignedIn)) return EMythicLoginRoute::Automatic;
	return bIsEOS ? EMythicLoginRoute::StoredToken : EMythicLoginRoute::AccountPortal;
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
	if (LocalUserNum == INDEX_NONE)
	{
		OnLoginResult.Broadcast(false);
		return;
	}
	IOnlineSubsystem* Service = Online::GetSubsystem(GetWorld());
	IOnlineIdentityPtr Identity = Service ? Service->GetIdentityInterface() : nullptr;
	if (!Identity)
	{
		UE_LOG(Myth, Warning, TEXT("Online identity unavailable for local player %d"), LocalUserNum);
		OnLoginResult.Broadcast(false);
		return;
	}
	if (Identity->GetLoginStatus(LocalUserNum) == ELoginStatus::LoggedIn)
	{
		OnLoginResult.Broadcast(true);
		return;
	}

	FString AuthType;
	FParse::Value(FCommandLine::Get(), TEXT("AUTH_TYPE="), AuthType);
	const bool bHasExplicitCredentials = !AuthType.IsEmpty();
	const bool bEOS = Service->GetSubsystemName() == EOS_SUBSYSTEM;
	const bool bSteamSignedIn = !bHasExplicitCredentials && bEOS && IsSteamUserSignedIn(LocalUserNum);
	PendingIdentity = Identity;
	PendingUserNum = LocalUserNum;
	StartLogin(SelectLoginRoute(bHasExplicitCredentials, bEOS, bSteamSignedIn));
}

void UMythicLocalPlayer::StartLogin(EMythicLoginRoute Route)
{
	IOnlineIdentityPtr Identity = PendingIdentity.Pin();
	if (!Identity)
	{
		ClearLoginRequest();
		OnLoginResult.Broadcast(false);
		return;
	}
	PendingRoute = Route;
	LoginHandle = Identity->AddOnLoginCompleteDelegate_Handle(PendingUserNum,
		FOnLoginCompleteDelegate::CreateWeakLambda(this, [this](int32 UserNum, bool bSuccess, const FUniqueNetId&, const FString& Error)
		{
			if (bSuccess)
			{
				UE_LOG(Myth, Log, TEXT("Online login succeeded for local player %d"), UserNum);
			}
			else if (PendingRoute == EMythicLoginRoute::StoredToken)
			{
				// No stored token, or the SDK revoked and deleted it.
				UE_LOG(Myth, Log, TEXT("Stored online login unavailable for local player %d (%s)"), UserNum, *Error);
				if (IOnlineIdentityPtr Pending = PendingIdentity.Pin())
				{
					Pending->ClearOnLoginCompleteDelegate_Handle(PendingUserNum, LoginHandle);
				}
				LoginHandle.Reset();
				StartLogin(EMythicLoginRoute::AccountPortal);
				return;
			}
			else
			{
				UE_LOG(Myth, Warning, TEXT("Online login failed for local player %d (%s)"), UserNum, *Error);
			}
			ClearLoginRequest();
			OnLoginResult.Broadcast(bSuccess);
		}));
	bool bStarted = false;
	switch (Route)
	{
	case EMythicLoginRoute::Automatic:
		bStarted = Identity->AutoLogin(PendingUserNum);
		break;
	case EMythicLoginRoute::StoredToken:
		bStarted = Identity->Login(PendingUserNum, FOnlineAccountCredentials(TEXT("persistentauth"), TEXT(""), TEXT("")));
		break;
	case EMythicLoginRoute::AccountPortal:
		bStarted = Identity->Login(PendingUserNum, FOnlineAccountCredentials(TEXT("accountportal"), TEXT(""), TEXT("")));
		break;
	}
	if (!bStarted && LoginHandle.IsValid())
	{
		UE_LOG(Myth, Warning, TEXT("Could not start online login for local player %d"), PendingUserNum);
		ClearLoginRequest();
		OnLoginResult.Broadcast(false);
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

bool UMythicLocalPlayer::KeepVisitNotice(const FText &Title, const FText &Reason)
{
    // A close during the host's fade can arrive again when the server drains its connections.
    if (HasVisitNotice() || Reason.IsEmpty()) return false;
    VisitNotice = {Title, Reason};
    return true;
}

UMythicLocalPlayer::FVisitNotice UMythicLocalPlayer::TakeVisitNotice()
{
    auto Notice = MoveTemp(VisitNotice);
    VisitNotice = {};
    return Notice;
}

void UMythicLocalPlayer::PrepareVisit(const FMythicFirstVisit &Visit)
{
    VisitingUser = GetPreferredUniqueNetId();
    PendingVisit = Visit;
}

void UMythicLocalPlayer::CancelVisit()
{
    VisitingUser = FUniqueNetIdRepl();
    PendingVisit.Reset();
}

TOptional<FMythicFirstVisit> UMythicLocalPlayer::TakeVisit()
{
    TOptional<FMythicFirstVisit> Visit;
    if (VisitingUser.IsValid() && VisitingUser == GetPreferredUniqueNetId()) Visit = MoveTemp(PendingVisit);
    CancelVisit();
    return Visit;
}

void UMythicLocalPlayer::PlayerRemoved()
{
    VisitNotice = {};
    CancelVisit();
	MenuView.Reset();
	ClearLoginRequest();
	Super::PlayerRemoved();
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicOnlineLoginSelectionTest, "Mythic.Player.Online.LoginSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicOnlineLoginSelectionTest::RunTest(const FString&)
{
	TestTrue(TEXT("Launcher and command-line credentials go through AutoLogin"), SelectLoginRoute(true, true, false) == EMythicLoginRoute::Automatic);
	TestTrue(TEXT("Explicit credentials also work with alternate online services"), SelectLoginRoute(true, false, false) == EMythicLoginRoute::Automatic);
	TestTrue(TEXT("EOS uses the signed-in Steam account"), SelectLoginRoute(false, true, true) == EMythicLoginRoute::Automatic);
	TestTrue(TEXT("EOS without Steam tries the stored token first"), SelectLoginRoute(false, true, false) == EMythicLoginRoute::StoredToken);
	TestTrue(TEXT("An alternate service does not assume EOS token exchange"), SelectLoginRoute(false, false, true) == EMythicLoginRoute::AccountPortal);
	return true;
}
#endif

