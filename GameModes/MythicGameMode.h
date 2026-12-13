
#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemInterface.h"
#include "Containers/ArrayView.h"
#include "GameFramework/GameModeBase.h"
#include "MythicGameMode.generated.h"

class UMythicAbilitySystemComponent;
class UMythicSaveGameSubsystem;
UCLASS(Config=Game)
class MYTHIC_API AMythicGameMode : public AGameModeBase {
    GENERATED_BODY()

public:
    /** The latest request replaces the player's pending respawn on the authority Clock. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Mythic")
    void RequestRespawn(AController *Controller);

    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Logout(AController *Exiting) override;
    virtual void OnPostLogin(AController *NewPlayer) override;
    virtual void RestartPlayer(AController *NewPlayer) override;
    virtual void HandleSeamlessTravelPlayer(AController*& Controller) override;

    /**
     * Shipping dedicated servers refuse a connection without an account, which would otherwise play a guest character
     * shared by strangers. An account already in play is let in: OnPostLogin hands it the character.
     */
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

    int32 GetPendingRespawnCount() const { return PendingRespawns.Num(); }

protected:
    void CancelRespawn(AController *Controller);
    void HandleRespawn(TWeakObjectPtr<AController> Player, TWeakObjectPtr<APawn> Corpse);

    TMap<TWeakObjectPtr<AController>, uint64> PendingRespawns;

    UMythicSaveGameSubsystem *GetSaveSubsystem() const;

    /** Failed local logins stay out of play without closing the session for other players. */
    void FailCharacterLogin(APlayerController *Player, const FText &Reason);

    /**
     * Sends a remote player back to its main menu with Reason and closes its connection; its Logout follows once the
     * connection is gone. False when Player has no connection to close.
     */
    bool RemovePlayer(APlayerController *Player, const FText &Reason);
};
