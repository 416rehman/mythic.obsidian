#include "Mass/MythicMassWildlife.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "Replication/MythicNpcReplication.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicPopulationSettings.h"

#include "AI/Creatures/MythicCreatureCharacter.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicMassHumanoidPlayback.h"
#include "Mass/MythicMassVisualHandoff.h"
#include "Mass/MythicMassGroundPose.h"
#include "Mass/MythicMassSignals.h"
#include "Mass/MythicNpcTemplates.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "Subsystems/SubsystemCollection.h"
#include "MassCommandBuffer.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"
#include "MassRepresentationAnimationProcessor.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationSubsystem.h"
#include "MassSimulationSubsystem.h"
#include "MassUpdateSkinnedMeshProcessor.h"
#include "MassVisualizationComponent.h"
#include "Misc/MemStack.h"
#include "Net/UnrealNetwork.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalRenderPublic.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"
#include "TimerManager.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "WorldPartition/WorldPartitionSubsystem.h"
#include "WorldPartition/WorldPartitionStreamingSource.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

TRACE_DECLARE_INT_COUNTER(MythicMassWildlifeRequests, TEXT("Mythic/MassWildlife/PlaybackRequests"));
TRACE_DECLARE_INT_COUNTER(MythicMassWildlifeResolves, TEXT("Mythic/MassWildlife/ResolvedDescriptors"));
TRACE_DECLARE_INT_COUNTER(MythicMassResting, TEXT("Mythic/MassWildlife/RetainedGroundPositions"));
TRACE_DECLARE_INT_COUNTER(MythicMassViewRows, TEXT("Mythic/MassWildlife/OwnerOnlyRows"));
TRACE_DECLARE_INT_COUNTER(MythicMassDrawn, TEXT("Mythic/MassWildlife/SubmittedInstances"));
TRACE_DECLARE_INT_COUNTER(MythicMassReplaced, TEXT("Mythic/MassWildlife/ReplacedSkeletalMeshes"));

namespace {

void SelectWildlifeCandidates(int32 Count, int32 Limit, int32& Overflow, TFunctionRef<bool(int32)> IsVisible,
    TFunctionRef<bool(int32)> Admit) {
    const int32 Prefix = FMath::Min(Limit, Count);
    const int32 Tail = Count - Prefix;
    const int32 Window = FMath::Min(Tail, FMath::Clamp(Limit, 8, 32));
    const int32 Start = Tail ? Overflow % Tail : 0;
    Overflow = Tail ? (Start + Window) % Tail : 0;
    int32 Admitted = 0;
    for (int32 Index = 0; Index < Count && Admitted < Limit; ++Index) {
        const int32 Offset = Index - Prefix;
        // Keep visible instances eligible while a bounded window searches past unavailable nearer species.
        if (Offset < 0 || (Offset + Tail - Start) % Tail < Window || IsVisible(Index)) {
            Admitted += Admit(Index) ? 1 : 0;
        }
    }
}

UMythicLivingWorldSubsystem* GetLivingWorld(UWorld& World) {
    return World.GetSubsystem<UMythicLivingWorldSubsystem>();
}

bool CanDrawBody(const AMythicCreatureCharacter& Body, const FMythicEntityPresentationInstance& Instance) {
    const UMythicEntityPresentationComponent* Presentation = Body.GetEntityPresentationComponent_Implementation();
    const float StrikeTime = Body.GetStrikePresentationTime();
    const auto* Life = Body.LifeComponent;
    return Presentation && Presentation->GetPublicIdentitySnapshot().Instance == Instance
        && Presentation->GetPublicIdentitySnapshot().IsActive() && Life && !Life->IsDead()
        && !Body.IsHidden() && !Body.GetMesh()->IsSimulatingPhysics()
        && (StrikeTime < 0.f || StrikeTime >= Body.GetStrikeLength())
        && (!Body.GetMesh()->GetAnimInstance() || !Body.GetMesh()->GetAnimInstance()->IsAnyMontagePlaying());
}

bool IsLoadedAt(UWorld& World, const FVector& Location) {
    if (auto* Partition = World.GetSubsystem<UWorldPartitionSubsystem>(); Partition && World.GetWorldPartition()) {
        FWorldPartitionStreamingQuerySource Source(Location);
        Source.bUseGridLoadingRange = false;
        Source.Radius = 100.f;
        return Partition->IsStreamingCompleted(EWorldPartitionRuntimeCellState::Activated, {Source}, false);
    }
    return true;
}

void SetWeight(UAnimSequenceTransformProviderDataInstance& Player, int32 Track, int32 Layer, float Weight) {
    if (!FMath::IsNearlyEqual(Player.GetLayerWeight(Track, Layer), Weight, .001f)) Player.SetLayerWeight(Track, Layer, Weight);
}

bool ConfigureGait(const UAnimSequenceTransformProviderData& Provider, FMythicMassAnimalVisual& Visual) {
    if (Provider.GetNumLayers() < 3 || Provider.GetBlendSpaces().IsEmpty()) return false;
    const auto* Space = Provider.GetBlendSpaces()[0].BlendSpace.Get();
    if (!Space) return false;
    for (const FBlendSample& Sample : Space->GetBlendSamples()) {
        if (Sample.Animation == Provider.GetSequences()[2].Sequence.Get()) {
            Visual.WalkInput = Sample.SampleValue.X;
            Visual.WalkLength = Provider.GetSequencePlayLength(2) / FMath::Max(Sample.RateScale, UE_SMALL_NUMBER);
        } else if (Sample.Animation == Provider.GetSequences()[3].Sequence.Get()) {
            Visual.RunInput = Sample.SampleValue.X;
            Visual.RunLength = Provider.GetSequencePlayLength(3) / FMath::Max(Sample.RateScale, UE_SMALL_NUMBER);
        }
    }
    return Visual.RunInput > Visual.WalkInput && Visual.WalkLength > 0.f && Visual.RunLength > 0.f;
}
}

void FMythicMassAnimal::PostReplicatedChange(const FFastArraySerializer& Array) {
    if (auto* Presentation = static_cast<const FMythicMassAnimalArray&>(Array).Presentation.Get()) {
        const uint32 LatestSequence = RowEvents.LatestSequence();
        if (LatestSequence > ForwardedRowEventSequence) {
            Presentation->QueueReplicatedRowEvents(*this);
            ForwardedRowEventSequence = LatestSequence;
        }
    }
}

UMythicMassWildlifeView::UMythicMassWildlifeView() {
    SetIsReplicatedByDefault(true);
}

void UMythicMassWildlifeView::OnRegister() {
    Super::OnRegister();
    auto* PC = GetOwner<APlayerController>();
    auto* Registry = UWorld::GetSubsystem<UMythicMassWildlifeSubsystem>(GetWorld());
    Animals.Presentation = Registry;
    if (PC && Registry) Registry->Views.Add(PC, this);
}

void UMythicMassWildlifeView::OnUnregister() {
    auto* PC = GetOwner<APlayerController>();
    auto* Registry = UWorld::GetSubsystem<UMythicMassWildlifeSubsystem>(GetWorld());
    if (PC && Registry && Registry->Views.FindRef(PC).HasSameIndexAndSerialNumber(this)) Registry->Views.Remove(PC);
    Super::OnUnregister();
}

void UMythicMassWildlifeView::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UMythicMassWildlifeView, Animals, COND_OwnerOnly);
}

void UMythicMassWildlifeView::SetVisible(TConstArrayView<const FMythicMassAnimal*> Selected) {
    Desired.Reset();
    for (const FMythicMassAnimal* Animal : Selected) {
        Desired.Add(Animal->Instance, Animal);
    }
    const int32 Removed = Animals.Items.RemoveAllSwap([&](FMythicMassAnimal& Animal) {
        const FMythicMassAnimal* Source = nullptr;
        if (!Desired.RemoveAndCopyValue(Animal.Instance, Source) || !Source) return true;
        if (Animal.bEngaged != Source->bEngaged || Animal.RowEvents != Source->RowEvents) {
            Animal.bEngaged = Source->bEngaged;
            Animal.RowEvents = Source->RowEvents;
            Animals.MarkItemDirty(Animal);
        }
        return false;
    }, EAllowShrinking::No);
    if (Removed) {
        Animals.MarkArrayDirty();
    }
    for (const FMythicMassAnimal* Animal : Selected) {
        if (Desired.Contains(Animal->Instance)) {
            Animals.MarkItemDirty(Animals.Items.Add_GetRef(*Animal));
        }
    }
}

bool UMythicMassWildlifeView::HasVisibleRow(const FMythicEntityPresentationInstance& Instance) const {
    return Animals.Items.ContainsByPredicate([&](const FMythicMassAnimal& Animal) { return Animal.Instance == Instance; });
}

void UMythicMassWildlifeView::PushRowEvent(
    const FMythicEntityPresentationInstance& Instance, const FMythicMassRowEvent& Event, int32 MaxEvents) {
    FMythicMassAnimal* Found = Animals.Items.FindByPredicate(
        [&](const FMythicMassAnimal& Animal) { return Animal.Instance == Instance; });
    if (!Found) {
        return;
    }
    if (Found->RowEvents.Push(Event, MaxEvents)) {
        Animals.MarkItemDirty(*Found);
        if (AActor* Owner = GetOwner()) {
            Owner->ForceNetUpdate();
        }
    }
}

void UMythicMassWildlifeView::RemoveVisible(const FMythicEntityPresentationInstance& Instance) {
    if (Animals.Items.RemoveAllSwap([&](const FMythicMassAnimal& Animal) { return Animal.Instance == Instance; }, EAllowShrinking::No)) {
        Animals.MarkArrayDirty();
        GetOwner()->ForceNetUpdate();
    }
}

bool UMythicMassWildlifeSubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const {
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

double UMythicMassWildlifeSubsystem::CurrentServerTime() const {
    const UWorld* World = GetWorld();
    const AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    return GameState ? GameState->GetServerWorldTimeSeconds() : (World ? World->GetTimeSeconds() : 0.);
}

bool UMythicMassWildlifeSubsystem::PushSampleEvent(const FMythicEntityPresentationInstance& Instance,
    FMythicMassRowEventChannel& Channel, EMythicMassRowEventKind Kind, uint8 Variant, float DurationSeconds) {
    if (!Instance.IsValid() || Kind <= EMythicMassRowEventKind::None || Kind >= EMythicMassRowEventKind::Count) {
        return false;
    }
    const FMythicMassRowEventTuning& Tuning = UMythicPopulationSettings::Get().SpeciesRowEvents;
    const FMythicMassRowEvent Event{
        NextRowEventSequence++,
        static_cast<float>(CurrentServerTime()),
        FMath::Max(0.f, DurationSeconds),
        Kind,
        Variant};
    if (!Channel.Push(Event, Tuning.MaxEventsPerRow)) {
        return false;
    }
    for (const auto& Pair : Views) {
        if (auto* View = Pair.Value.Get()) {
            View->PushRowEvent(Instance, Event, Tuning.MaxEventsPerRow);
        }
    }
    return true;
}

bool UMythicMassWildlifeSubsystem::RecordRowEvent(
    FMassEntityHandle Entity, EMythicMassRowEventKind Kind, uint8 Variant, float DurationSeconds) {
    const UWorld* World = GetWorld();
    if (!World || World->bIsTearingDown || World->GetNetMode() == NM_Client || !Entity.IsSet()) {
        return false;
    }
    if (Kind != EMythicMassRowEventKind::Death) {
        const auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
        if (Mass && Mass->GetEntityManager().IsEntityValid(Entity)
            && Mass->GetEntityManager().DoesEntityHaveElement<FMythicDeadTag>(Entity)) {
            return false;
        }
    }
    if (FRestingAnimal* Entry = Resting.Find(Entity)) {
        return PushSampleEvent(Entry->Sample.Instance, Entry->Sample.RowEvents, Kind, Variant, DurationSeconds);
    }
    return false;
}

bool UMythicMassWildlifeSubsystem::RecordRowEventByInstance(
    const FMythicEntityPresentationInstance& Instance, EMythicMassRowEventKind Kind, uint8 Variant, float DurationSeconds) {
    const UWorld* World = GetWorld();
    if (!World || World->bIsTearingDown || World->GetNetMode() == NM_Client || !Instance.IsValid()) {
        return false;
    }
    for (auto& Pair : Resting) {
        if (Pair.Value.Sample.Instance == Instance) {
            return PushSampleEvent(Instance, Pair.Value.Sample.RowEvents, Kind, Variant, DurationSeconds);
        }
    }
    const FMythicMassRowEventTuning& Tuning = UMythicPopulationSettings::Get().SpeciesRowEvents;
    const FMythicMassRowEvent Event{
        NextRowEventSequence++,
        static_cast<float>(CurrentServerTime()),
        FMath::Max(0.f, DurationSeconds),
        Kind,
        Variant};
    bool bPushed = false;
    for (const auto& Pair : Views) {
        if (auto* View = Pair.Value.Get(); View && View->HasVisibleRow(Instance)) {
            View->PushRowEvent(Instance, Event, Tuning.MaxEventsPerRow);
            bPushed = true;
        }
    }
    return bPushed;
}

void UMythicMassWildlifeSubsystem::QueueReplicatedRowEvents(const FMythicMassAnimal& Sample) {
    if (!Visible.Contains(Sample.Instance) || Sample.RowEvents.Events.IsEmpty()) {
        return;
    }
    const int32 MaxEvents = UMythicPopulationSettings::Get().SpeciesRowEvents.MaxEventsPerRow;
    PendingRowEvents.FindOrAdd(Sample.Instance).MergeFrom(Sample.RowEvents, MaxEvents);
}

void UMythicMassWildlifeSubsystem::Initialize(FSubsystemCollectionBase& Collection) {
    Super::Initialize(Collection);
    if (auto* Signals = Collection.InitializeDependency<UMassSignalSubsystem>()) {
        Signals->GetSignalDelegateByName(MythicMass::Died()).AddWeakLambda(this, [this](FName, TConstArrayView<FMassEntityHandle> Entities) {
            const FMythicMassRowEventTuning& Tuning = UMythicPopulationSettings::Get().SpeciesRowEvents;
            const double Now = CurrentServerTime();
            const double WorldNow = GetWorld() ? GetWorld()->GetTimeSeconds() : Now;
            for (const auto Entity : Entities) {
                FRestingAnimal Removed;
                if (!Resting.RemoveAndCopyValue(Entity, Removed)) {
                    continue;
                }
                const FMythicEntityPresentationInstance Instance = Removed.Sample.Instance;
                bool bAnyVisible = false;
                if (Tuning.DeathLingerSeconds > 0.f && Instance.IsValid()) {
                    for (const auto& Pair : Views) {
                        if (auto* View = Pair.Value.Get(); View && View->HasVisibleRow(Instance)) {
                            bAnyVisible = true;
                            break;
                        }
                    }
                }
                if (bAnyVisible) {
                    FDyingRow& Dead = Dying.FindOrAdd(Entity);
                    Dead.Sample = MoveTemp(Removed.Sample);
                    Dead.ExpiresAt = WorldNow + Tuning.DeathLingerSeconds;
                    const FMythicMassRowEvent DeathEvent{
                        NextRowEventSequence++,
                        static_cast<float>(Now),
                        Tuning.Death.LengthSeconds,
                        EMythicMassRowEventKind::Death,
                        0};
                    Dead.Sample.RowEvents.Push(DeathEvent, Tuning.MaxEventsPerRow);
                    for (const auto& Pair : Views) {
                        if (auto* View = Pair.Value.Get()) {
                            View->PushRowEvent(Instance, DeathEvent, Tuning.MaxEventsPerRow);
                        }
                    }
                } else {
                    for (const auto& Pair : Views) {
                        if (auto* View = Pair.Value.Get()) {
                            View->RemoveVisible(Instance);
                        }
                    }
                }
            }
        });
    }
}

void UMythicMassWildlifeSubsystem::OnWorldBeginPlay(UWorld& InWorld) {
    Super::OnWorldBeginPlay(InWorld);
    if (InWorld.GetNetMode() != NM_DedicatedServer) {
        auto* Registry = InWorld.GetSubsystem<UMythicEntityPresentationRegistry>();
        Registry->OnPresentationRegistered.AddUObject(this, &ThisClass::OnRegistered);
        Registry->OnPresentationUnregistered.AddUObject(this, &ThisClass::OnUnregistered);
        TArray<UMythicEntityPresentationComponent*> Registered;
        Registry->GetRegisteredComponents(Registered);
        for (auto* Component : Registered) {
            OnRegistered(Component->GetPublicIdentitySnapshot().Instance, Component);
        }
        if (auto* Simulation = InWorld.GetSubsystem<UMassSimulationSubsystem>()) {
            Simulation->GetOnProcessingPhaseStarted(EMassProcessingPhase::PrePhysics).AddUObject(this, &ThisClass::RefreshLocal);
        }
        FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &ThisClass::FinishWithdrawals);
    }
    if (InWorld.GetNetMode() != NM_Client) {
        const float RefreshSeconds = UMythicPopulationSettings::Get().SpeciesPresentation.RefreshIntervalSeconds;
        InWorld.GetTimerManager().SetTimer(RefreshTimer, this, &ThisClass::RefreshAuthority, RefreshSeconds, true);
    }
}

void UMythicMassWildlifeSubsystem::OnWorldEndPlay(UWorld& InWorld) {
    if (auto* Signals = InWorld.GetSubsystem<UMassSignalSubsystem>()) {
        Signals->GetSignalDelegateByName(MythicMass::Died()).RemoveAll(this);
    }
    InWorld.GetTimerManager().ClearTimer(RefreshTimer);
    FWorldDelegates::OnWorldPostActorTick.RemoveAll(this);
    if (auto* Simulation = InWorld.GetSubsystem<UMassSimulationSubsystem>()) {
        Simulation->GetOnProcessingPhaseStarted(EMassProcessingPhase::PrePhysics).RemoveAll(this);
    }
    if (auto* Registry = InWorld.GetSubsystem<UMythicEntityPresentationRegistry>()) {
        Registry->OnPresentationRegistered.RemoveAll(this);
        Registry->OnPresentationUnregistered.RemoveAll(this);
    }
    if (auto* Mass = InWorld.GetSubsystem<UMassEntitySubsystem>(); Mass && !Visible.IsEmpty()) {
        FMassEntityManager& Manager = Mass->GetMutableEntityManager();
        for (const auto& Entry : Visible) {
            if (Manager.IsEntityValid(Entry.Value)) {
                WithdrawNative(Entry.Value, Manager.GetFragmentDataChecked<FMythicMassAnimalVisual>(Entry.Value));
                Manager.Defer().DestroyEntity(Entry.Value);
            }
        }
    }
    Visible.Reset();
    PendingWithdrawals.Reset();
    PendingRowEvents.Reset();
    Dying.Reset();
    Views.Reset();
    NextRowEventSequence = 1;
    Super::OnWorldEndPlay(InWorld);
}

void UMythicMassWildlifeSubsystem::Deinitialize() {
    Loads.Reset();
    Super::Deinitialize();
}

void UMythicMassWildlifeSubsystem::OnRegistered(const FMythicEntityPresentationInstance& Instance,
    UMythicEntityPresentationComponent* Component) {
    if (auto* Body = Cast<AMythicCreatureCharacter>(Component->GetOwner())) {
        Bodies.Add(Instance, Body);
        const auto* Entity = Visible.Find(Instance);
        auto* Mass = Entity ? GetWorld()->GetSubsystem<UMassEntitySubsystem>() : nullptr;
        if (Mass && Mass->GetEntityManager().IsEntityValid(*Entity) && Body->GetMesh()->GetSkinnedAsset()
            && Body->GetMesh()->IsVisible() && !Body->IsHidden()) {
            auto& Visual = Mass->GetMutableEntityManager().GetFragmentDataChecked<FMythicMassAnimalVisual>(*Entity);
            if (Visual.Body.Get() != Body) {
                WithdrawNative(*Entity, Visual);
                Visual.Body = Body;
                Visual.bEmbodied = true;
                Visual.LastTransform = Body->GetMesh()->GetComponentTransform();
            }
        }
    }
}

void UMythicMassWildlifeSubsystem::OnUnregistered(const FMythicEntityPresentationInstance& Instance,
    UMythicEntityPresentationComponent* Component) {
    const AActor* RemovedBody = Component ? Component->GetOwner() : nullptr;
    if (!RemovedBody || Bodies.FindRef(Instance).Get() == RemovedBody) Bodies.Remove(Instance);
    if (GetWorld()->bIsTearingDown) {
        return;
    }
    if (auto* Entity = Visible.Find(Instance)) {
        auto& Manager = GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
        if (Manager.IsEntityValid(*Entity)) {
            auto& Visual = Manager.GetFragmentDataChecked<FMythicMassAnimalVisual>(*Entity);
            if (!RemovedBody || Visual.Body.Get() == RemovedBody) {
                WithdrawNative(*Entity, Visual);
                Visual.Body.Reset();
            }
        }
    }
}

void UMythicMassWildlifeSubsystem::Remember(FMassEntityHandle Entity, AMythicCreatureCharacter& Body) {
    const auto& Settings = UMythicPopulationSettings::Get();
    const int32 Capacity = Settings.RetainedLimit();
    const auto* Presentation = Body.GetEntityPresentationComponent_Implementation();
    const UCharacterMovementComponent* Movement = Body.GetCharacterMovement();
    auto* Floor = Cast<UPrimitiveComponent>(Body.GetMovementBaseObject());
    UWorld& World = *GetWorld();
    const auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || !Mass->GetEntityManager().IsEntityValid(Entity) || !Presentation || !Body.LifeComponent || Body.LifeComponent->IsDead()
        || !Presentation->GetPublicIdentitySnapshot().IsActive() || !Floor || !Movement->IsMovingOnGround()
        || Floor->Mobility != EComponentMobility::Static || !MythicPedFactory::GetKinds().FindProvider(Body.GetSpeciesId())
        || Capacity <= 0 || World.bIsTearingDown) {
        return;
    }
    const auto* Identity = Mass->GetEntityManager().GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
    if (!Identity || Mass->GetEntityManager().DoesEntityHaveElement<FMythicDeadTag>(Entity)) {
        return;
    }
    if (!Resting.Contains(Entity) && Resting.Num() >= Capacity) {
        double OldestTime = TNumericLimits<double>::Max();
        FMassEntityHandle Oldest;
        for (const auto& Existing : Resting) {
            if (Existing.Value.ReleasedAt < OldestTime) {
                OldestTime = Existing.Value.ReleasedAt;
                Oldest = Existing.Key;
            }
        }
        Resting.Remove(Oldest);
    }
    auto& Entry = Resting.FindOrAdd(Entity);
    Entry.Cell = Identity->Cell;
    Entry.Floor = Floor;
    Entry.BodyTransform = Body.GetActorTransform();
    Entry.ReleasedAt = World.GetTimeSeconds();
    auto& Sample = Entry.Sample;
    const FTransform& Transform = Body.GetMesh()->GetComponentTransform();
    Sample.Instance = Presentation->GetPublicIdentitySnapshot().Instance;
    Sample.Location = Transform.GetLocation();
    Sample.Rotation = Transform.Rotator();
    Sample.Scale = FVector3f(Transform.GetScale3D());
    Sample.Species = Body.GetSpeciesId();
    Sample.Coat = Body.GetIndividualCoatIndex();
    Sample.Phase = Body.GetAnimationPhase();
    FMythicCreatureGroundPlayback Pose;
    if (const auto* Anim = Cast<UMythicCreatureAnimInstance>(Body.GetMesh()->GetAnimInstance());
        Anim && Body.GetIdleAnimation() && Anim->GetGroundPlayback(Pose)) {
        Sample.Phase = FMath::FloorToInt(MythicMassGroundPose::Phase(Pose.IdleTime, Body.GetIdleAnimation()->GetPlayLength()) * 256.f);
    }
}

void UMythicMassWildlifeSubsystem::Forget(FMassEntityHandle Entity) {
    FRestingAnimal Previous;
    if (Resting.RemoveAndCopyValue(Entity, Previous)) {
        for (const auto& Pair : Views) {
            if (auto* View = Pair.Value.Get()) View->RemoveVisible(Previous.Sample.Instance);
        }
    }
}

bool UMythicMassWildlifeSubsystem::GetRestingPlacement(FMassEntityHandle Entity, FMythicCellCoord Cell, FTransform& OutBody) const {
    const auto* Animal = Resting.Find(Entity);
    if (Animal && Animal->Cell == Cell && Animal->Floor.IsValid()) {
        OutBody = Animal->BodyTransform;
        return true;
    }
    return false;
}

void UMythicMassWildlifeSubsystem::RefreshLocal(float) {
    UWorld& World = *GetWorld();
    if (!PendingRowEvents.IsEmpty()) {
        if (auto* Mass = World.GetSubsystem<UMassEntitySubsystem>()) {
            auto& Manager = Mass->GetMutableEntityManager();
            if (!Manager.RequiresDeferredCommands()) {
                const int32 MaxEvents = UMythicPopulationSettings::Get().SpeciesRowEvents.MaxEventsPerRow;
                for (const auto& Pair : PendingRowEvents) {
                    const FMassEntityHandle Entity = Visible.FindRef(Pair.Key);
                    if (Manager.IsEntityValid(Entity)) {
                        auto& Visual = Manager.GetFragmentDataChecked<FMythicMassAnimalVisual>(Entity);
                        Visual.ReplicatedRowEvents.MergeFrom(Pair.Value, MaxEvents);
                    }
                }
                PendingRowEvents.Reset();
            }
        }
    }
    if (World.GetTimeSeconds() < NextLocalRefresh) return;
    NextLocalRefresh = World.GetTimeSeconds() + UMythicPopulationSettings::Get().SpeciesPresentation.RefreshIntervalSeconds;
    if (FApp::CanEverRender() && IsGPUSkinSceneExtensionEnabled() && World.GetFeatureLevel() >= ERHIFeatureLevel::SM6)
        RefreshPresentation();
}

void UMythicMassWildlifeSubsystem::RefreshAuthority() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassWildlife_Interest);
    UWorld& World = *GetWorld();
    const auto* Living = GetLivingWorld(World);
    const auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || !Living) {
        return;
    }
    const FMassEntityManager& Manager = Mass->GetEntityManager();
    const auto* Decisions = World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
    const float ServerNow = static_cast<float>(CurrentServerTime());
    const double WorldNow = World.GetTimeSeconds();
    const FMythicMassRowEventTuning& RowEventTuning = UMythicPopulationSettings::Get().SpeciesRowEvents;
    for (auto It = Resting.CreateIterator(); It; ++It) {
        const auto* Identity = Manager.IsEntityValid(It.Key()) ? Manager.GetFragmentDataPtr<FMythicIdentityFragment>(It.Key()) : nullptr;
        if (!Identity || !It.Value().Floor.IsValid() || Identity->Cell != It.Value().Cell
            || Living->FindEmbodiedActor(It.Key())) {
            It.RemoveCurrent();
        } else {
            It.Value().Sample.bEngaged = Decisions && Decisions->GetEngagements().Holds(Identity->GetEntityId());
            It.Value().Sample.RowEvents.PruneExpired(ServerNow, RowEventTuning.EventRetentionSeconds, RowEventTuning.DeathLingerSeconds);
        }
    }
    for (auto It = Dying.CreateIterator(); It; ++It) {
        if (WorldNow >= It.Value().ExpiresAt) {
            const FMythicEntityPresentationInstance ExpiredInstance = It.Value().Sample.Instance;
            It.RemoveCurrent();
            for (const auto& Pair : Views) {
                if (auto* View = Pair.Value.Get()) View->RemoveVisible(ExpiredInstance);
            }
        }
    }
    TRACE_COUNTER_SET(MythicMassResting, Resting.Num());
    int32 RowCount = 0;
    const auto Policy = UMythicPopulationSettings::Get().SpeciesView();
    for (const auto& Viewer : FMythicMassViewers::Read(World).All()) {
        auto* View = Views.FindRef(Viewer.Controller.Get()).Get();
        if (!View || (Resting.IsEmpty() && Dying.IsEmpty() && View->GetVisible().IsEmpty())) continue;
        if (Viewer.bTracksBody) {
            const FVector Location = Viewer.Location;
            for (const auto& Entry : Resting) {
                const double DistSq = FVector::DistSquared(Location, Entry.Value.Sample.Location);
                if (DistSq >= Policy.ExitSquared && DistSq <= Policy.MaxSquared) {
                    Ranked.Add({&Entry.Value.Sample, DistSq});
                }
            }
            for (const auto& Entry : Dying) {
                const double DistSq = FVector::DistSquared(Location, Entry.Value.Sample.Location);
                if (DistSq >= Policy.ExitSquared && DistSq <= Policy.MaxSquared) {
                    Ranked.Add({&Entry.Value.Sample, DistSq});
                }
            }
            Ranked.Sort([](const FSelection& A, const FSelection& B) {
                return A.Sample->bEngaged != B.Sample->bEngaged ? A.Sample->bEngaged : A.DistanceSquared < B.DistanceSquared;
            });
            const int32 Count = FMath::Min(Ranked.Num(), Policy.Limit);
            Selected.Reserve(Count);
            for (int32 Index = 0; Index < Count; ++Index) Selected.Add(Ranked[Index].Sample);
        }
        View->SetVisible(Selected);
        RowCount += Selected.Num();
        Selected.Reset();
        Ranked.Reset();
    }
    TRACE_COUNTER_SET(MythicMassViewRows, RowCount);
    Stats.Retained = Resting.Num();
    Stats.OwnerOnlyRows = RowCount;
}

void UMythicMassWildlifeSubsystem::FProviderLoad::Request(double Now, bool bLoaded, int32& Remaining,
    TFunctionRef<TSharedPtr<FStreamableHandle>()> Start) {
    if (Remaining <= 0 || Now < RetryAfter || (Handle && !Handle->WasCanceled() && (bLoaded || !Handle->HasLoadCompleted()))) {
        return;
    }
    --Remaining;
    RetryAfter = Now + UMythicPopulationSettings::Get().SpeciesPresentation.ProviderRetrySeconds;
    Handle = Start();
}

FSkinnedMeshInstanceVisualizationDescHandle UMythicMassWildlifeSubsystem::ResolveMesh(uint8 Species, uint8 Coat, int32& RemainingLoads) {
    const uint16 Key = (static_cast<uint16>(Species) << 8) | Coat;
    if (const auto* Existing = Meshes.Find(Key)) {
        return *Existing;
    }
    const auto& Kinds = MythicPedFactory::GetKinds();
    const auto* Soft = Kinds.FindProvider(Species);
    if (!Soft) {
        return {};
    }
    Loads.FindOrAdd(Species).Request(GetWorld()->GetTimeSeconds(), Soft->IsValid(), RemainingLoads, [&] {
        return UAssetManager::GetStreamableManager().RequestAsyncLoad(Soft->ToSoftObjectPath());
    });
    UAnimSequenceTransformProviderData* Provider = Soft->Get();
    if (!Provider || Provider->IsCompiling() || !Provider->IsEnabled() || !Provider->GetSkinnedAsset()
        || Provider->GetNumLayers() < 2 || Provider->GetSequences().Num() < 4) {
        return {};
    }
    const auto* RenderData = Provider->GetSkinnedAsset()->GetResourceForRendering();
    if (!RenderData || !RenderData->HasUnifiedBoneMap()) {
        return {};
    }
    auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>();
    if (!Representation) {
        return {};
    }
    FSkinnedMeshInstanceVisualizationDesc Desc;
    auto& Mesh = Desc.Meshes.AddDefaulted_GetRef();
    Mesh.Asset = Provider->GetSkinnedAsset();
    Mesh.TransformProvider = Provider;
    const auto* Row = Kinds.Presentation.FindRef(Species);
    const auto* Materials = Row ? Row->Variation.FindCoat(Coat) : nullptr;
    if (Coat && !Materials) {
        return {};
    }
    if (Materials) {
        Mesh.MaterialOverrides = Materials->Materials;
    }
    const auto Handle = Representation->FindOrAddSkinnedMeshVisualizationDesc(Desc);
    if (Handle.IsValid()) {
        Meshes.Add(Key, Handle);
    }
    return Handle;
}

void UMythicMassWildlifeSubsystem::RestoreBody(FMythicMassAnimalVisual& Visual) const {
    if (Visual.bHidMesh) {
        if (auto* Body = Visual.Body.Get()) {
            auto* Mesh = Body->GetMesh();
            Mesh->bPauseAnims = false;
            Mesh->VisibilityBasedAnimTickOption = static_cast<EVisibilityBasedAnimTickOption>(Visual.SavedVisibilityTick);
            Mesh->SetVisibility(true);
        }
        Visual.bHidMesh = false;
    }
}

void UMythicMassWildlifeSubsystem::WithdrawNative(FMassEntityHandle Entity, FMythicMassAnimalVisual& Visual) {
    if (auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>(); Visual.bSubmitted && Representation) {
        auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
        WithdrawNative(Entity, Visual, Infos.IsValidIndex(Visual.Mesh.ToIndex()) ? &Infos[Visual.Mesh.ToIndex()] : nullptr);
    } else {
        WithdrawNative(Entity, Visual, nullptr);
    }
}

void UMythicMassWildlifeSubsystem::WithdrawNative(FMassEntityHandle Entity, FMythicMassAnimalVisual& Visual,
    FMassInstancedSkinnedMeshInfo* Info) {
    if (Visual.bSubmitted && Info && Info->IsValid()) {
        auto* Body = Visual.Body.Get();
        if (Body && Visual.bHidMesh && !Body->HasAuthority() && CanDrawBody(*Body, Visual.Instance)) {
            auto* Mesh = Body->GetMesh();
            auto* Anim = Cast<UMythicCreatureAnimInstance>(Mesh->GetAnimInstance());
            FMythicMassPlaybackPass Playback(1);
            const auto Binding = Playback.Resolve(0, *Info, FMythicMassPlaybackPass::FKey(Entity), Mesh->GetSkinnedAsset());
            auto* Player = Binding.bDrawable ? Binding.Player : nullptr;
            const int32 Track = Binding.Index;
            if (Player && Anim && Player->GetSequenceIndex(Track, 0) == 0) {
                Visual.GroundPose.IdleTime = Player->GetPosition(Track, 0).TargetPosition;
                if (Visual.bHasLocomotionBlend && Player->GetBlendSpaceIndex(Track, 2) == 0 && Visual.GroundPose.GaitWeight() > .001f) {
                    const float Cycle = FMath::Lerp(Visual.WalkLength, Visual.RunLength, Visual.GroundPose.RunShare());
                    Visual.GroundPose.GaitPhase = MythicMassGroundPose::Phase(Player->GetPosition(Track, 2).TargetPosition, Cycle);
                }
                if (Anim->SetGroundPlayback(Visual.GroundPose)) {
                    Mesh->bPauseAnims = false;
                    Mesh->TickAnimation(0.f, false);
                    Mesh->RefreshBoneTransforms();
                }
            }
        }
        if (MythicMassVisualHandoff::HidePrimitive(*Info, Entity)) PendingWithdrawals.Add(Entity, Visual.Mesh);
        Info->RemoveInstance(Entity, 0.f);
    }
    Visual.bSubmitted = Visual.bNativeVisible = false;
    RestoreBody(Visual);
}

void UMythicMassWildlifeSubsystem::FinishWithdrawals(UWorld* World, ELevelTick, float) {
    if (World != GetWorld() || PendingWithdrawals.IsEmpty()) return;
    if (auto* Representation = World->GetSubsystem<UMassRepresentationSubsystem>()) {
        auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
        for (const auto& Entry : PendingWithdrawals) {
            if (Infos.IsValidIndex(Entry.Value.ToIndex()) && Infos[Entry.Value.ToIndex()].IsValid()) {
                // A strike or detach can arrive after submission and before the stock PostPhysics flush.
                auto& Info = Infos[Entry.Value.ToIndex()];
                MythicMassVisualHandoff::HidePrimitive(Info, Entry.Key);
                Info.RemoveInstance(Entry.Key, 0.f);
            }
        }
    }
    PendingWithdrawals.Reset();
}

bool UMythicMassWildlifeSubsystem::BindBody(FMythicMassAnimalVisual& Visual, AMythicCreatureCharacter* Body,
    const FMythicMassAnimal& Sample) const {
    const bool bChanged = Visual.bEmbodied != (Body != nullptr) || Visual.Body.Get() != Body;
    if (bChanged) {
        RestoreBody(Visual);
    }
    if (Body && !Visual.bHidMesh && (!Body->GetMesh()->IsVisible() || Body->GetMesh()->bPauseAnims)) {
        return false;
    }
    Visual.Body = Body;
    Visual.bEmbodied = Body != nullptr;
    if (!Body && !Visual.Agent.IsSet()) {
        Visual.LastTransform = FTransform(Sample.Rotation, Sample.Location, FVector(Sample.Scale));
    } else if (Body && bChanged) {
        Visual.LastTransform = Body->GetMesh()->GetComponentTransform();
    }
    return true;
}

void UMythicMassWildlifeSubsystem::RefreshPresentation() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassWildlife_Views);
    UWorld& World = *GetWorld();
    auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    const auto* Registry = World.GetSubsystem<UMythicEntityPresentationRegistry>();
    if (!Mass || !Registry || Mass->GetEntityManager().RequiresDeferredCommands()) {
        return;
    }
    const auto& Viewers = FMythicMassViewers::Read(World);
    const auto Cameras = Viewers.LocalEyes();
    for (const auto& Viewer : Viewers.All()) {
        if (!Viewer.bLocal || !Viewer.bTracksBody) continue;
        if (auto* View = Views.FindRef(Viewer.Controller.Get()).Get()) {
            for (const auto& Sample : View->GetVisible()) {
                if (!Registry->ResolvePresentationComponent(Sample.Instance)) {
                    Candidates.FindOrAdd(Sample.Instance).Sample = Sample;
                }
            }
        }
    }
    if (const auto* Live = World.GetSubsystem<UMythicNpcReplicationSubsystem>()) {
        for (const auto& [Entity, View] : Live->GetViews()) {
            const auto& Frame = View.Frame;
            if (!Frame.Outfit.Parts.IsEmpty() || Live->HasCorpse(Frame.Instance)) continue;
            auto& Candidate = Candidates.FindOrAdd(Frame.Instance);
            Candidate.Agent = Entity;
            auto& Sample = Candidate.Sample;
            Sample.Instance = Frame.Instance;
            Sample.Location = Frame.Motion.Location;
            Sample.Rotation = Frame.Pose().Rotator();
            Sample.bEngaged = Frame.Motion.bHasSlot;
            Sample.Species = Frame.KindIndex;
            Sample.Scale = Frame.Scale;
            Sample.Phase = Frame.Phase;
            Sample.Coat = Frame.Coat;
        }
    }
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto Policy = Settings.SpeciesView();
    const auto& Kinds = MythicPedFactory::GetKinds();
    for (const auto& Entry : Bodies) {
        AMythicCreatureCharacter* Body = Entry.Value.Get();
        if (!Body || !Kinds.FindProvider(Body->GetSpeciesId()) || !CanDrawBody(*Body, Entry.Key)) {
            continue;
        }
        auto& Candidate = Candidates.FindOrAdd(Entry.Key);
        Candidate.Body = Body;
        auto& Sample = Candidate.Sample;
        Sample.Instance = Entry.Key;
        Sample.Species = Body->GetSpeciesId();
        Sample.Coat = Body->GetIndividualCoatIndex();
        Sample.Location = Body->GetMesh()->GetComponentLocation();
        Sample.Phase = Body->GetAnimationPhase();
    }

    Sorted.Reserve(Candidates.Num());
    for (auto& Entry : Candidates) {
        FCandidate& Candidate = Entry.Value;
        double Distance = TNumericLimits<double>::Max();
        for (const FVector& Camera : Cameras) {
            Distance = FMath::Min(Distance, FVector::DistSquared(Camera, Candidate.Sample.Location));
        }
        const float MinimumSquared = Policy.NearestSquared(Visible.Contains(Entry.Key));
        if ((Candidate.Agent.IsSet() || Distance >= MinimumSquared) && Distance <= Policy.MaxSquared) {
            Candidate.DistanceSquared = Distance;
            Sorted.Add(&Candidate);
        }
    }
    Sorted.Sort([](const FCandidate& A, const FCandidate& B) {
        return A.Sample.bEngaged != B.Sample.bEngaged ? A.Sample.bEngaged : A.DistanceSquared < B.DistanceSquared;
    });
    auto& Manager = Mass->GetMutableEntityManager();
    Keep.Reset();
    FMemMark Mark(FMemStack::Get());
    TArray<FMythicMassAnimalVisual, TMemStackAllocator<>> Pending;
    int32 RemainingLoads = UMythicPopulationSettings::Get().SpeciesPresentation.MaxProviderRequestsPerRefresh;
    SelectWildlifeCandidates(Sorted.Num(), Policy.Limit, OverflowCandidate,
        [&](int32 Index) { return Visible.Contains(Sorted[Index]->Sample.Instance); }, [&](int32 Index) {
        const auto& Sample = Sorted[Index]->Sample;
        AMythicCreatureCharacter* Body = Sorted[Index]->Body;
        const auto Agent = Sorted[Index]->Agent;
        if (!Body && !Visible.Contains(Sample.Instance) && !IsLoadedAt(World, Sample.Location)) {
            return false;
        }
        const auto Mesh = ResolveMesh(Sample.Species, Sample.Coat, RemainingLoads);
        if (!Mesh.IsValid()) {
            return false;
        }
        const auto* Reference = Kinds.FindProvider(Sample.Species);
        auto* Provider = Reference ? Reference->Get() : nullptr;
        if (!Provider) return false;
        if (Body && (Body->GetMesh()->GetSkinnedAsset() != Provider->GetSkinnedAsset()
            || !Cast<UMythicCreatureAnimInstance>(Body->GetMesh()->GetAnimInstance())
            || Body->GetIdleAnimation() != Provider->GetSequences()[0].Sequence.Get()
            || Body->GetWalkAnimation() != Provider->GetSequences()[2].Sequence.Get()
            || Body->GetRunAnimation() != Provider->GetSequences()[3].Sequence.Get())) {
            return false;
        }
        if (auto* Existing = Visible.Find(Sample.Instance)) {
            auto& Prior = Manager.GetFragmentDataChecked<FMythicMassAnimalVisual>(*Existing);
            if (Prior.bEmbodied != (Body != nullptr) || Prior.Body.Get() != Body) WithdrawNative(*Existing, Prior);
            if (Prior.Mesh == Mesh && BindBody(Prior, Body, Sample)) {
                Prior.Agent = Agent;
                Prior.ReplicatedRowEvents.MergeFrom(Sample.RowEvents, Settings.SpeciesRowEvents.MaxEventsPerRow);
                Keep.Add(Sample.Instance);
                return true;
            }
            return false;
        }
        FMythicMassAnimalVisual Visual;
        if (!BindBody(Visual, Body, Sample)) {
            return false;
        }
        Visual.Agent = Agent;
        Visual.Instance = Sample.Instance;
        Visual.Mesh = Mesh;
        Visual.ReplicatedRowEvents = Sample.RowEvents;
        Visual.Phase = Sample.Phase / 256.f;
        Visual.IdleLength = Provider->GetSequencePlayLength(0);
        Visual.AlertLength = Provider->GetSequencePlayLength(1);
        Visual.bHasLocomotionBlend = ConfigureGait(*Provider, Visual);
        Pending.Add(MoveTemp(Visual));
        return true;
    });
    const auto Created = MythicPedFactory::CreateEntities(Manager, EMythicNpcTemplate::SingleVisual, Pending.Num(),
        [&](TConstArrayView<FMassEntityHandle> Entities) {
            for (int32 Index = 0; Index < Entities.Num(); ++Index) {
                Manager.GetFragmentDataChecked<FMythicMassAnimalVisual>(Entities[Index]) = MoveTemp(Pending[Index]);
            }
        });
    for (const auto Entity : Created) {
        if (!Manager.IsEntityValid(Entity)) continue;
        const auto& Instance = Manager.GetFragmentDataChecked<FMythicMassAnimalVisual>(Entity).Instance;
        Visible.Add(Instance, Entity);
        Keep.Add(Instance);
    }
    Sorted.Reset();
    Candidates.Reset();
    for (auto It = Visible.CreateIterator(); It; ++It) {
        if (!Keep.Contains(It.Key())) {
            WithdrawNative(It.Value(), Manager.GetFragmentDataChecked<FMythicMassAnimalVisual>(It.Value()));
            Manager.DestroyEntity(It.Value());
            It.RemoveCurrent();
        }
    }
    if (Visible.IsEmpty()) {
        Stats.Instances = 0;
        Stats.ReplacedBodies = 0;
    }
}

UMythicMassWildlifeProcessor::UMythicMassWildlifeProcessor() : Query(*this) {
    ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::Standalone | EProcessorExecutionFlags::Client);
    ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::Representation;
    bRequiresGameThreadExecution = true;
}

void UMythicMassWildlifeProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
    Query.AddRequirement<FMythicMassAnimalVisual>(EMassFragmentAccess::ReadWrite);
    Query.AddSubsystemRequirement<UMassRepresentationSubsystem>(EMassFragmentAccess::ReadWrite);
}

void UMythicMassWildlifeProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassWildlife_Animation);
    auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>();
    if (!Representation) {
        return;
    }
    auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
    auto* Wildlife = GetWorld()->GetSubsystem<UMythicMassWildlifeSubsystem>();
    if (!Wildlife) return;
    const auto* VisComponent = Representation->GetVisualizationComponent();
    FMythicMassPlaybackPass Playback(Infos.Num());
    const double Now = GetWorld()->GetTimeSeconds();
    const auto* Live = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const double ServerTime = Wildlife->CurrentServerTime();
    const FMythicMassRowEventTuning& RowEventTuning = UMythicPopulationSettings::Get().SpeciesRowEvents;
    int32 Submitted = 0;
    int32 Replaced = 0;
    Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        auto Visuals = Chunk.GetMutableFragmentView<FMythicMassAnimalVisual>();
        for (int32 Index = 0; Index < Visuals.Num(); ++Index) {
            auto& Visual = Visuals[Index];
            auto* Body = Visual.Body.Get();
            const FMassEntityHandle Entity = Chunk.GetEntity(Index);
            const auto* Row = Live && Visual.Agent.IsSet() ? Live->Find(Visual.Agent) : nullptr;
            auto* MeshInfo = Infos.IsValidIndex(Visual.Mesh.ToIndex()) ? &Infos[Visual.Mesh.ToIndex()] : nullptr;
            if (!MeshInfo || !MeshInfo->IsValid() || (Visual.Agent.IsSet() && (!Row || Row->Frame.Instance != Visual.Instance || Live->HasCorpse(Visual.Instance)))
                || (Visual.bEmbodied && (!Body || !CanDrawBody(*Body, Visual.Instance)))) {
                Wildlife->WithdrawNative(Entity, Visual, MeshInfo);
                continue;
            }
            auto& Info = *MeshInfo;
            const FTransform Transform = Body ? Body->GetMesh()->GetComponentTransform() : Row ? Row->Sample(Now) : Visual.LastTransform;
            const float Speed = Body ? Body->GetVelocity().Size2D() : Row ? Row->Frame.Motion.Speed : 0.f;
            const float WalkSpeed = Body ? Body->GetAnimationWalkSpeed() : Row ? Row->Frame.Walk : 0.f;
            const float RunSpeed = Body ? Body->GetAnimationRunSpeed() : Row ? Row->Frame.Run : 0.f;
            const auto Binding = Visual.bSubmitted
                ? Playback.Resolve(Visual.Mesh.ToIndex(), Info, FMythicMassPlaybackPass::FKey(Entity), Body ? Body->GetMesh()->GetSkinnedAsset() : nullptr)
                : FMythicMassPlaybackPass::FTrack{};
            const int32 Track = Binding.Index;
            auto* Player = Binding.bDrawable ? Binding.Player : nullptr;
            const bool bEntering = Body && !Visual.bNativeVisible;
            Visual.RowEventPlayback.Advance(Chunk.GetDeltaTimeSeconds(), RowEventTuning);
            Visual.RowEventPlayback.Ingest(Row ? Row->Frame.Events : Visual.ReplicatedRowEvents, ServerTime, RowEventTuning);
            const FMythicMassRowEventEval EventEval = Player
                ? Visual.RowEventPlayback.Evaluate(Player->GetNumLayers(), Player->GetSequences(), RowEventTuning)
                : FMythicMassRowEventEval{};
            bool bPoseReady = true;
            if (bEntering && Player) {
                const auto* Anim = Cast<UMythicCreatureAnimInstance>(Body->GetMesh()->GetAnimInstance());
                bPoseReady = Anim && Anim->GetGroundPlayback(Visual.GroundPose);
            } else if (Row || (Body && Visual.bNativeVisible)) {
                Visual.GroundPose.UpdateWeights(Speed, WalkSpeed, RunSpeed, Chunk.GetDeltaTimeSeconds());
            }
            const float GaitWeight = ((Body || Row) && !EventEval.bSuppressLocomotion) ? Visual.GroundPose.GaitWeight() : 0.f;
            if (GaitWeight > .001f && !Visual.bHasLocomotionBlend) bPoseReady = false;
            FMassRepresentationAnimationFragment Animation;
            Animation.AnimData.SequenceIndex = EventEval.bOverrideBaseLayer ? EventEval.BaseSequenceIndex : 0;
            Animation.AnimData.Position = EventEval.bOverrideBaseLayer
                ? EventEval.BasePosition
                : (Body ? Visual.GroundPose.IdleTime : Visual.Phase * Visual.IdleLength);
            Animation.AnimData.BlendTime = 0.f;
            Animation.AnimData.PlayRate = EventEval.bOverrideBaseLayer ? EventEval.BasePlayRate
                : (Body ? Body->GetMesh()->GlobalAnimRateScale : 1.f);
            Animation.AnimData.LoopMode = EventEval.bOverrideBaseLayer
                ? EAnimSequenceTrackLoopMode::Clamp : EAnimSequenceTrackLoopMode::Loop;
            FMassRepresentationAnimationManualLayersFragment Attention;
            FMassRepresentationAnimationBlendSpaceLayersFragment Locomotion;
            if (Visual.bHasLocomotionBlend && GaitWeight > .001f) {
                auto& Layer = Locomotion.BlendSpaceLayers.AddDefaulted_GetRef();
                Layer.LayerIndex = 2;
                const float RunShare = Visual.GroundPose.RunShare();
                const float Cycle = FMath::Lerp(Visual.WalkLength, Visual.RunLength, RunShare);
                Layer.Data.BlendPosition = FVector2f(FMath::Lerp(Visual.WalkInput, Visual.RunInput, RunShare), 0.f);
                Layer.Data.Position = Visual.GroundPose.GaitPhase * Cycle;
                const bool bRunLeads = RunShare > .5f;
                const float LeaderSpeed = bRunLeads ? RunSpeed : WalkSpeed;
                const float LeaderRate = FMath::Clamp(Speed / FMath::Max(1.f, LeaderSpeed), 0.f, bRunLeads ? 1.45f : 2.25f);
                Layer.Data.PlayRate = LeaderRate * Animation.AnimData.PlayRate * Cycle / (bRunLeads ? Visual.RunLength : Visual.WalkLength);
                Layer.Data.BlendTime = 0.f;
            }
            for (const FMythicMassRowEventEval::FLayer& LayerEval : EventEval.ManualLayers) {
                FMassManualLayerData& LayerData = Attention.ManualLayers.AddDefaulted_GetRef();
                LayerData.LayerIndex = LayerEval.LayerIndex;
                LayerData.Data.SequenceIndex = LayerEval.SequenceIndex;
                LayerData.Data.Position = LayerEval.Position;
                LayerData.Data.LoopMode = EAnimSequenceTrackLoopMode::Clamp;
            }
            const bool bUseAlertLayer = !EventEval.bOverrideBaseLayer && !EventEval.ClaimsLayer(1) && !Body && !Row && Visual.AlertLength > 0.f;
            if (bUseAlertLayer) {
                FMassManualLayerData& Look = Attention.ManualLayers.AddDefaulted_GetRef();
                Look.LayerIndex = 1;
                Look.Data.SequenceIndex = 1;
                Look.Data.Position = FMath::Fmod(static_cast<float>(Now) + Visual.Phase * Visual.AlertLength, Visual.AlertLength);
            }
            if (Player) {
                const bool bSwitchBase = (EventEval.bOverrideBaseLayer != Visual.bWasRowEventBaseOverride)
                    || (EventEval.bOverrideBaseLayer && EventEval.BaseEventSequence != Visual.ActiveBaseEventSequence)
                    || Player->GetSequenceIndex(Track, 0) != Animation.AnimData.SequenceIndex;
                if (((bEntering && bPoseReady) || bSwitchBase) && Player->SetAutoPlayData(Track, 0, Animation.AnimData)) {
                    Visual.bWasRowEventBaseOverride = EventEval.bOverrideBaseLayer;
                    Visual.ActiveBaseEventSequence = EventEval.bOverrideBaseLayer ? EventEval.BaseEventSequence : 0;
                }
                if (!FMath::IsNearlyEqual(Player->GetPlayRate(Track, 0), Animation.AnimData.PlayRate, .01f))
                    Player->SetPlayRate(Track, 0, Animation.AnimData.PlayRate);
                const FMythicMassRowEventEval::FLayer* LayerOne = EventEval.ManualLayers.FindByPredicate(
                    [](const FMythicMassRowEventEval::FLayer& Entry) { return Entry.LayerIndex == 1; });
                SetWeight(*Player, Track, 1, LayerOne ? LayerOne->Weight : (bUseAlertLayer ? .35f : 0.f));
                if (Visual.bHasLocomotionBlend) {
                    if (!Locomotion.BlendSpaceLayers.IsEmpty()) {
                        const auto& Layer = Locomotion.BlendSpaceLayers[0].Data;
                        if (bEntering || Player->GetBlendSpaceIndex(Track, 2) != Layer.BlendSpaceIndex)
                            Player->SetBlendSpaceData(Track, 2, Layer);
                        else if (!FMath::IsNearlyEqual(Player->GetPlayRate(Track, 2), Layer.PlayRate, .01f))
                            Player->SetPlayRate(Track, 2, Layer.PlayRate);
                    }
                    SetWeight(*Player, Track, 2, GaitWeight);
                }
            }
            const auto* Resolved = Player && VisComponent ? VisComponent->FindResolvedAnimState(Entity) : nullptr;
            const bool bDraw = bPoseReady && Resolved && Resolved->AnimSequence.IsValid() && (!Body || Visual.bHidMesh
                || (Body->GetMesh()->IsVisible() && !Body->GetMesh()->bPauseAnims));
            FTransform DrawTransform = Transform;
            FTransform Previous = Visual.LastTransform;
            MythicMassVisualHandoff::SetDrawVisibility(bDraw, Visual.bNativeVisible, DrawTransform, Previous);
            Wildlife->PendingWithdrawals.Remove(Entity);
            UMassUpdateInstancedSkinnedMeshProcessor::UpdateMeshTransform(Entity, Info, DrawTransform, Previous, 0.f);
            UMassConsumeInstancedSkinnedMeshAnimationProcessor::UpdateMeshAnimation(Entity, Info, Animation, &Locomotion, &Attention, 0.f);
            if (Body && !Visual.bHidMesh && bDraw) {
                Visual.SavedVisibilityTick = static_cast<uint8>(Body->GetMesh()->VisibilityBasedAnimTickOption);
                if (Body->HasAuthority()) Body->GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
                Body->GetMesh()->SetVisibility(false);
                Body->GetMesh()->bPauseAnims = !Body->HasAuthority();
                Visual.bHidMesh = true;
            } else if (Visual.bHidMesh && !bDraw) {
                Wildlife->RestoreBody(Visual);
            }
            Visual.bSubmitted = true;
            Visual.bNativeVisible = bDraw;
            Visual.LastTransform = Transform;
            Submitted += bDraw;
            Replaced += Visual.bHidMesh;
        }
    });
    TRACE_COUNTER_SET(MythicMassWildlifeRequests, Playback.Requests);
    TRACE_COUNTER_SET(MythicMassWildlifeResolves, Playback.ResolvedBatches);
    TRACE_COUNTER_SET(MythicMassDrawn, Submitted);
    TRACE_COUNTER_SET(MythicMassReplaced, Replaced);
    Wildlife->Stats.Instances = Submitted;
    Wildlife->Stats.ReplacedBodies = Replaced;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWildlifeGroundPlaybackTest, "Mythic.LivingWorld.Integration.WildlifeGroundPlayback",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWildlifeGroundPlaybackTest::RunTest(const FString&) {
    auto* Provider = LoadObject<UAnimSequenceTransformProviderData>(nullptr, TEXT("/Game/Mythic/LivingWorld/Mass/TP_Goat.TP_Goat"));
    UClass* GoatClass = LoadClass<AMythicCreatureCharacter>(nullptr,
        TEXT("/Game/Mythic/LivingWorld/Creatures/BP_Creature_Goat.BP_Creature_Goat_C"));
    if (!TestNotNull(TEXT("Authored goat provider"), Provider) || !TestNotNull(TEXT("Authored goat actor"), GoatClass)) return false;
    FMythicMassAnimalVisual Visual;
    if (!TestTrue(TEXT("Provider walk and run samples resolve on the authored blend axis"), ConfigureGait(*Provider, Visual))) return false;
    const auto Init = UWorld::InitializationValues().CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("Playback world"), World)) return false;
    auto* Goat = World->SpawnActor<AMythicCreatureCharacter>(GoatClass);
    if (TestNotNull(TEXT("Authored goat"), Goat)) {
        auto* Mesh = Goat->GetMesh();
        Mesh->SetAnimInstanceClass(UMythicCreatureAnimInstance::StaticClass());
        Mesh->InitAnim(true);
        Mesh->TickAnimation(0.f, false);
        auto* Anim = Cast<UMythicCreatureAnimInstance>(Mesh->GetAnimInstance());
        if (TestNotNull(TEXT("Actual creature animation proxy"), Anim)) {
            TestTrue(TEXT("The provider base is the living animal's grazing sequence"), Goat->GetIdleAnimation()
                && Provider->GetSequences()[0].Sequence.Get() == Goat->GetIdleAnimation());
            FMythicCreatureGroundPlayback Pose;
            Pose.IdleTime = .63f * Provider->GetSequencePlayLength(0);
            Pose.GaitPhase = .27f;
            Pose.WalkWeight = .5f;
            Pose.RunWeight = .25f;
            TestTrue(TEXT("The graph accepts native playback at return"), Anim->SetGroundPlayback(Pose));
            FMythicCreatureGroundPlayback Actual;
            TestTrue(TEXT("The same graph players expose their current playback for entry"), Anim->GetGroundPlayback(Actual));
            TestNearlyEqual(TEXT("The rich graph preserves grazing time in seconds"), Actual.IdleTime, Pose.IdleTime);
            TestNearlyEqual(TEXT("Walk/run phase survives the round trip"), Actual.GaitPhase, Pose.GaitPhase);
            TestNearlyEqual(TEXT("Composed gait weight equals the rich two-way blends"), Actual.GaitWeight(), .625f);
            TestNearlyEqual(TEXT("The true running share selects the same native blend samples"), Actual.RunShare(), .4f);
        }
    }
    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWildlifeAdmissionTest, "Mythic.LivingWorld.Integration.WildlifeAdmission",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWildlifeAdmissionTest::RunTest(const FString&) {
    int32 Overflow = 0;
    bool bVisible = false;
    for (int32 Tick = 0; Tick < 10; ++Tick) {
        int32 Probes = 0;
        bool bKept = false;
        SelectWildlifeCandidates(40, 1, Overflow, [&](int32 Index) { return Index == 26 && bVisible; },
            [&](int32 Index) {
                ++Probes;
                bKept = Index == 26;
                return bKept;
            });
        TestTrue(TEXT("A one-instance budget bounds probes despite a long unavailable prefix"), Probes <= 10);
        TestTrue(TEXT("A ready instance remains visible as the probe window advances"), !bVisible || bKept);
        bVisible = bKept;
    }
    TestTrue(TEXT("Unavailable nearer species cannot permanently prevent admission"), bVisible);

    const double ProviderRetrySeconds = UMythicPopulationSettings::Get().SpeciesPresentation.ProviderRetrySeconds;
    UMythicMassWildlifeSubsystem::FProviderLoad Load;
    int32 Requests = 0;
    int32 Remaining = 1;
    const auto Reject = [&]() -> TSharedPtr<FStreamableHandle> { ++Requests; return nullptr; };
    Load.Request(0., false, Remaining, Reject);
    Remaining = 1;
    Load.Request(ProviderRetrySeconds - 1., false, Remaining, Reject);
    TestEqual(TEXT("An unavailable species observes the retry delay"), Requests, 1);
    Remaining = 0;
    Load.Request(ProviderRetrySeconds, false, Remaining, Reject);
    TestEqual(TEXT("An overdue retry respects the view's load budget"), Requests, 1);
    Remaining = 1;
    Load.Request(ProviderRetrySeconds, false, Remaining, Reject);
    TestEqual(TEXT("A rejected request is retried once eligible"), Requests, 2);
    Load.Handle = UAssetManager::GetStreamableManager().RequestSyncLoad(FSoftObjectPath(UObject::StaticClass()));
    Remaining = 1;
    if (TestTrue(TEXT("A completed streamable handle is available"), Load.Handle && Load.Handle->HasLoadCompleted())) {
        Load.Request(2. * ProviderRetrySeconds, true, Remaining, Reject);
        TestEqual(TEXT("A successful resident provider keeps its handle"), Requests, 2);
        Load.Request(2. * ProviderRetrySeconds, false, Remaining, Reject);
        TestEqual(TEXT("A completed handle with no provider retries"), Requests, 3);
    }

    const auto Init = UWorld::InitializationValues().CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("Handoff world"), World)) {
        return false;
    }
    auto* Wildlife = World->GetSubsystem<UMythicMassWildlifeSubsystem>();
    auto* Body = World->SpawnActor<AMythicCreatureCharacter>();
    if (TestNotNull(TEXT("Wildlife presentation"), Wildlife) && TestNotNull(TEXT("Native wildlife body"), Body)) {
        FMythicMassAnimal Sample;
        Sample.Location = FVector(19., 75., 123.);
        FMythicMassAnimalVisual Visual;
        Visual.Phase = .625f;
        Body->GetMesh()->SetVisibility(true);
        Body->GetMesh()->bPauseAnims = false;
        TestTrue(TEXT("The animal can acquire the live body"), Wildlife->BindBody(Visual, Body, Sample));
        FTransform Native = Body->GetMesh()->GetComponentTransform();
        FTransform Previous = Native;
        MythicMassVisualHandoff::SetDrawVisibility(false, false, Native, Previous);
        TestTrue(TEXT("A warming native animal has zero draw and velocity scale while its rich mesh remains visible"),
            Native.GetScale3D().IsZero() && Previous.GetScale3D().IsZero() && Body->GetMesh()->IsVisible());
        Native = Body->GetMesh()->GetComponentTransform();
        MythicMassVisualHandoff::SetDrawVisibility(true, false, Native, Previous);
        TestTrue(TEXT("The first ready wildlife draw uses a full current transform and matching previous transform"),
            Native.Equals(Previous) && !Native.GetScale3D().IsZero());
        Body->GetMesh()->SetVisibility(false);
        Body->GetMesh()->bPauseAnims = true;
        Visual.bSubmitted = Visual.bNativeVisible = Visual.bHidMesh = true;
        Wildlife->WithdrawNative({}, Visual, nullptr);
        TestTrue(TEXT("A missing provider or primitive returns ownership to the unpaused rich animal"),
            !Visual.bSubmitted && !Visual.bNativeVisible && !Visual.bHidMesh
            && Body->GetMesh()->IsVisible() && !Body->GetMesh()->bPauseAnims);
        TestTrue(TEXT("The same visual accepts retained placement immediately"), Wildlife->BindBody(Visual, nullptr, Sample));
        TestTrue(TEXT("The actor is returned visible and unpaused to the pool"),
            Body->GetMesh()->IsVisible() && !Body->GetMesh()->bPauseAnims);
        TestTrue(TEXT("The retained fragment preserves its phase and adopts the grounded transform"),
            !Visual.bEmbodied && !Visual.Body.IsValid() && !Visual.bHidMesh && Visual.Phase == .625f
            && Visual.LastTransform.GetLocation().Equals(Sample.Location));
        Body->GetMesh()->bPauseAnims = true;
        TestFalse(TEXT("Externally paused bodies retain ownership of their mesh"), Wildlife->BindBody(Visual, Body, Sample));
    }
    World->DestroyWorld(false);
    return true;
}
#endif
