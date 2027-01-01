
#include "GAS/Feedback/MythicFXChannelSubsystem.h"

#include "Mythic/Mythic.h"
#include "GAS/Cues/MythicCue.h"
#include "Player/MythicPlayerController.h"
#include "Settings/MythicReplicationSettings.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "System/MythicAssetManager.h"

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

void UMythicFXChannelSubsystem::OnWorldBeginPlay(UWorld &InWorld) {
    Super::OnWorldBeginPlay(InWorld);
    // Warm the shared library before the first actors begin play, including after a guest travels.
    // The title has its own effects and never needs the combat library.
    if (UMythicAuthorityWorldSubsystem::IsPlayMap(InWorld)) UMythicAssetManager::Get().LoadCues();
}

void UMythicFXChannelSubsystem::Deinitialize() {
    Pending.Reset();
    bFlushScheduled = false;
    Super::Deinitialize();
}

void UMythicFXChannelSubsystem::SendBurst(UWorld &World, FGameplayTag Cue, const FVector &Position,
        const FMythicEntityId &Target, const FMythicEntityId &Source) {
    if (!Cue.IsValid() || World.IsNetMode(NM_Client)) return;
    const auto *Definition = UMythicAssetManager::Get().FindCue(Cue);
    if (!Definition) return;
    const auto Distance = Definition->ViewDistance > 0.f ? Definition->ViewDistance : UMythicReplicationSettings::Get().WorldFXCullDistance;
    const double RangeSq = FMath::Square(FMath::Max(Distance, Definition->OuterRadius));
    for (const auto &Viewer : FMythicMassViewers::Read(World).All()) {
        if (Viewer.bLoading) continue;
        const bool bTarget = Target.IsValid() && Viewer.Character == Target;
        const bool bSource = Source.IsValid() && Viewer.Character == Source;
        const bool bFelt = bTarget || (bSource && ((Definition->bRumbleSource && !Definition->Rumble.IsNull())
            || (Definition->bShakeSource && !Definition->Shake.IsNull())));
        if (!bFelt && Distance > 0.f && FVector::DistSquared(Viewer.Eye, Position) > RangeSq) continue;
        if (auto *PC = Cast<AMythicPlayerController>(Viewer.Controller.Get())) {
            PC->QueueWorldCue({Cue, Position, bTarget, bSource});
        }
    }
}

void UMythicFXChannelSubsystem::PlayBursts(APlayerController &Viewer, TConstArrayView<FMythicWorldCue> Cues) {
    if (!Viewer.IsLocalController()) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_StatusBursts);
    for (const auto &Cue : Cues) {
        const auto *Definition = UMythicAssetManager::Get().FindCue(Cue.Tag);
        if (!Definition) continue;
        UMythicCueDefinition::FScene Scene;
        Scene.Location = Cue.Location;
        Scene.bTarget = Cue.bTarget;
        Scene.bSource = Cue.bSource;
        Definition->Play(Viewer, Scene);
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
