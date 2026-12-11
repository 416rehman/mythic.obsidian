

#include "MythicGamePlayerSubsystem.h"

#include "Mythic.h"
#include "Streaming/LevelStreamingDelegates.h"

bool UMythicGamePlayerSubsystem::ShouldCreateSubsystem(UObject *Outer) const {
    UWorld *World = Outer->GetWorld();
    if (World->WorldType != EWorldType::None && World->GetNetMode() < NM_Client) {
        UE_LOG(Myth, Log, TEXT("GameDirector created on server"));
        return true;
    }

    UE_LOG(Myth, Warning, TEXT("GameDirector will not be created on client"));
    return false;
}

void UMythicGamePlayerSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);

    FLevelStreamingDelegates::OnLevelBeginMakingInvisible.AddUObject(this, &UMythicGamePlayerSubsystem::OnLevelBeginMakingInvisible);
    FLevelStreamingDelegates::OnLevelBeginMakingVisible.AddUObject(this, &UMythicGamePlayerSubsystem::OnLevelBeginMakingVisible);
    FLevelStreamingDelegates::OnLevelStreamingStateChanged.AddUObject(this, &UMythicGamePlayerSubsystem::OnLevelStreamingStateChanged);
}

void UMythicGamePlayerSubsystem::Deinitialize() {
    FLevelStreamingDelegates::OnLevelBeginMakingInvisible.RemoveAll(this);
    FLevelStreamingDelegates::OnLevelBeginMakingVisible.RemoveAll(this);
    FLevelStreamingDelegates::OnLevelStreamingStateChanged.RemoveAll(this);

    Super::Deinitialize();
}

void UMythicGamePlayerSubsystem::OnLevelBeginMakingVisible(UWorld *World, const ULevelStreaming *LevelStreaming, ULevel *Level) {
    if (World == GetWorld()) {
        UE_LOG(Myth, Verbose, TEXT("Showing level %s (%d actors)"), *Level->GetName(), Level->Actors.Num());
    }
}

void UMythicGamePlayerSubsystem::OnLevelBeginMakingInvisible(UWorld *World, const ULevelStreaming *LevelStreaming, ULevel *Level) {
    if (World == GetWorld()) {
        UE_LOG(Myth, Verbose, TEXT("Hiding level %s (%d actors)"), *Level->GetName(), Level->Actors.Num());
    }
}

void UMythicGamePlayerSubsystem::OnLevelStreamingStateChanged(UWorld *World, const ULevelStreaming *LevelStreaming, ULevel *Level,
                                                              ELevelStreamingState LevelStreamingState, ELevelStreamingState LevelStreamingState1) {
    if (World == GetWorld()) {
        UE_LOG(Myth, Verbose, TEXT("Level %s streaming state %d -> %d"), *GetNameSafe(LevelStreaming),
               static_cast<uint8>(LevelStreamingState), static_cast<uint8>(LevelStreamingState1));
    }
}
