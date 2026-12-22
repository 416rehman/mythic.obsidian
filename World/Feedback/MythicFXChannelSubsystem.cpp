
#include "GAS/Feedback/MythicFXChannelSubsystem.h"

#include "Mythic/Mythic.h"
#include "Camera/PlayerCameraManager.h"
#include "Camera/CameraShakeBase.h"
#include "Engine/GameInstance.h"
#include "GameFramework/ForceFeedbackEffect.h"
#include "GameFramework/Pawn.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Player/MythicPlayerController.h"
#include "Sound/SoundBase.h"
#include "Settings/MythicReplicationSettings.h"

#include "NiagaraDataChannel.h"
#include "NiagaraDataChannelAsset.h"
#include "NiagaraDataChannelAccessor.h"
#include "NiagaraDataChannelPublic.h"
#include "NiagaraDataChannelFunctionLibrary.h"

#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Replication/MythicMassViewers.h"

namespace {
    const FName NDC_Position(TEXT("Position"));
    const FName NDC_Direction(TEXT("Direction"));
    const FName NDC_Color(TEXT("Color"));
    const FName NDC_Scale(TEXT("Scale"));
    const FName NDC_Kind(TEXT("Kind"));
}

UMythicFXChannelSubsystem *UMythicFXChannelSubsystem::Get(const UObject *WorldContextObject) {
    if (!WorldContextObject) {
        return nullptr;
    }
    const UWorld *World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
    return World ? World->GetSubsystem<UMythicFXChannelSubsystem>() : nullptr;
}

void UMythicFXChannelSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);

    if (const UMythicReplicationSettings *Settings = GetDefault<UMythicReplicationSettings>()) {
        CullDistance = Settings->WorldFXCullDistance;
        MaxEventsPerFrame = Settings->WorldFXMaxEventsPerFrame;
    }
}

void UMythicFXChannelSubsystem::Deinitialize() {
    Pending.Reset();
    bFlushScheduled = false;
    Super::Deinitialize();
}

void UMythicFXChannelSubsystem::SendBurst(UWorld &World, FGameplayTag Cue, const FVector &Position,
        const FMythicEntityId &Target, const FMythicEntityId &Source) {
    if (!Cue.IsValid() || World.IsNetMode(NM_Client)) return;
    const auto *Game = World.GetGameInstance();
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    const auto *Burst = Registry ? Registry->FindBurst(Cue) : nullptr;
    if (!Burst) return;
    const auto Distance = Burst->ViewDistance > 0.f ? Burst->ViewDistance : UMythicReplicationSettings::Get().WorldFXCullDistance;
    const double RangeSq = FMath::Square(FMath::Max(Distance, Burst->OuterRadius));
    for (const auto &Viewer : FMythicMassViewers::Read(World).All()) {
        if (Viewer.bLoading) continue;
        const bool bTarget = Target.IsValid() && Viewer.Character == Target;
        const bool bSource = Source.IsValid() && Viewer.Character == Source;
        const bool bVibrate = bSource && Burst->bRumbleFromSource && !Burst->Rumble.IsNull();
        if (!bTarget && !bVibrate && Distance > 0.f && FVector::DistSquared(Viewer.Eye, Position) > RangeSq) continue;
        if (auto *PC = Cast<AMythicPlayerController>(Viewer.Controller.Get())) {
            PC->QueueWorldCue({Cue, Position, bTarget, bSource});
        }
    }
}

void UMythicFXChannelSubsystem::PlayBursts(APlayerController &Viewer, TConstArrayView<FMythicWorldCue> Cues) {
    if (!Viewer.IsLocalController()) return;
    const auto *Game = Viewer.GetGameInstance();
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    if (!Registry) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_StatusBursts);
    auto *World = Viewer.GetWorld();
    for (const auto &Cue : Cues) {
        const auto *Burst = Registry->FindBurst(Cue.Tag);
        if (!Burst) continue;
        if (auto *System = Burst->Particles.Get()) {
            UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, System, Cue.Location, FRotator::ZeroRotator,
                FVector::OneVector, true, true, ENCPoolMethod::AutoRelease);
        }
        if (auto *Sound = Burst->Sound.Get()) UGameplayStatics::PlaySoundAtLocation(World, Sound, Cue.Location);
        if (Burst->bRumbleFromSource ? Cue.bSource : Cue.bTarget) {
            if (auto *Rumble = Burst->Rumble.Get()) Viewer.ClientPlayForceFeedback(Rumble);
        }
        auto *Shake = Burst->Shake.Get();
        if (!Shake || !Viewer.PlayerCameraManager || Burst->ShakeScale <= 0.f) continue;
        float Scale = Cue.bTarget ? Burst->ShakeScale : 0.f;
        if (Burst->OuterRadius > 0.f) {
            const APawn *Pawn = Viewer.GetPawn();
            if (!Pawn) continue;
            const float Distance = FVector::Distance(Pawn->GetActorLocation(), Cue.Location);
            if (Distance >= Burst->OuterRadius) continue;
            const float Blend = Distance <= Burst->InnerRadius ? 1.f
                : (Burst->OuterRadius - Distance) / (Burst->OuterRadius - Burst->InnerRadius);
            Scale = Burst->ShakeScale * FMath::Pow(Blend, Burst->Falloff);
        }
        if (Scale > 0.f) Viewer.PlayerCameraManager->StartCameraShake(Shake, Scale);
    }
}

void UMythicFXChannelSubsystem::ResolveChannel() {
    if (bChannelResolved) {
        return;
    }
    bChannelResolved = true;

    const UMythicReplicationSettings *Settings = GetDefault<UMythicReplicationSettings>();
    if (!Settings || Settings->WorldFXDataChannel.IsNull()) {
        return;
    }
    Channel = Settings->WorldFXDataChannel.LoadSynchronous();
    if (!Channel) {
        UE_LOG(Myth, Warning, TEXT("MythicFXChannel: WorldFXDataChannel is set but failed to load; batched FX stays off."));
    }
}

bool UMythicFXChannelSubsystem::IsWorthShowing(const FVector &Location) const {
    if (CullDistance <= 0.0f) {
        return true;
    }
    const UWorld *World = GetWorld();
    return World && FMythicMassViewers::Read(*World).LocalEyeDistanceSquared(Location) <= FMath::Square(CullDistance);
}

bool UMythicFXChannelSubsystem::PushFX(EMythicFXKind Kind, const FVector &Location, const FVector &Direction,
                                       float Scale, const FLinearColor &Color) {
    ResolveChannel();
    if (!Channel) {
        return false;
    }
    if (!IsWorthShowing(Location)) {
        return false;
    }
    if (Pending.Num() >= MaxEventsPerFrame) {
        return false;
    }

    FMythicFXEvent &Event = Pending.AddDefaulted_GetRef();
    Event.Location = Location;
    Event.Direction = Direction.IsNearlyZero() ? FVector::UpVector : Direction.GetSafeNormal();
    Event.Color = Color;
    Event.Scale = Scale;
    Event.Kind = static_cast<int32>(Kind);

    if (!bFlushScheduled) {
        if (UWorld *World = GetWorld()) {
            bFlushScheduled = true;
            TWeakObjectPtr<UMythicFXChannelSubsystem> WeakThis(this);
            World->GetTimerManager().SetTimerForNextTick([WeakThis]() {
                if (UMythicFXChannelSubsystem *Self = WeakThis.Get()) {
                    Self->Flush();
                }
            });
        }
    }
    return true;
}

void UMythicFXChannelSubsystem::Flush() {
    bFlushScheduled = false;

    const int32 Count = Pending.Num();
    if (Count == 0 || !Channel) {
        Pending.Reset();
        return;
    }

    FNiagaraDataChannelSearchParameters SearchParams;
    UNiagaraDataChannelWriter *Writer = UNiagaraDataChannelLibrary::WriteToNiagaraDataChannel(
        this, Channel, SearchParams, Count,
 false, true, true,
        TEXT("MythicFX"));

    if (!Writer) {
        Pending.Reset();
        return;
    }

    for (int32 Index = 0; Index < Count; ++Index) {
        const FMythicFXEvent &Event = Pending[Index];
        Writer->WritePosition(NDC_Position, Index, Event.Location);
        Writer->WriteVector(NDC_Direction, Index, Event.Direction);
        Writer->WriteLinearColor(NDC_Color, Index, Event.Color);
        Writer->WriteFloat(NDC_Scale, Index, Event.Scale);
        Writer->WriteInt(NDC_Kind, Index, Event.Kind);
    }

    Pending.Reset();
}
