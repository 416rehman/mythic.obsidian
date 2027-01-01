// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CommonGameInstance.h"
#include "UObject/UObjectGlobals.h"
#include "MythicGameInstance.generated.h"

class UMythicConfirmPromptWidget;
enum class EMythicWorldLeave : uint8;

UCLASS(Config = Game)
class MYTHIC_API UMythicGameInstance : public UCommonGameInstance {
    GENERATED_BODY()

public:
    /** CommonSession identifies a map by its long package name, already provided by the server setting. */
    static FPrimaryAssetId GetPlayMapId();

    /** Travel to the campaign configured for this build. Persistence owns the player and world records. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Session")
    void ContinueGame();

    FSimpleMulticastDelegate OnInvitation;
    struct FTravelProblem {
        FText Reason;
        bool bReturnToJoin = false;
    };
    DECLARE_MULTICAST_DELEGATE_OneParam(FJourneyError, const FTravelProblem &);
    FJourneyError OnJourneyError;
    FTravelProblem TakeJourneyError();
    bool IsReturningToJoin() const { return JourneyError.bReturnToJoin; }

    // An accepted invite opens a reviewable destination. Travel requires a saved exit first.
    virtual bool CanJoinRequestedSession() const override { return false; }
    virtual void ResetGameAndJoinRequestedSession() override;

    /** Asks the player whether to quit and says what is saved. The game closes once everything is saved. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Session")
    void AskToQuit();

    /** Leave through the same checkpoint as quitting, then return to the local title screen. */
    void AskToReturnToTitle();

    /** A closing host has already decided the outcome of the save. */
    void ReturnFromVisit();

    /**
     * Saves this world and everyone in it, then quits. The player can stay while it saves, and decides what to do if
     * the save fails.
     */
    void SaveAndQuit();

    /** False keeps the window open. Closing it is a wish to quit, so the world is saved first. */
    bool HandleWindowClose();

protected:
    virtual void Init() override;
    virtual void OnStart() override;
    virtual void Shutdown() override;

    virtual void QuitToDesktop();

    /** The prompt already open for leaving, or a new one. Null when there is no screen to show it on. */
    virtual UMythicConfirmPromptWidget *OpenLeavePrompt();

private:
    void OnWorldBeginTearDown(UWorld *World);

    FText DescribeQuitting() const;
    enum class ELeaveDestination : uint8 { Title, Desktop };
    void AskToLeave(ELeaveDestination Destination);
    void SaveAndLeave(ELeaveDestination Destination);
    void FinishLeaving(EMythicWorldLeave Outcome, ELeaveDestination Destination);
    TWeakObjectPtr<UMythicConfirmPromptWidget> LeavePrompt;
    void ReportJourneyError(UWorld *World, const FTravelProblem &Problem);
    FTravelProblem JourneyError;
    bool bSaveFailed = false;
};
