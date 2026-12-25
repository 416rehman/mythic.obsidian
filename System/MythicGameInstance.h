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
    UMythicGameInstance(const FObjectInitializer &ObjectInitializer = FObjectInitializer::Get());
    virtual bool CanJoinRequestedSession() const override;

    UFUNCTION(BlueprintCallable, Category = "Mythic Game Instance")
    void LoadLevel(FName LevelName, TSoftClassPtr<UUserWidget> LoadingScreenWidgetClass);

    /** Asks the player whether to quit and says what is saved. The game closes once everything is saved. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Session")
    void AskToQuit();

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

    // Widget to display while loading a level
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mythic Game Instance")
    UUserWidget *LoadingScreenWidget;

    UPROPERTY()
    FName MapName = "";

    void OnLevelLoaded(UWorld *World, const ULevelStreaming *LevelStreaming, ULevel *Level, ELevelStreamingState OldState, ELevelStreamingState NewState);

private:
    void OnWorldBeginTearDown(UWorld *World);
    void OnLoadingScreenClassLoaded(TSubclassOf<UUserWidget> LoadedClass);

    FText DescribeQuitting() const;
    void FinishLeaving(EMythicWorldLeave Outcome);
    TWeakObjectPtr<UMythicConfirmPromptWidget> LeavePrompt;
    bool bSaveFailed = false;
};
