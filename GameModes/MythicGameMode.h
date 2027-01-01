
#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "GameFramework/GameModeBase.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicGameMode.generated.h"

class UMythicSaveGameSubsystem;
class AMythicPlayerController;
struct FMythicGuestProof;
struct FMythicFirstVisit;
enum class EMythicWorldLeave : uint8;

UCLASS(Config=Game)
class MYTHIC_API AMythicGameMode : public AGameModeBase {
    GENERATED_BODY()

public:
    /** Schedule one rise around the player's death location on the authority Clock. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Mythic")
    void RequestRespawn(AController *Controller);

    virtual void StartPlay() override;
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Logout(AController *Exiting) override;
    /** Saves a leaving player's character and frees it for the next login. Call while the player still has a body. */
    void PutAwayCharacter(const APlayerController &Leaving);
    /** Sends every remote player to their main menu with the reason, before this world closes its connections. */
    void SendPlayersHome(EMythicWorldLeave Outcome);
    virtual void OnPostLogin(AController *NewPlayer) override;
    void FinishFirstVisit(AMythicPlayerController *Player, const FMythicFirstVisit *Visit);
    void FinishGuestLogin(AMythicPlayerController *Player, const FMythicGuestProof &Proof);
    virtual void RestartPlayer(AController *NewPlayer) override;
    virtual void HandleSeamlessTravelPlayer(AController*& Controller) override;

    /** A local guest profile never counts as an account on a Shipping dedicated server. */
    virtual void PreLogin(const FString &Options, const FString &Address, const FUniqueNetIdRepl &UniqueId,
                          FString &ErrorMessage) override;

    /** Server only. Authored DedicatedServerAdminNetIds plus -MythicAdminNetIds=a,b, resolved once in BeginPlay. */
    TArray<FString> AdminNetIds;

    /**
     * Standalone: the local player. Listen server: the local player when bListenHostIsAdmin. Dedicated: a non-empty
     * net id on the admin list. An invalid or empty id is never admin, even when the list holds an empty string.
     */
    static bool ResolveSessionAdmin(bool bLocalController, ENetMode NetMode, const FString &NetId,
                                    TConstArrayView<FString> AdminIds, bool bListenHostIsAdmin);

    /** Recomputes and writes the controller's PlayerState admin bit. Runs on login, seamless travel and BeginPlay. */
    void StampSessionAdmin(AController *Controller);

    float GetAutosaveTimeRemaining() const;

    int32 GetPendingPlacementCount() const { return PendingPlacements.Num(); }

private:
    struct FGuestChallenge {
        FGuid Nonce;
        uint64 Deadline;
    };
    TMap<TWeakObjectPtr<AController>, FGuestChallenge> GuestChallenges;

    void ExpireGuestLogin(TWeakObjectPtr<AController> Player);
    FGuid ConsumeGuestChallenge(AController *Player);
    struct FPendingVisitor {
        FString Slot;
        TWeakObjectPtr<APlayerState> State;
        uint64 Deadline;
    };
    TMap<TWeakObjectPtr<AController>, FPendingVisitor> FirstVisits;
    void ExpireFirstVisit(TWeakObjectPtr<AController> Player);
    bool TakeFirstVisit(AController *Player, FPendingVisitor &Pending);
    void LoadLoginCharacter(AController *NewPlayer, const FString &Slot);
    void AdmitCharacter(AController *NewPlayer, const FString &Slot);

    friend class UMythicWorldSaveSubsystem;
    void WorldRestoreFinished(bool bSuccess);
    TArray<TWeakObjectPtr<AController>> WaitingForWorld;
    bool bStartPlayDeferred = false;

    struct FPlayerPlacement {
        TWeakObjectPtr<APlayerController> Player;
        TWeakObjectPtr<APawn> Corpse;
        TOptional<FVector> Death;
        FMythicEntityId Stake;
        uint32 Attempt = 0;
    };

    void SchedulePlacement(const FPlayerPlacement &Request, double Delay);
    void CancelPlacement(AController *Controller);
    void PlacePlayer(FPlayerPlacement Request);
    TMap<TWeakObjectPtr<AController>, uint64> PendingPlacements;

protected:
    UMythicSaveGameSubsystem *GetSaveSubsystem() const;

    /** Failed local logins stay out of play without closing the session for other players. */
    void FailCharacterLogin(APlayerController *Player, const FText &Reason);

    /**
     * Sends a remote player back to its main menu with Reason and closes its connection; its Logout follows once the
     * connection is gone. False when Player has no connection to close.
     */
    bool RemovePlayer(APlayerController *Player, const FText &Reason);
};
