#include "Mass/MythicMassHumanoidView.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicPopulationSettings.h"

#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/NPCs/MythicAIController.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Party/PartySubsystem.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Animation/AnimInstance.h"
#include "Algo/MinElement.h"
#include "Algo/Compare.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GenericTeamAgentInterface.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicMassHumanoids.h"
#include "Mass/Processors/ActorSpawnProcessor.h"
#include "Mass/MythicMassSignals.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "Subsystems/SubsystemCollection.h"
#include "Net/UnrealNetwork.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "TimerManager.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/Entity/MythicEntityPresentationTags.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

TRACE_DECLARE_INT_COUNTER(MythicHumanoidResting, TEXT("Mythic/MassHumanoids/RetainedGroundPositions"));
TRACE_DECLARE_INT_COUNTER(MythicHumanoidRows, TEXT("Mythic/MassHumanoids/OwnerOnlyRows"));

namespace {

bool CanReplaceBody(const AMythicNPCCharacter& Body) {
    const auto* AI = Cast<AMythicAIController>(Body.GetController());
    const auto* Mesh = Body.GetMesh();
    const auto* Move = Body.GetCharacterMovement();
    if (!AI || AI->GetCurrentHostileTarget() || Body.GetEngagedTarget() || Body.IsHidden() || Body.IsPlayerControlled()
        || Body.IsMerchant() || Body.GetQuestOffer() || Body.GetQuestNpcTag().IsValid()
        || Body.bAlwaysRelevant || Body.bOnlyRelevantToOwner || Body.bNetUseOwnerRelevancy || Body.GetAttachParentActor()
        || !Body.LifeComponent || Body.LifeComponent->IsDead() || Body.LifeComponent->IsDowned()
        || !Move || !(Move->IsMovingOnGround() || Move->IsFalling())
        || !Mesh || Mesh->IsSimulatingPhysics() || (Mesh->GetAnimInstance() && Mesh->GetAnimInstance()->IsAnyMontagePlaying())) {
        return false;
    }
    const auto* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(&Body);
    if (!ASC || ASC->GetAnimatingAbility()) {
        return false;
    }
    if (const auto* Public = Body.GetEntityPresentationComponent_Implementation()) {
        const auto Instance = Public->GetPublicIdentitySnapshot().Instance;
        for (const auto& Fact : Public->GetObservableFactsView()) {
            if (Fact.Subject == Instance.Handle && Fact.EmbodimentGeneration == Instance.EmbodimentGeneration
                && (Fact.ValueTag == MythicEntityPresentationTags::ObservableBehaviorFighting
                    || Fact.ValueTag == MythicEntityPresentationTags::ObservableBehaviorSurrendering
                    || Fact.ValueTag == MythicEntityPresentationTags::ObservableLifeDying)) return false;
        }
    }
    for (const auto& Spec : ASC->GetActivatableAbilities()) {
        if (Spec.IsActive()) {
            return false;
        }
    }
    return true;
}

bool ViewerAllowsMass(const APlayerController& Viewer, const AActor* ViewTarget, const AMythicNPCCharacter& Body) {
    const APawn* Pawn = Viewer.GetPawn();
    if (!Pawn || Pawn != ViewTarget || Body.IsOwnedBy(&Viewer) || Body.IsOwnedBy(Pawn)) return false;
    FGenericTeamId Team = FGenericTeamId::GetTeamIdentifier(Pawn);
    if (Team == FGenericTeamId::NoTeam) Team = FGenericTeamId::GetTeamIdentifier(&Viewer);
    if (Team == FGenericTeamId::NoTeam) return true;
    FGenericTeamId BodyTeam = FGenericTeamId::GetTeamIdentifier(&Body);
    if (BodyTeam == FGenericTeamId::NoTeam) BodyTeam = FGenericTeamId::GetTeamIdentifier(Body.GetController());
    return Team != BodyTeam;
}

void WakeBody(UWorld& World, const FMythicEntityPresentationInstance& Instance, FMythicIrisViewerExclusion* IrisExclusion = nullptr) {
    const auto* Registry = World.GetSubsystem<UMythicEntityPresentationRegistry>();
    if (const auto* Component = Registry ? Registry->ResolvePresentationComponent(Instance) : nullptr) {
        if (AActor* Actor = Component->GetOwner()) {
            if (IrisExclusion) {
                IrisExclusion->Unsuppress(*Actor);
            }
            Actor->ForceNetUpdate();
        }
    }
}

void IndexRows(const TArray<FMythicMassHumanoidSample>& Rows, TMap<FMythicEntityPresentationInstance, int32>& Indices) {
    Indices.Reset();
    for (int32 i = 0; i < Rows.Num(); ++i) Indices.Add(Rows[i].Instance, i);
}
}

FMythicMassHumanoidAck FMythicMassHumanoidAck::FromSample(const FMythicMassHumanoidSample& Sample) {
    FMythicMassHumanoidAck Ack;
    Ack.Instance = Sample.Instance;
    Ack.OutfitIncarnation = Sample.Outfit.Incarnation;
    Ack.OutfitRevision = Sample.Outfit.Revision;
    Ack.MotionEpoch = Sample.MotionEpoch;
    Ack.bEmbodied = Sample.bEmbodied;
    Ack.ReplacementInstance = Sample.ReplacementInstance;
    return Ack;
}

UMythicMassHumanoidView::UMythicMassHumanoidView() {
    SetIsReplicatedByDefault(true);
}

void UMythicMassHumanoidView::OnRegister() {
    Super::OnRegister();
    Humanoids.Presentation = UWorld::GetSubsystem<UMythicMassHumanoidSubsystem>(GetWorld());
    auto* PC = GetOwner<APlayerController>();
    auto* Registry = UWorld::GetSubsystem<UMythicMassHumanoidInterestSubsystem>(GetWorld());
    if (PC && Registry) Registry->Views.Add(PC, this);
}

void UMythicMassHumanoidView::OnUnregister() {
    IrisExclusion.Reset();
    auto* PC = GetOwner<APlayerController>();
    auto* Registry = UWorld::GetSubsystem<UMythicMassHumanoidInterestSubsystem>(GetWorld());
    if (PC && Registry && Registry->Views.FindRef(PC).HasSameIndexAndSerialNumber(this)) Registry->Views.Remove(PC);
    Super::OnUnregister();
}

void FMythicMassHumanoidSample::PostReplicatedChange(const FMythicMassHumanoidArray& Array) {
    auto* Presentation = Array.Presentation.Get();
    if (!Presentation) return;
    if (LastBraceServerTime > ForwardedBraceServerTime) {
        Presentation->QueueReplicatedBrace(*this);
        ForwardedBraceServerTime = LastBraceServerTime;
    }
    const uint32 LatestSequence = RowEvents.LatestSequence();
    if (LatestSequence > ForwardedRowEventSequence) {
        Presentation->QueueReplicatedRowEvents(*this);
        ForwardedRowEventSequence = LatestSequence;
    }
}

void UMythicMassHumanoidView::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UMythicMassHumanoidView, Humanoids, COND_OwnerOnly);
}

void UMythicMassHumanoidView::SetVisible(TConstArrayView<const FMythicMassHumanoidSample*> Selected, const TSet<FMythicEntityPresentationInstance>& NeedsBody) {
    if (!Confirmed.IsEmpty() && GetWorld()->GetTimeSeconds() > LeaseUntil) {
        for (const auto& Pair : Confirmed) WakeBody(*GetWorld(), Pair.Key, &IrisExclusion);
        Confirmed.Reset();
    }
    Desired.Reset();
    for (const auto* Sample : Selected) {
        Desired.Add(Sample->Instance);
    }
    if (Humanoids.Items.RemoveAllSwap([&](const auto& Sample) {
            if (Desired.Contains(Sample.Instance)) return false;
            if (Confirmed.Remove(Sample.Instance)) WakeBody(*GetWorld(), Sample.Instance, &IrisExclusion);
            return true;
        }, EAllowShrinking::No)) {
        Humanoids.MarkArrayDirty();
        IndexRows(Humanoids.Items, RowIndices);
    }
    for (const auto* Sample : Selected) {
        const int32* Found = RowIndices.Find(Sample->Instance);
        const bool bNeeds = NeedsBody.Contains(Sample->Instance);
        if (!Found) {
            const int32 Index = Humanoids.Items.Add(*Sample);
            auto& New = Humanoids.Items[Index];
            New.bNeedsBody = bNeeds;
            RowIndices.Add(New.Instance, Index);
            Humanoids.MarkItemDirty(New);
            continue;
        }
        auto& Row = Humanoids.Items[*Found];
        const bool bNewLook = Row.Outfit.Revision != Sample->Outfit.Revision || Row.Outfit.Incarnation != Sample->Outfit.Incarnation;
        if (bNewLook || Row.MotionEpoch != Sample->MotionEpoch || Row.bEmbodied != Sample->bEmbodied) {
            if (Confirmed.Remove(Row.Instance)) WakeBody(*GetWorld(), Row.Instance, &IrisExclusion);
        }
        if (bNeeds && !Row.bNeedsBody) WakeBody(*GetWorld(), Sample->ReplacementInstance.IsValid() ? Sample->ReplacementInstance : Sample->Instance, &IrisExclusion);
        const bool bUnchanged = !bNewLook && Row.ReplacementInstance == Sample->ReplacementInstance && Row.MotionEpoch == Sample->MotionEpoch
            && Row.bNeedsBody == bNeeds && Row.bEmbodied == Sample->bEmbodied && Row.bEngaged == Sample->bEngaged
            && Row.Location.Equals(Sample->Location, 1.) && Row.Rotation.Equals(Sample->Rotation, 1.)
            && Row.Scale.Equals(Sample->Scale, .001f) && Row.SpeedCmS == Sample->SpeedCmS
            && Row.LastBraceServerTime == Sample->LastBraceServerTime && Row.RowEvents == Sample->RowEvents;
        if (bUnchanged) continue;
        if (bNewLook) Row.Outfit = Sample->Outfit;
        Row.MotionEpoch = Sample->MotionEpoch;
        Row.bEmbodied = Sample->bEmbodied;
        Row.bEngaged = Sample->bEngaged;
        Row.bNeedsBody = bNeeds;
        Row.ReplacementInstance = Sample->ReplacementInstance;
        Row.Location = Sample->Location;
        Row.Rotation = Sample->Rotation;
        Row.Scale = Sample->Scale;
        Row.SpeedCmS = Sample->SpeedCmS;
        Row.LastBraceServerTime = Sample->LastBraceServerTime;
        Row.RowEvents = Sample->RowEvents;
        Humanoids.MarkItemDirty(Row);
    }
    for (auto It = PendingMappings.CreateIterator(); It; ++It) {
        if (!IsConfirmed(It.Value().Previous) || GetWorld()->GetTimeSeconds() >= It.Value().Expires) {
            WakeBody(*GetWorld(), It.Key(), &IrisExclusion);
            It.RemoveCurrent();
        }
    }
}

void UMythicMassHumanoidView::SubmitRendered(TConstArrayView<FMythicMassHumanoidAck> Rendered) {
    const auto* PC = Cast<APlayerController>(GetOwner());
    if (!PC || !PC->IsLocalController() || !UMythicPopulationSettings::Get().AcceptsViewRows(Rendered.Num())) return;
    const double Now = GetWorld()->GetTimeSeconds();
    const FMythicModularPresentationTuning& Tuning = UMythicPopulationSettings::Get().ModularPresentation;
    if (!bResendRendered && LastSubmitted.Num() == Rendered.Num() && Algo::Compare(LastSubmitted, Rendered)) {
        if (Rendered.IsEmpty() || Now - LastSubmitTime < Tuning.HeartbeatSeconds) return;
        if (Now - LastSubmitTime < Tuning.LeaseSeconds) {
            LastSubmitTime = Now;
            ServerRenewRendered();
            return;
        }
    }
    bResendRendered = false;
    LastSubmitted.Reset(Rendered.Num());
    LastSubmitted.Append(Rendered.GetData(), Rendered.Num());
    LastSubmitTime = Now;
    ServerSubmitRendered(LastSubmitted);
}

void UMythicMassHumanoidView::ServerSubmitRendered_Implementation(const TArray<FMythicMassHumanoidAck>& Rendered) {
    if (!UMythicPopulationSettings::Get().AcceptsViewRows(Rendered.Num())) return;
    auto Previous = MoveTemp(Confirmed);
    for (const auto& Ack : Rendered) {
        const int32* Idx = RowIndices.Find(Ack.Instance);
        if (Idx && FMythicMassHumanoidAck::FromSample(Humanoids.Items[*Idx]) == Ack) {
            Confirmed.Add(Ack.Instance, Ack);
            if (Ack.ReplacementInstance.IsValid() && PendingMappings.Remove(Ack.ReplacementInstance)) {
                WakeBody(*GetWorld(), Ack.ReplacementInstance, &IrisExclusion);
            }
            Previous.Remove(Ack.Instance);
        }
    }
    for (const auto& Pair : Previous) WakeBody(*GetWorld(), Pair.Key, &IrisExclusion);
    LeaseUntil = GetWorld()->GetTimeSeconds() + UMythicPopulationSettings::Get().ModularPresentation.LeaseSeconds;
    if (const auto* Interest = GetWorld()->GetSubsystem<UMythicMassHumanoidInterestSubsystem>()) {
        Interest->SyncViewSuppression(*this);
    }
}

void UMythicMassHumanoidView::ServerRenewRendered_Implementation() {
    const double Now = GetWorld()->GetTimeSeconds();
    if (Confirmed.IsEmpty() || Now > LeaseUntil) {
        ClearIrisSuppression();
        ClientRequestRendered();
        return;
    }
    LeaseUntil = Now + UMythicPopulationSettings::Get().ModularPresentation.LeaseSeconds;
    if (const auto* Interest = GetWorld()->GetSubsystem<UMythicMassHumanoidInterestSubsystem>()) {
        Interest->SyncViewSuppression(*this);
    }
}

void UMythicMassHumanoidView::ClientRequestRendered_Implementation() {
    bResendRendered = true;
}

bool UMythicMassHumanoidView::IsConfirmed(const FMythicEntityPresentationInstance& Instance) const {
    return Confirmed.Contains(Instance) && GetWorld()->GetTimeSeconds() <= LeaseUntil;
}

bool UMythicMassHumanoidView::HasAcknowledgedReplacement(const FMythicEntityPresentationInstance& Previous,
    const FMythicEntityPresentationInstance& Replacement) const {
    const auto* Ack = Confirmed.Find(Previous);
    return Ack && Ack->ReplacementInstance == Replacement && GetWorld()->GetTimeSeconds() <= LeaseUntil;
}

bool UMythicMassHumanoidView::ShouldSuppress(const AMythicNPCCharacter& Body, const AActor* ViewTarget, const FVector& ViewLocation) const {
    if (Confirmed.IsEmpty() || GetWorld()->GetTimeSeconds() > LeaseUntil) return false;
    const auto* PC = Cast<APlayerController>(GetOwner());
    const auto* Presentation = Body.GetEntityPresentationComponent_Implementation();
    if (!PC || !Presentation) return false;
    const auto Instance = Presentation->GetPublicIdentitySnapshot().Instance;
    const auto* Mapping = PendingMappings.Find(Instance);
    const bool bMappingInFlight = Mapping && IsConfirmed(Mapping->Previous) && GetWorld()->GetTimeSeconds() < Mapping->Expires;
    if ((!bMappingInFlight && !Confirmed.Contains(Instance)) || !ViewerAllowsMass(*PC, ViewTarget, Body)) return false;
    const auto* Party = GetWorld()->GetSubsystem<UMythicPartySubsystem>();
    const auto* Brain = Body.CognitiveBrain;
    if (Party && Brain && Party->IsCompanionEntity(Brain->GetSourceEntity())) return false;
    if (bMappingInFlight) return CanReplaceBody(Body);
    const int32* Idx = RowIndices.Find(Instance);
    if (!Idx) return false;
    const auto& Row = Humanoids.Items[*Idx];
    const auto Policy = UMythicPopulationSettings::Get().ModularView();
    const double RangeSq = FVector::DistSquaredXY(ViewLocation, Body.GetActorLocation());
    const auto* Appearance = Body.GetAmbientAppearanceRenderer();
    if (!Row.bEmbodied || Row.bNeedsBody || !Appearance || RangeSq < Policy.ExitSquared
        || RangeSq > Policy.MaxSquared
        || FVector::DistSquaredXY(Body.GetActorLocation(), Row.Location) > FMath::Square(UMythicPopulationSettings::Get().ModularPresentation.TeleportDistanceCm)
        || Row.Outfit.Incarnation != Appearance->GetPublicState().Incarnation || Row.Outfit.Revision != Appearance->GetPublicState().Revision) return false;
    return CanReplaceBody(Body);
}

void UMythicMassHumanoidView::LinkReplacement(const FMythicEntityPresentationInstance& Previous, const FMythicEntityPresentationInstance& Replacement) {
    const int32* Index = RowIndices.Find(Previous);
    if (!Index) return;
    auto& Row = Humanoids.Items[*Index];
    if (IsConfirmed(Previous)) PendingMappings.Add(Replacement, {Previous, GetWorld()->GetTimeSeconds() + UMythicPopulationSettings::Get().ModularPresentation.LeaseSeconds});
    Row.ReplacementInstance = Replacement;
    Row.bNeedsBody = true;
    Humanoids.MarkItemDirty(Row);
    GetOwner()->ForceNetUpdate();
}

void UMythicMassHumanoidView::RemoveVisible(const FMythicEntityPresentationInstance& Instance) {
    if (Humanoids.Items.RemoveAllSwap([&](const auto& Entry) { return Entry.Instance == Instance; }, EAllowShrinking::No)) {
        Confirmed.Remove(Instance);
        IndexRows(Humanoids.Items, RowIndices);
        Humanoids.MarkArrayDirty();
        GetOwner()->ForceNetUpdate();
    }
}

bool UMythicMassHumanoidView::HasDistantVisibleRow(const FMythicEntityPresentationInstance& Instance) const {
    const int32* Index = RowIndices.Find(Instance);
    return Index && Humanoids.Items.IsValidIndex(*Index) && !Humanoids.Items[*Index].bNeedsBody;
}

void UMythicMassHumanoidView::SyncIrisSuppression(const TSet<const AActor*>& DesiredSuppressed) {
    UWorld* World = GetWorld();
    const APlayerController* PC = GetOwner<APlayerController>();
    if (!World || !PC) {
        IrisExclusion.Reset();
        return;
    }
    IrisExclusion.Sync(*World, *PC, DesiredSuppressed);
}

void UMythicMassHumanoidView::ClearIrisSuppression() {
    IrisExclusion.Reset();
}

void UMythicMassHumanoidView::PushRowEvent(
    const FMythicEntityPresentationInstance& Instance, const FMythicMassRowEvent& Event, int32 MaxEvents, bool bRevokeLease) {
    const int32* Index = RowIndices.Find(Instance);
    if (!Index || !Humanoids.Items.IsValidIndex(*Index)) {
        return;
    }
    FMythicMassHumanoidSample& Row = Humanoids.Items[*Index];
    bool bChanged = Row.RowEvents.Push(Event, MaxEvents);
    if (bRevokeLease) {
        Confirmed.Remove(Instance);
        Row.bEmbodied = false;
        Row.bNeedsBody = false;
        Row.SpeedCmS = 0;
        Row.ReplacementInstance = {};
        bChanged = true;
    }
    if (bChanged) {
        Humanoids.MarkItemDirty(Row);
        if (AActor* Owner = GetOwner()) {
            Owner->ForceNetUpdate();
        }
    }
}

bool UMythicMassHumanoidInterestSubsystem::CanReleaseIdleBody(const AMythicNPCCharacter& Body) {
    return CanReplaceBody(Body);
}

void UMythicMassHumanoidInterestSubsystem::RegisterBody(FMassEntityHandle Entity, AMythicNPCCharacter& Body) {
    const auto* Presentation = Body.GetEntityPresentationComponent_Implementation();
    if (!Presentation || !Body.HasAuthority() || !Presentation->GetPublicIdentitySnapshot().IsActive()) return;
    auto& Tracked = Active.FindOrAdd(Entity);
    Tracked = FActive();
    Tracked.Body = &Body;
    Tracked.RegisteredAt = GetWorld()->GetTimeSeconds();
    Tracked.Sample.Instance = Presentation->GetPublicIdentitySnapshot().Instance;
    Tracked.Sample.MotionEpoch = NextMotionEpoch++;
    Tracked.Sample.bEmbodied = true;
    if (auto* Previous = Retained.Find(Entity)) {
        if (Previous->Identity == Presentation->GetAuthorityEntityId() && Previous->BodyTransform.GetLocation().Equals(Body.GetActorLocation(), 1.)) {
            Previous->Sample.ReplacementInstance = Tracked.Sample.Instance;
            Previous->ReplacementStarted = GetWorld()->GetTimeSeconds();
            for (const auto& Pair : Views) {
                if (auto* View = Pair.Value.Get()) View->LinkReplacement(Previous->Sample.Instance, Tracked.Sample.Instance);
            }
        } else {
            Forget(Entity);
        }
    }
}

void UMythicMassHumanoidInterestSubsystem::UnregisterBody(FMassEntityHandle Entity) {
    Active.Remove(Entity);
}

void UMythicMassHumanoidInterestSubsystem::SyncViewSuppression(UMythicMassHumanoidView& View) const {
    const UWorld* World = GetWorld();
    const auto* PC = View.GetOwner<APlayerController>();
    const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
    if (!World || !PC || !Pawn || View.Confirmed.IsEmpty() || World->GetTimeSeconds() > View.LeaseUntil) {
        View.ClearIrisSuppression();
        return;
    }
    const AActor* ViewTarget = PC->GetViewTarget();
    const FVector ViewLocation = Pawn->GetActorLocation();
    TSet<const AActor*> SuppressedBodies;
    for (const auto& Pair : Active) {
        if (const AMythicNPCCharacter* Body = Pair.Value.Body.Get();
            Body && View.ShouldSuppress(*Body, ViewTarget, ViewLocation)) {
            SuppressedBodies.Add(Body);
        }
    }
    View.SyncIrisSuppression(SuppressedBodies);
}

double UMythicMassHumanoidInterestSubsystem::CurrentServerTime() const {
    const UWorld* World = GetWorld();
    const AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    return GameState ? GameState->GetServerWorldTimeSeconds() : (World ? World->GetTimeSeconds() : 0.);
}

bool UMythicMassHumanoidInterestSubsystem::PushSampleEvent(const FMythicEntityPresentationInstance& Instance,
    FMythicMassRowEventChannel& Channel, EMythicMassRowEventKind Kind, uint8 Variant, float DurationSeconds) {
    if (!Instance.IsValid() || Kind <= EMythicMassRowEventKind::None || Kind >= EMythicMassRowEventKind::Count) {
        return false;
    }
    const FMythicMassRowEventTuning& Tuning = UMythicPopulationSettings::Get().RowEvents;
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
            View->PushRowEvent(Instance, Event, Tuning.MaxEventsPerRow, Kind == EMythicMassRowEventKind::Death);
        }
    }
    return true;
}

bool UMythicMassHumanoidInterestSubsystem::RecordRowEvent(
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
    if (FActive* Entry = Active.Find(Entity)) {
        return PushSampleEvent(Entry->Sample.Instance, Entry->Sample.RowEvents, Kind, Variant, DurationSeconds);
    }
    if (FRetained* Entry = Retained.Find(Entity)) {
        return PushSampleEvent(Entry->Sample.Instance, Entry->Sample.RowEvents, Kind, Variant, DurationSeconds);
    }
    return false;
}

bool UMythicMassHumanoidInterestSubsystem::RecordRowEventByInstance(
    const FMythicEntityPresentationInstance& Instance, EMythicMassRowEventKind Kind, uint8 Variant, float DurationSeconds) {
    const UWorld* World = GetWorld();
    if (!World || World->bIsTearingDown || World->GetNetMode() == NM_Client || !Instance.IsValid()) {
        return false;
    }
    for (auto& Pair : Active) {
        if (Pair.Value.Sample.Instance == Instance) {
            return PushSampleEvent(Instance, Pair.Value.Sample.RowEvents, Kind, Variant, DurationSeconds);
        }
    }
    for (auto& Pair : Retained) {
        if (Pair.Value.Sample.Instance == Instance) {
            return PushSampleEvent(Instance, Pair.Value.Sample.RowEvents, Kind, Variant, DurationSeconds);
        }
    }
    const FMythicMassRowEventTuning& Tuning = UMythicPopulationSettings::Get().RowEvents;
    const FMythicMassRowEvent Event{
        NextRowEventSequence++,
        static_cast<float>(CurrentServerTime()),
        FMath::Max(0.f, DurationSeconds),
        Kind,
        Variant};
    bool bPushed = false;
    for (const auto& Pair : Views) {
        if (auto* View = Pair.Value.Get(); View && View->RowIndices.Contains(Instance)) {
            View->PushRowEvent(Instance, Event, Tuning.MaxEventsPerRow, Kind == EMythicMassRowEventKind::Death);
            bPushed = true;
        }
    }
    return bPushed;
}

bool UMythicMassHumanoidInterestSubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const {
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UMythicMassHumanoidInterestSubsystem::Initialize(FSubsystemCollectionBase& Collection) {
    Super::Initialize(Collection);
    if (auto* Signals = Collection.InitializeDependency<UMassSignalSubsystem>()) {
        Signals->GetSignalDelegateByName(MythicMass::Died()).AddWeakLambda(this, [this](FName, TConstArrayView<FMassEntityHandle> Entities) {
            const FMythicMassRowEventTuning& Tuning = UMythicPopulationSettings::Get().RowEvents;
            const double Now = CurrentServerTime();
            const double WorldNow = GetWorld() ? GetWorld()->GetTimeSeconds() : Now;
            for (const auto Entity : Entities) {
                FActive RemovedActive;
                const bool bHadActive = Active.RemoveAndCopyValue(Entity, RemovedActive);
                FRetained RemovedRetained;
                const bool bHadRetained = Retained.RemoveAndCopyValue(Entity, RemovedRetained);
                if (!bHadActive && !bHadRetained) {
                    continue;
                }
                FMythicMassHumanoidSample Sample = bHadActive ? RemovedActive.Sample : RemovedRetained.Sample;
                const FMythicEntityPresentationInstance Instance = Sample.Instance;
                bool bAnyDistant = false;
                for (const auto& Pair : Views) {
                    if (auto* View = Pair.Value.Get()) {
                        if (Tuning.DeathLingerSeconds > 0.f && View->HasDistantVisibleRow(Instance)) {
                            bAnyDistant = true;
                        } else {
                            View->RemoveVisible(Instance);
                        }
                    }
                }
                if (bAnyDistant && Instance.IsValid()) {
                    FDying& Dead = Dying.FindOrAdd(Entity);
                    Dead.Sample = MoveTemp(Sample);
                    Dead.Sample.bEmbodied = false;
                    Dead.Sample.bNeedsBody = false;
                    Dead.Sample.SpeedCmS = 0;
                    Dead.Sample.ReplacementInstance = {};
                    Dead.ExpiresAt = WorldNow + Tuning.DeathLingerSeconds;
                    const FMythicMassRowEvent DeathEvent{
                        NextRowEventSequence++,
                        static_cast<float>(Now),
                        Tuning.Death.LengthSeconds,
                        EMythicMassRowEventKind::Death,
                        0};
                    Dead.Sample.RowEvents.Push(DeathEvent, Tuning.MaxEventsPerRow);
                    for (const auto& Pair : Views) {
                        if (auto* View = Pair.Value.Get(); View && View->HasDistantVisibleRow(Instance)) {
                            View->PushRowEvent(Instance, DeathEvent, Tuning.MaxEventsPerRow, true);
                        }
                    }
                }
            }
        });
    }
}

void UMythicMassHumanoidInterestSubsystem::OnWorldBeginPlay(UWorld& World) {
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_Client) {
        const float SampleInterval = UMythicPopulationSettings::Get().ModularPresentation.RefreshIntervalSeconds;
        World.GetTimerManager().SetTimer(RefreshTimer, this, &ThisClass::Refresh, SampleInterval, true);
    }
}

void UMythicMassHumanoidInterestSubsystem::OnWorldEndPlay(UWorld& World) {
    if (auto* Signals = World.GetSubsystem<UMassSignalSubsystem>()) {
        Signals->GetSignalDelegateByName(MythicMass::Died()).RemoveAll(this);
    }
    World.GetTimerManager().ClearTimer(RefreshTimer);
    Views.Reset();
    Retained.Reset();
    Active.Reset();
    Dying.Reset();
    OwnerOnlyRows = 0;
    NearReturningCount = 0;
    NextRowEventSequence = 1;
    Super::OnWorldEndPlay(World);
}

void UMythicMassHumanoidInterestSubsystem::Remember(FMassEntityHandle Entity, AMythicNPCCharacter& Body) {
    UWorld& World = *GetWorld();
    const int32 Capacity = UMythicPopulationSettings::Get().RetainedLimit();
    if (!Capacity || World.bIsTearingDown || !Body.HasAuthority() || Body.IsHidden() || !Body.LifeComponent || Body.LifeComponent->IsDead()) {
        return;
    }
    const auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto* Grid = Living ? Living->GetTerritoryGrid() : nullptr;
    const auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    const auto* Identity = Mass && Mass->GetEntityManager().IsEntityValid(Entity)
        ? Mass->GetEntityManager().GetFragmentDataPtr<FMythicIdentityFragment>(Entity) : nullptr;
    const auto* Presentation = Body.GetEntityPresentationComponent_Implementation();
    const auto* Appearance = Body.GetAmbientAppearanceRenderer();
    const auto* Movement = Body.GetCharacterMovement();
    auto* Floor = Cast<UPrimitiveComponent>(Body.GetMovementBaseObject());
    if (!Identity || !Grid || !Presentation || !Presentation->GetPublicIdentitySnapshot().IsActive()
        || Presentation->GetAuthorityEntityId() != Identity->GetEntityId() || Mass->GetEntityManager().DoesEntityHaveElement<FMythicDeadTag>(Entity)
        || !Appearance || !Appearance->GetPublicState().Incarnation.IsValid() || Appearance->GetPublicState().Frame.IsNone()
        || !Floor || Floor->Mobility != EComponentMobility::Static || !Movement || !Movement->IsMovingOnGround()
        || !Body.GetMesh() || Body.GetMesh()->IsSimulatingPhysics() || Grid->WorldToCell(Body.GetActorLocation()) != Identity->Cell) {
        return;
    }
    const FTransform Transform = Body.GetMesh()->GetComponentTransform();
    if (!Transform.IsValid() || Transform.GetScale3D().GetMin() <= 0.) {
        return;
    }
    Forget(Entity);
    if (Retained.Num() >= Capacity) {
        const auto* Oldest = Algo::MinElementBy(Retained, [](const auto& Entry) { return Entry.Value.ReleasedAt; });
        const FMassEntityHandle Evicted = Oldest->Key;
        Forget(Evicted);
    }
    FRetained& Entry = Retained.Add(Entity);
    Entry.Identity = Identity->GetEntityId();
    Entry.Cell = Identity->Cell;
    Entry.Floor = Floor;
    Entry.FloorTransform = Floor->GetComponentTransform();
    Entry.BodyTransform = Body.GetActorTransform();
    Entry.ReleasedAt = World.GetTimeSeconds();
    Entry.Sample.Instance = Presentation->GetPublicIdentitySnapshot().Instance;
    const auto* Prior = Active.Find(Entity);
    Entry.Sample.MotionEpoch = Prior ? Prior->Sample.MotionEpoch : NextMotionEpoch++;
    Entry.Sample.Location = Transform.GetLocation();
    Entry.Sample.Rotation = Transform.Rotator();
    Entry.Sample.Scale = FVector3f(Transform.GetScale3D());
    Entry.Sample.Outfit = Appearance->GetPublicState();
}

bool UMythicMassHumanoidInterestSubsystem::GetRestingPlacement(FMassEntityHandle Entity, const FMythicEntityId& Identity,
    FMythicCellCoord Cell, FTransform& Out) const {
    const FRetained* Entry = Retained.Find(Entity);
    const auto* Floor = Entry ? Entry->Floor.Get() : nullptr;
    if (!Floor || !Floor->IsRegistered() || Floor->Mobility != EComponentMobility::Static || !Floor->GetComponentTransform().Equals(Entry->FloorTransform)
        || Entry->Identity != Identity || Entry->Cell != Cell) {
        return false;
    }
    Out = Entry->BodyTransform;
    return true;
}

bool UMythicMassHumanoidInterestSubsystem::IsRestingRepresentationConfirmed(FMassEntityHandle Entity, const FMythicEntityId& Id,
    FMythicCellCoord Cell, const FVector& CapsuleCenter, const APlayerController& Viewer, const AMythicNPCCharacter* PreparedBody) const {
    const UWorld* World = GetWorld();
    const auto* View = Views.FindRef(&Viewer).Get();
    FTransform Grounded;
    if (Viewer.GetWorld() != World || World->GetNetMode() == NM_Client || !View || !GetRestingPlacement(Entity, Id, Cell, Grounded)
        || !Grounded.GetLocation().Equals(CapsuleCenter, 1.)) return false;
    const auto& Sample = Retained.FindChecked(Entity).Sample;
    const auto* Ack = View->Confirmed.Find(Sample.Instance);
    if (!Ack || Sample.ReplacementInstance.IsValid() || !View->IsConfirmed(Sample.Instance) || *Ack != FMythicMassHumanoidAck::FromSample(Sample)) return false;
    const auto* Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    const auto* Registry = Living ? Living->GetPersistentNPCRegistry() : nullptr;
    const auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    const auto* Identity = Mass && Mass->GetEntityManager().IsEntityValid(Entity) ? Mass->GetEntityManager().GetFragmentDataPtr<FMythicIdentityFragment>(Entity) : nullptr;
    if (!Identity || Identity->GetEntityId() != Id || Identity->Cell != Cell || !Registry || !Registry->ContainsEntityIdentity(Id)) return false;
    if (!PreparedBody) return true;
    const auto* Renderer = PreparedBody->GetAmbientAppearanceRenderer();
    return Renderer && Renderer->GetPublicState().Incarnation.IsValid() && Sample.Outfit.SameLook(Renderer->GetPublicState());
}

void UMythicMassHumanoidInterestSubsystem::Forget(FMassEntityHandle Entity) {
    FRetained Previous;
    if (!Retained.RemoveAndCopyValue(Entity, Previous)) {
        return;
    }
    for (const auto& Pair : Views) {
        if (auto* View = Pair.Value.Get()) View->RemoveVisible(Previous.Sample.Instance);
    }
}

void UMythicMassHumanoidInterestSubsystem::Refresh() {
    NearReturningCount = 0;
    if (Retained.IsEmpty() && Active.IsEmpty() && Dying.IsEmpty() && !OwnerOnlyRows) {
        return;
    }
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassHumanoid_Interest);
    UWorld& World = *GetWorld();
    const auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    const double Now = World.GetTimeSeconds();
    const float ServerNow = static_cast<float>(CurrentServerTime());
    const FMythicMassRowEventTuning& RowEventTuning = UMythicPopulationSettings::Get().RowEvents;
    if (!Living || !Mass) {
        Retained.Reset();
        Active.Reset();
        Dying.Reset();
    } else {
        const auto& Manager = Mass->GetEntityManager();
        const auto* Party = World.GetSubsystem<UMythicPartySubsystem>();
        const auto* Decisions = World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
        for (auto It = Active.CreateIterator(); It; ++It) {
            FActive& Entry = It.Value();
            auto* Body = Entry.Body.Get();
            const auto* Identity = Manager.IsEntityValid(It.Key()) ? Manager.GetFragmentDataPtr<FMythicIdentityFragment>(It.Key()) : nullptr;
            const auto* Presentation = Body ? Body->GetEntityPresentationComponent_Implementation() : nullptr;
            if (!Identity || !Presentation || Living->FindEmbodiedActor(It.Key()) != Body || Presentation->GetAuthorityEntityId() != Identity->GetEntityId()
                || Presentation->GetPublicIdentitySnapshot().Instance != Entry.Sample.Instance) {
                It.RemoveCurrent();
                continue;
            }
            const auto* Appearance = Body->GetAmbientAppearanceRenderer();
            if (!Appearance || !Appearance->GetPublicState().Incarnation.IsValid() || Appearance->GetPublicState().Parts.IsEmpty() || !Body->GetMesh()) {
                Entry.bEligible = false;
                continue;
            }
            auto& Sample = Entry.Sample;
            const FTransform& Transform = Body->GetMesh()->GetComponentTransform();
            if (!Transform.IsValid()) {
                Entry.bEligible = false;
                continue;
            }
            const uint16 Speed = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt32(Body->GetVelocity().Size2D()), 0, 65535));
            if (Entry.bSampled && FVector::DistSquared(Sample.Location, Transform.GetLocation()) > FMath::Square(UMythicPopulationSettings::Get().ModularPresentation.TeleportDistanceCm)) {
                Sample.MotionEpoch = NextMotionEpoch++;
                Sample.LastBraceServerTime = -1.f;
                Sample.RowEvents.Reset();
                Entry.RegisteredAt = Now;
            } else {
                if (Body->GetLastLandedTime() >= Entry.RegisteredAt)
                    Sample.LastBraceServerTime = FMath::Max(Sample.LastBraceServerTime, float(Body->GetLastLandedTime()));
                const auto* Movement = Body->GetCharacterMovement();
                if (Entry.bSampled && Movement && Movement->IsMovingOnGround() && Sample.IsHardStop(Sample.SpeedCmS, Speed))
                    Sample.LastBraceServerTime = Now;
                Sample.RowEvents.PruneExpired(ServerNow, RowEventTuning.EventRetentionSeconds, RowEventTuning.DeathLingerSeconds);
            }
            Entry.bSampled = true;
            Entry.bEligible = CanReplaceBody(*Body) && !(Party && Party->IsCompanionEntity(It.Key()));
            Sample.Location = Transform.GetLocation();
            Sample.Rotation = Transform.Rotator();
            Sample.Scale = FVector3f(Transform.GetScale3D());
            Sample.SpeedCmS = Speed;
            Sample.bEngaged = Decisions && Decisions->GetEngagements().Holds(Identity->GetEntityId());
            const auto& Outfit = Appearance->GetPublicState();
            if (Outfit.Revision != Sample.Outfit.Revision || Outfit.Incarnation != Sample.Outfit.Incarnation) Sample.Outfit = Outfit;
        }
        for (auto It = Retained.CreateIterator(); It; ++It) {
            const auto* Identity = Manager.IsEntityValid(It.Key()) ? Manager.GetFragmentDataPtr<FMythicIdentityFragment>(It.Key()) : nullptr;
            FTransform Placement;
            if (!Identity || !GetRestingPlacement(It.Key(), Identity->GetEntityId(), Identity->Cell, Placement)
                || (Living->FindEmbodiedActor(It.Key()) && !It.Value().Sample.ReplacementInstance.IsValid())) {
                It.RemoveCurrent();
            } else {
                It.Value().Sample.bEngaged = Decisions && Decisions->GetEngagements().Holds(Identity->GetEntityId());
                It.Value().Sample.RowEvents.PruneExpired(ServerNow, RowEventTuning.EventRetentionSeconds, RowEventTuning.DeathLingerSeconds);
            }
        }
        for (auto It = Dying.CreateIterator(); It; ++It) {
            if (Now >= It.Value().ExpiresAt) {
                const FMythicEntityPresentationInstance ExpiredInstance = It.Value().Sample.Instance;
                It.RemoveCurrent();
                for (const auto& Pair : Views) {
                    if (auto* View = Pair.Value.Get()) View->RemoveVisible(ExpiredInstance);
                }
            }
        }
    }
    const auto Policy = UMythicPopulationSettings::Get().ModularView();
    const auto* Grid = Living ? Living->GetTerritoryGrid() : nullptr;
    TArray<FMassEntityHandle,TInlineAllocator<FMythicResidentAdmission::MaxReturningSlots>> NearReturning;
    PendingReplacements.Reset();
    OwnerOnlyRows = 0;
    TSet<const AActor*> SuppressedBodies;
    for (const auto& Viewer : FMythicMassViewers::Read(World).All()) {
        const auto* PC = Viewer.Controller.Get();
        auto* View = Views.FindRef(PC).Get();
        if (!PC || !View) continue;
        NeedsBody.Reset();
        SuppressedBodies.Reset();
        if (Viewer.bTracksBody) {
            const FVector Observer = Viewer.Location;
            for (const auto& Pair : Retained) {
                const auto& Sample = Pair.Value.Sample;
                if (Grid && !Sample.ReplacementInstance.IsValid() && NearReturning.Num() < FMythicResidentAdmission::MaxReturningSlots
                    && FMythicResidentAdmission::IsNear(FVector::DistSquaredXY(Observer, Pair.Value.BodyTransform.GetLocation()), Grid->GetCellSize())) {
                    NearReturning.AddUnique(Pair.Key);
                }
                const double DistSq = FVector::DistSquared(Observer, Sample.Location);
                if (Sample.ReplacementInstance.IsValid()) {
                    const double LeaseSeconds = UMythicPopulationSettings::Get().ModularPresentation.LeaseSeconds;
                    if (DistSq <= Policy.MaxSquared && View->RowIndices.Contains(Sample.Instance) && !View->IsConfirmed(Sample.ReplacementInstance)
                        && (View->IsConfirmed(Sample.Instance) || Now - Pair.Value.ReplacementStarted < LeaseSeconds)) {
                        Ranked.Add({&Sample, DistSq, true});
                        PendingReplacements.Add(Sample.Instance);
                    }
                } else if (DistSq <= Policy.MaxSquared) {
                    Ranked.Add({&Sample, DistSq, DistSq < Policy.ExitSquared});
                }
            }
            const AActor* ViewTarget = Viewer.ViewTarget.Get();
            for (const auto& Pair : Active) {
                const auto& Entry = Pair.Value;
                if (!Entry.bSampled) continue;
                const auto& Sample = Entry.Sample;
                if (const auto* Old = Retained.Find(Pair.Key); Old && View->RowIndices.Contains(Old->Sample.Instance)
                    && !View->RowIndices.Contains(Sample.Instance) && !View->HasAcknowledgedReplacement(Old->Sample.Instance, Sample.Instance)) continue;
                const double DistSq = FVector::DistSquared(Observer, Sample.Location);
                const bool bConfirmed = View->IsConfirmed(Sample.Instance);
                const auto* Body = Entry.Body.Get();
                const bool bViewerAllows = Body && ViewerAllowsMass(*PC, ViewTarget, *Body);
                const float MinimumSquared = Policy.NearestSquared(bConfirmed);
                if (bViewerAllows && Entry.bEligible && DistSq >= MinimumSquared && DistSq <= Policy.MaxSquared) {
                    Ranked.Add({&Sample, DistSq, false});
                } else if (bConfirmed && DistSq <= Policy.MaxSquared) {
                    Ranked.Add({&Sample, DistSq, true});
                }
            }
            for (const auto& Pair : Dying) {
                const auto& Sample = Pair.Value.Sample;
                const double DistSq = FVector::DistSquared(Observer, Sample.Location);
                if (DistSq >= Policy.ExitSquared && DistSq <= Policy.MaxSquared) {
                    Ranked.Add({&Sample, DistSq, false});
                }
            }
            Ranked.Sort([](const FSelection& A, const FSelection& B) {
                if (A.bNeedsBody != B.bNeedsBody) return A.bNeedsBody;
                if (A.Sample->bEngaged != B.Sample->bEngaged) return A.Sample->bEngaged;
                if (A.DistanceSquared != B.DistanceSquared) return A.DistanceSquared < B.DistanceSquared;
                return GetTypeHash(A.Sample->Instance) < GetTypeHash(B.Sample->Instance);
            });
            const int32 Count = FMath::Min(Ranked.Num(), Policy.Limit);
            Selected.Reserve(Count);
            for (int32 Index = 0; Index < Count; ++Index) {
                const auto& Row = Ranked[Index];
                Selected.Add(Row.Sample);
                if (Row.bNeedsBody) NeedsBody.Add(Row.Sample->Instance);
            }
            if (!View->Confirmed.IsEmpty()) {
                for (const auto& Pair : Active) {
                    if (const AMythicNPCCharacter* Body = Pair.Value.Body.Get();
                        Body && View->ShouldSuppress(*Body, ViewTarget, Observer)) {
                        SuppressedBodies.Add(Body);
                    }
                }
            }
        }
        View->SetVisible(Selected, NeedsBody);
        View->SyncIrisSuppression(SuppressedBodies);
        OwnerOnlyRows += Selected.Num();
        Selected.Reset();
        Ranked.Reset();
    }
    NearReturningCount = NearReturning.Num();
    for (auto It = Retained.CreateIterator(); It; ++It) {
        const auto& Sample = It.Value().Sample;
        if (Sample.ReplacementInstance.IsValid() && !PendingReplacements.Contains(Sample.Instance)) It.RemoveCurrent();
    }
    TRACE_COUNTER_SET(MythicHumanoidResting, Retained.Num());
    TRACE_COUNTER_SET(MythicHumanoidRows, OwnerOnlyRows);
}
