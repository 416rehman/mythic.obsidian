#include "Subsystem/SaveSystem/MythicWorldSaveSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameModes/MythicGameMode.h"
#include "Mythic.h"
#include "Subsystem/SaveSystem/World/SavedWorldActor.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

void UMythicWorldSaveSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    Collection.InitializeDependency<UMythicLivingWorldSubsystem>();
    GetWorld()->OnActorsInitialized.AddUObject(this, &ThisClass::Prepare);
    FWorldDelegates::LevelAddedToWorld.AddUObject(this, &ThisClass::HandleLevelAddedToWorld);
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
    GetWorld()->OnActorsInitialized.RemoveAll(this);
    FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
    if (auto *Saves = UGameInstance::GetSubsystem<UMythicSaveGameSubsystem>(GetWorld()->GetGameInstance())) {
        Saves->EndAuthorityWorld(*GetWorld());
    }
    DeferredPlacedActorRestores.Reset();
}

void UMythicWorldSaveSubsystem::HandleLevelAddedToWorld(ULevel *Level, UWorld *World) {
    if (DeferredPlacedActorRestores.IsEmpty() || !Level || World != GetWorld()) {
        return;
    }

    FSerializedWorldActorHelper::RestoreDeferredPlacedActors(Level, DeferredPlacedActorRestores);
}
