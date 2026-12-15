#include "Subsystem/SaveSystem/MythicWorldSaveSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameModes/MythicGameMode.h"
#include "Mythic.h"
#include "Streaming/LevelStreamingDelegates.h"
#include "Subsystem/SaveSystem/World/MythicSaveableActor.h"
#include "Subsystem/SaveSystem/World/SavedWorldActor.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

void UMythicWorldSaveSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    Collection.InitializeDependency<UMythicLivingWorldSubsystem>();
    UWorld *World = GetWorld();
    World->OnActorsInitialized.AddUObject(this, &ThisClass::Prepare);
    ActorSpawnedHandle = World->AddOnActorSpawnedHandler(
        FOnActorSpawned::FDelegate::CreateUObject(this, &ThisClass::HandleActorSpawned));
    ActorDestroyedHandle = World->AddOnActorDestroyedHandler(
        FOnActorDestroyed::FDelegate::CreateUObject(this, &ThisClass::HandleActorDestroyed));
    FLevelStreamingDelegates::OnLevelBeginMakingVisible.AddUObject(this, &ThisClass::BeginLevelVisibility);
    FWorldDelegates::LevelAddedToWorld.AddUObject(this, &ThisClass::HandleLevelAddedToWorld);
    LevelRemovedHandle = FWorldDelegates::LevelRemovedFromWorld.AddUObject(
        this, &ThisClass::HandleLevelRemovedFromWorld);
}

void UMythicWorldSaveSubsystem::PostInitialize() {
    Super::PostInitialize();
    RegisterLevelSaveableActors(GetWorld()->PersistentLevel);
}

void UMythicWorldSaveSubsystem::Prepare(const FActorsInitializedParams &Params) {
    UWorld *World = GetWorld();
    if (Params.World != World || !World->GetAuthGameMode() || Phase != EPhase::Preparing) return;

    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!Living || !Living->PrepareWorld()) {
        Finish(false);
        return;
    }
    FString Slot;
    if (World->GetAuthGameMode<AMythicGameMode>()) {
        if (UMythicSaveGameSubsystem::TryResolveAuthorityWorldSlot(*World, Slot)) {
            Phase = EPhase::Restoring;
            if (auto *Saves = UGameInstance::GetSubsystem<UMythicSaveGameSubsystem>(World->GetGameInstance())) {
                Saves->BeginAuthorityWorld(*World, Slot, FMythicWorldReady::CreateUObject(this, &ThisClass::Finish));
            } else {
                Finish(false);
            }
            return;
        }
        if (World->GetNetMode() == NM_DedicatedServer) {
#if UE_BUILD_SHIPPING
            UE_LOG(MythSaveLoad, Fatal, TEXT("Shipping dedicated server requires -MythicWorldSlot=<deployment-instance-id>; DebugWorld is forbidden."));
#else
            UE_LOG(MythSaveLoad, Warning, TEXT("Dedicated server has no -MythicWorldSlot. World persistence and autosave are disabled for this development run."));
#endif
        }
    }
    Finish(true);
}

void UMythicWorldSaveSubsystem::Finish(bool bSuccess) {
    UWorld *World = GetWorld();
    if (!IsWaiting() || World->bIsTearingDown) return;
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    Phase = bSuccess && Living && Living->StartPreparedWorld() ? EPhase::Ready : EPhase::Failed;
    if (!IsReady()) {
        UE_LOG(MythSaveLoad, Error, TEXT("World startup failed in %s. Players and simulation remain gated."), *GetNameSafe(World));
        if (auto *Saves = UGameInstance::GetSubsystem<UMythicSaveGameSubsystem>(World->GetGameInstance())) {
            Saves->EndAuthorityWorld(*World);
        }
    }
    if (auto *Mode = World->GetAuthGameMode<AMythicGameMode>()) {
        Mode->WorldRestoreFinished(IsReady());
    }
}

void UMythicWorldSaveSubsystem::OnWorldEndPlay(UWorld &InWorld) {
    Release();
    Super::OnWorldEndPlay(InWorld);
}

void UMythicWorldSaveSubsystem::PreDeinitialize() {
    Release();
    Super::PreDeinitialize();
}

void UMythicWorldSaveSubsystem::Release() {
    if (Phase == EPhase::Ended) return;
    Phase = EPhase::Ended;
    if (UWorld *World = GetWorld()) {
        World->OnActorsInitialized.RemoveAll(this);
        if (ActorSpawnedHandle.IsValid()) {
            World->RemoveOnActorSpawnedHandler(ActorSpawnedHandle);
            ActorSpawnedHandle.Reset();
        }
        if (ActorDestroyedHandle.IsValid()) {
            World->RemoveOnActorDestroyedHandler(ActorDestroyedHandle);
            ActorDestroyedHandle.Reset();
        }
        if (auto *Saves = UGameInstance::GetSubsystem<UMythicSaveGameSubsystem>(World->GetGameInstance())) {
            Saves->EndAuthorityWorld(*World);
        }
    }
    FLevelStreamingDelegates::OnLevelBeginMakingVisible.RemoveAll(this);
    FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
    if (LevelRemovedHandle.IsValid()) {
        FWorldDelegates::LevelRemovedFromWorld.Remove(LevelRemovedHandle);
        LevelRemovedHandle.Reset();
    }
    LiveSaveableActors.Reset();
    DeferredPlacedActorRestores.Reset();
}

void UMythicWorldSaveSubsystem::BeginLevelVisibility(UWorld *World, const ULevelStreaming *, ULevel *Level) {
    if (World == GetWorld()) RegisterLevelSaveableActors(Level);
}

void UMythicWorldSaveSubsystem::RegisterLevelSaveableActors(ULevel *Level) {
    if (!Level) return;
    for (AActor *Actor : Level->Actors) HandleActorSpawned(Actor);
}

void UMythicWorldSaveSubsystem::UnregisterLevelSaveableActors(ULevel *Level) {
    if (!Level) return;
    for (AActor *Actor : Level->Actors) {
        if (Actor) {
            LiveSaveableActors.Remove(TWeakObjectPtr<AActor>(Actor));
        }
    }
}

void UMythicWorldSaveSubsystem::HandleActorSpawned(AActor *Actor) {
    if (!IsValid(Actor) || Actor->IsActorBeingDestroyed()) return;
    if (auto *Saveable = Cast<IMythicSaveableActor>(Actor)) {
        // Cooked actors lose their level instance GUID in AActor::PostRegisterAllComponents.
        if (Actor->HasAnyFlags(RF_WasLoaded)) Saveable->GetSaveableActorId();
        LiveSaveableActors.Add(Actor);
    }
}

void UMythicWorldSaveSubsystem::HandleActorDestroyed(AActor *Actor) {
    if (Actor) {
        LiveSaveableActors.Remove(TWeakObjectPtr<AActor>(Actor));
    }
}

void UMythicWorldSaveSubsystem::HandleLevelAddedToWorld(ULevel *Level, UWorld *World) {
    if (!Level || World != GetWorld()) {
        return;
    }
    if (!DeferredPlacedActorRestores.IsEmpty()) {
        FSerializedWorldActorHelper::RestoreDeferredPlacedActors(Level, DeferredPlacedActorRestores);
    }
}

void UMythicWorldSaveSubsystem::HandleLevelRemovedFromWorld(ULevel *Level, UWorld *World) {
    if (!Level || World != GetWorld()) {
        return;
    }
    UnregisterLevelSaveableActors(Level);
}

void UMythicWorldSaveSubsystem::CollectLiveSaveableActors(TArray<AActor *> &OutActors) {
    check(IsInGameThread());
    OutActors.Reset();
    OutActors.Reserve(LiveSaveableActors.Num());
    for (auto It = LiveSaveableActors.CreateIterator(); It; ++It) {
        AActor *Actor = It->Get();
        if (!IsValid(Actor) || Actor->IsActorBeingDestroyed()) {
            It.RemoveCurrent();
            continue;
        }
        // Wait for streamed state to be restored before taking a new snapshot.
        if (Actor->GetLevel()->bIsVisible) OutActors.Add(Actor);
    }
}
