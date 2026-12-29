#include "Input/MythicCombatUtilityComponent.h"
#include "Input/MythicControlsSettings.h"
#include "Player/MythicAbilityIntentComponent.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Interaction/Attention/MythicEntityAttentionSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityPresentationView.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "AI/Party/PartySubsystem.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameViewportClient.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "Replication/MythicNpcReplication.h"
#include "MassEntitySubsystem.h"
#include "MassEntityManager.h"
#include "MassEntityView.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Settings/MythicCombatSettings.h"
#include "SceneView.h"
#include "CoreGlobals.h"
#include "Core/CameraOperation.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraSystemEvaluator.h"
#include "Core/RootCameraNode.h"
#include "Core/CameraRigEvaluationInfo.h"
#include "Core/CameraEvaluationContext.h"
#include "Core/CameraNodeEvaluatorHierarchy.h"
#include "GameFramework/IGameplayCameraSystemHost.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Widgets/SViewport.h"
#include "UI/Settings/MythicUserSettings.h"

namespace {
struct FLockCandidate {
    FMythicEntityPresentationInstance Instance;
    AActor* Actor;
    FVector Center;
    double Score;
    double Distance;

    bool operator<(const FLockCandidate& Other) const {
        if (Score != Other.Score) return Score < Other.Score;
        if (Distance != Other.Distance) return Distance < Other.Distance;
        return Instance.EmbodimentGeneration < Other.Instance.EmbodimentGeneration;
    }
};

bool ValidPolicy(const UMythicCombatUtilityComponent& C) {
    return FMath::IsFinite(C.LockAcquireRange) && C.LockAcquireRange>=100 && C.LockAcquireRange<=3000
        && FMath::IsFinite(C.LockMaintainRange) && C.LockMaintainRange>=C.LockAcquireRange && C.LockMaintainRange<=4000
        && FMath::IsFinite(C.LockAcquireDegrees) && C.LockAcquireDegrees>0 && C.LockAcquireDegrees<=30
        && FMath::IsFinite(C.LockCursorRadius) && C.LockCursorRadius>0 && C.LockCursorRadius<=500
        && FMath::IsFinite(C.LockLineOfSightGrace) && C.LockLineOfSightGrace>=0 && C.LockLineOfSightGrace<=1
        && FMath::IsFinite(C.PingRange) && C.PingRange>=100 && C.PingRange<=10000
        && FMath::IsFinite(C.PingLifetime) && C.PingLifetime>=1 && C.PingLifetime<=8;
}
bool IsLocalOnScreen(const AMythicPlayerController* PC,const FVector& Point) {
    const auto* LP=PC ? PC->GetLocalPlayer() : nullptr;
    if (!LP || !LP->ViewportClient || !LP->ViewportClient->Viewport) return false;
    FSceneViewProjectionData Projection;
    if (!LP->GetProjectionData(LP->ViewportClient->Viewport,Projection)) return false;
    FVector2D Pixel;
    if (!PC->ProjectWorldLocationToScreen(Point,Pixel,false) || Pixel.ContainsNaN()) return false;
    const auto Rect=Projection.GetConstrainedViewRect();
    return Pixel.X>=Rect.Min.X && Pixel.X<Rect.Max.X && Pixel.Y>=Rect.Min.Y && Pixel.Y<Rect.Max.Y;
}
}

UMythicCombatUtilityComponent::UMythicCombatUtilityComponent() {
    SetIsReplicatedByDefault(true);
    PrimaryComponentTick.bCanEverTick=true;
    PrimaryComponentTick.bStartWithTickEnabled=false;
    PrimaryComponentTick.TickInterval=0.1f;
}
AMythicPlayerController* UMythicCombatUtilityComponent::Controller() const { return Cast<AMythicPlayerController>(GetOwner()); }
double UMythicCombatUtilityComponent::ServerTime() const {
    const auto* World=GetWorld();
    const auto* State=World ? World->GetGameState() : nullptr;
    return State ? State->GetServerWorldTimeSeconds() : World ? World->GetTimeSeconds() : 0;
}
void UMythicCombatUtilityComponent::BeginPlay() {
    Super::BeginPlay();
    if (!Controller() || !GetWorld()) return;
    const auto* Policy=GetDefault<UMythicControlsSettings>();
    LockAcquireRange=Policy->LockRange; LockMaintainRange=Policy->LockBreakRange; LockAcquireDegrees=Policy->LockAngleDegrees;
    LockCursorRadius=Policy->LockCursorRadius; LockLineOfSightGrace=Policy->LockOcclusionGrace;
    PingRange=Policy->PingRange; PingLifetime=Policy->PingLifetime;
    BoundRegistry=GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
    if (BoundRegistry.IsValid()) RegistryHandle=BoundRegistry->OnPresentationUnregistered.AddUObject(this,&ThisClass::HandleUnregistered);
    if (Controller()->HasAuthority()) {
        SenderToken = FGuid::NewGuid();
        BoundParties=GetWorld()->GetSubsystem<UMythicPartySubsystem>();
        if (BoundParties.IsValid()) PartnersHandle=BoundParties->OnPartnersChanged.AddUObject(this,&ThisClass::HandlePartnersChanged);
    }
    if (Controller()->IsLocalController()) OwnerHandle=Controller()->OnLocalGameplayOwnerChanged.AddUObject(this,&ThisClass::ResetLocalUtilityState);
}
void UMythicCombatUtilityComponent::EndPlay(const EEndPlayReason::Type Reason) {
    bStopping=true;
    if (auto* PC=Controller()) {
        if (PC->HasAuthority()) AuthorityEndUtilitySession();
        PC->OnLocalGameplayOwnerChanged.Remove(OwnerHandle);
    }
    if (BoundRegistry.IsValid()) BoundRegistry->OnPresentationUnregistered.Remove(RegistryHandle);
    if (BoundParties.IsValid()) BoundParties->OnPartnersChanged.Remove(PartnersHandle);
    ApplyLocalLock({}); LocalPings.Reset(); Recipients.Reset();
    OnUtilityProjectionChanged.Broadcast(); // Clears passive HUD projection before component teardown.
    Super::EndPlay(Reason);
}
const UMythicLifeComponent* UMythicCombatUtilityComponent::OwnerLife() const {
    const auto* PC = Controller();
    const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
    if (!IsValid(Pawn) || Pawn->IsActorBeingDestroyed() || Pawn->GetWorld() != GetWorld()) return nullptr;
    const auto* Life = UMythicLifeComponent::FindHealthComponent(Pawn);
    return Life && Life->IsInitialized() && !Life->IsDead() ? Life : nullptr;
}
bool UMythicCombatUtilityComponent::HasLiveOwner() const {
    const auto* Life = OwnerLife();
    return Life && !Life->IsDowned() && FMath::IsFinite(Life->GetHealth()) && Life->GetHealth() > 0;
}
bool UMythicCombatUtilityComponent::CanSendPing(double Deadline) const {
    if (Deadline == 0.) return HasLiveOwner();
    const auto* Life = OwnerLife();
    return Life && Life->IsDowned() && Life->GetLifeState().BleedOutAt == Deadline;
}
UMythicEntityPresentationComponent* UMythicCombatUtilityComponent::ResolvePublic(const FMythicEntityPresentationInstance& Instance) const {
    auto* Registry=GetWorld() ? GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>() : nullptr;
    auto* Component=Registry ? Registry->ResolvePresentationComponent(Instance) : nullptr;
    auto* Actor=Component ? Component->GetOwner() : nullptr;
    return IsValid(Component) && Component->RepresentsInstance(Instance) && IsValid(Actor) && !Actor->IsActorBeingDestroyed()
        && Actor->GetWorld()==GetWorld() && !Actor->IsHidden() ? Component : nullptr;
}
bool UMythicCombatUtilityComponent::ResolveAuthoritySubject(const FMythicEntityPresentationInstance& Instance,AActor*& Actor) const {
    Actor=nullptr;
    if (!Controller() || !Controller()->HasAuthority()) return false;
    auto* Component=ResolvePublic(Instance); if (!Component) return false;
    auto* Registry=GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
    FMythicEntityId Identity;
    if (!Registry || !Registry->ResolveAuthorityEntity(Instance,Identity) || Identity!=Component->GetAuthorityEntityId()) return false;
    Actor = Component->GetOwner();
    return Identity.GetDomain() != EMythicEntityDomain::LivingWorld;
}
bool UMythicCombatUtilityComponent::HasSight(const AMythicPlayerController* Viewer,AActor* Subject,const FVector& Point,bool bRequireLocalView) const {
    APawn* Pawn=Viewer ? Viewer->GetPawn() : nullptr;
    if (!Pawn || !GetWorld() || Point.ContainsNaN() || Viewer->GetWorld()!=GetWorld()) return false;
    FVector Eye; FRotator Rotation; Pawn->GetActorEyesViewPoint(Eye,Rotation);
    if (Eye.ContainsNaN()) return false;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(MythicUtilitySight),false,Pawn); FHitResult Hit;
    const bool bBlocked=GetWorld()->LineTraceSingleByChannel(Hit,Eye,Point,ECC_Visibility,Params);
    if (bBlocked && (!Subject || Hit.GetActor()!=Subject) && FVector::DistSquared(Hit.ImpactPoint,Point)>FMath::Square(25.0f)) return false;
    if (bRequireLocalView && Viewer->IsLocalController()) {
        FVector Camera; FRotator View; Viewer->GetPlayerViewPoint(Camera,View);
        if (Camera.ContainsNaN() || !IsLocalOnScreen(Viewer,Point)) return false;
        if (GetWorld()->LineTraceSingleByChannel(Hit,Camera,Point,ECC_Visibility,Params)
            && (!Subject || Hit.GetActor()!=Subject) && FVector::DistSquared(Hit.ImpactPoint,Point)>FMath::Square(25.0f)) return false;
    }
    return true;
}
bool UMythicCombatUtilityComponent::IsAuthorityHostile(AActor* Target) const {
    const auto* PC=Controller(); APawn* Source=PC ? PC->GetPawn() : nullptr;
    if (!PC || !PC->HasAuthority() || !Source || Target==Source) return false;
    auto* ASC=UMythicCombatComponent::Find(Target);
    auto* Life=UMythicLifeComponent::FindHealthComponent(Target);
    if (!ASC || ASC->GetAvatarActor()!=Target || !Life || !Life->IsInitialized() || Life->IsDead() || Life->IsDowned()
        || !ASC || !FMath::IsFinite(ASC->GetHealth()) || ASC->GetHealth()<=0) return false;
    return UMythicCombatRelationshipLibrary::CanHarm(Source, Target)
        && UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(Source, Target);
}
bool UMythicCombatUtilityComponent::CaptureAim(float Range, FVector& Eye, FVector& Direction, bool& bWorldCursor,
    FVector& Point, FMythicEntityPresentationInstance* Contact) const {
    Eye=Direction=Point=FVector::ZeroVector; bWorldCursor=false;
    auto* PC=Controller(); auto* Intent=PC ? PC->AbilityIntentComponent.Get() : nullptr;
    if (!PC || !PC->IsLocalController() || PC->IsGameplayAbilityInputBlocked() || !HasLiveOwner() || !Intent) return false;
    FVector2D Pixel; bool Hardware=false;
    if (!Intent->GetReticleViewportPixel(Pixel,Hardware)) return false;
    FVector Camera,Ray;
    if (!PC->DeprojectScreenPositionToWorld(Pixel.X,Pixel.Y,Camera,Ray) || Camera.ContainsNaN() || Ray.ContainsNaN()) return false;
    FRotator Rotation; PC->GetPawn()->GetActorEyesViewPoint(Eye,Rotation);
    Ray=Ray.GetSafeNormal(); if (Ray.IsNearlyZero() || Eye.ContainsNaN() || FVector::DistSquared(Camera,Eye)>FMath::Square(10000.0f)) return false;
    const FVector End=Camera+Ray*FMath::Min(20000.0,Range+FVector::Distance(Camera,Eye));
    FCollisionQueryParams Params(SCENE_QUERY_STAT(MythicUtilityAim),false,PC->GetPawn()); FHitResult Hit;
    Point=GetWorld()->LineTraceSingleByChannel(Hit,Camera,End,ECC_Visibility,Params) ? Hit.ImpactPoint : End;
    if (Contact) {
        const auto* Npcs = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
        if (Npcs && Npcs->HasVisibleContact(Eye, Camera, Ray, FVector::Distance(Camera, Point), Contact)) {
            FTargetPoint HitNpc;
            if (!GetTargetPoint(*Contact, false, HitNpc, EUse::Ping)) return false;
            Point = HitNpc.Center;
        }
    }
    const FVector Delta=Point-Eye;
    if (Point.ContainsNaN() || Delta.IsNearlyZero() || FVector::DotProduct(Delta,Ray)<=0) return false;
    Direction=Delta.GetSafeNormal();
    bWorldCursor=Intent->GetSelectedCameraMode().AbilityAimPolicy==EMythicAbilityAimPolicy::WorldCursor;
    return true;
}
bool UMythicCombatUtilityComponent::GetTargetPoint(const FMythicEntityPresentationInstance& Instance,
    bool bAuthority, FTargetPoint& Out, EUse Use) const {
    const auto* PC = Controller();
    auto* World = GetWorld();
    if (!PC || !World || !Instance.IsValid() || !PC->GetPawn() || (bAuthority && !PC->HasAuthority())) return false;
    Out = {};
    const auto* Npcs = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto Entity = Npcs ? Npcs->Resolve(Instance) : FMassEntityHandle{};
    if (!Entity.IsSet()) {
        if (bAuthority) {
            if (!ResolveAuthoritySubject(Instance, Out.Actor) || (Use == EUse::Lock && !IsAuthorityHostile(Out.Actor))) return false;
        } else {
            const auto* Public = ResolvePublic(Instance);
            if (!Public || Public->GetPublicHealthFraction() <= 0.f || !Public->GetPublicVitalitySnapshot().IsCurrentFor(Instance)) return false;
            Out.Actor = Public->GetOwner();
        }
        Out.Center = Out.Actor->GetTargetLocation(PC->GetPawn());
        return !Out.Center.ContainsNaN();
    }

    const auto* View = Npcs->Find(Entity);
    if (!View || !View->Frame.Vitality || !View->Frame.ContactRadius) return false;
    if (!bAuthority) {
        if (!FMythicEntityPresentationView(World, Instance).IsVisible()) return false;
        Out.Center = View->ContactAt(UMythicClockSubsystem::Now(*World)).Center;
        return !Out.Center.ContainsNaN();
    }

    // A client can nominate only the public incarnation. Validate the live identity without borrowing an ASC.
    const auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    const auto* Registry = World->GetSubsystem<UMythicEntityPresentationRegistry>();
    FMythicEntityId Id;
    if (!Mass || !Registry || !Registry->ResolveAuthorityEntity(Instance, Id)) return false;
    const auto& Manager = Mass->GetEntityManager();
    const auto Row = FMassEntityView::TryMakeView(Manager, Entity);
    if (!Row.IsSet() || Row.HasTag<FMythicDeadTag>()) return false;
    const auto* Identity = Row.GetFragmentDataPtr<FMythicIdentityFragment>();
    if (!Identity || Identity->GetEntityId() != Id) return false;
    if (Use == EUse::Lock) {
        const auto Source = UMythicCombatRelationshipLibrary::ResolveEntityId(PC->GetPawn());
        if (!UMythicCombatRelationshipLibrary::CanHarm(World, Source, Id)
            || !UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(World, Source, Id)) return false;
    }
    const auto Capsule = FMythicCombatCapsule::ResolveForMassEntity(Manager, Entity, GetDefault<UMythicCombatSettings>()->CombatQuery);
    Out.Center = Capsule.Center;
    return Capsule.IsValid();
}

bool UMythicCombatUtilityComponent::FitsAim(const FVector& Target, const FVector& Eye, const FVector& Direction,
                                            bool bWorldCursor, double& Score) const {
    Score=DBL_MAX;
    if (Target.ContainsNaN()) return false;
    if (bWorldCursor) {
        // Raw pixels from the same local viewport: this is not a world-centimeter radius.
        // Authority nominations are validated separately below, without pretending to have a client viewport.
        const auto* PC=Controller(); auto* Intent=PC ? PC->AbilityIntentComponent.Get() : nullptr;
        FVector2D Cursor,Projected; bool Hardware=false;
        if (!PC || !PC->IsLocalController() || !Intent || !Intent->GetReticleViewportPixel(Cursor,Hardware)
            || !PC->ProjectWorldLocationToScreen(Target,Projected,false)
            || Cursor.ContainsNaN() || Projected.ContainsNaN()) return false;
        Score=FVector2D::DistSquared(Projected,Cursor);
        return Score<=FMath::Square(LockCursorRadius);
    }
    const FVector Delta=Target-Eye;
    const double Dot=FVector::DotProduct(Delta.GetSafeNormal(),Direction);
    Score=1.0-Dot;
    return !Delta.IsNearlyZero() && Dot>=FMath::Cos(FMath::DegreesToRadians(LockAcquireDegrees));
}
bool UMythicCombatUtilityComponent::ToggleTargetLock() {
    auto* PC=Controller();
    if (!PC || !PC->IsLocalController() || PC->IsGameplayAbilityInputBlocked() || !ValidPolicy(*this) || LocalLockRequest==MAX_uint32) return false;
    if (LocalLock.IsValid() || bLockRequestPending) { ClearTargetLock(); return true; }
    FVector Eye,Direction,Point; bool WorldCursor=false;
    if (!CaptureAim(LockAcquireRange,Eye,Direction,WorldCursor,Point)) return false;
    APawn* Pawn = PC->GetPawn();
    const int32 RequestLimit = GetDefault<UMythicControlsSettings>()->LockCandidatesPerRequest;
    if (!Pawn || RequestLimit <= 0) return false;
    const FVector Origin = Pawn->GetActorLocation();
    const double RangeSquared = FMath::Square(LockAcquireRange);
    TArray<FLockCandidate> Ranked;
    TSet<FMythicEntityPresentationInstance> Seen;
    auto Nominate = [&](const FMythicEntityPresentationInstance& Instance) {
        bool bDuplicate;
        Seen.Add(Instance, &bDuplicate);
        if (bDuplicate) return;
        FTargetPoint Aim;
        if (!GetTargetPoint(Instance, false, Aim)) return;
        const double Distance = FVector::DistSquared(Origin, Aim.Center);
        double Score;
        if (Distance > RangeSquared || !FitsAim(Aim.Center, Eye, Direction, WorldCursor, Score)) return;
        Ranked.Add({Instance, Aim.Actor, Aim.Center, Score, Distance});
    };

    TArray<FOverlapResult> Overlaps;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(MythicLocalLockCandidates), false, Pawn);
    GetWorld()->OverlapMultiByObjectType(Overlaps, Origin, FQuat::Identity,
        FCollisionObjectQueryParams(ECC_Pawn), FCollisionShape::MakeSphere(LockAcquireRange), Params);
    for (const auto& Hit : Overlaps) {
        auto* Actor = Hit.GetActor();
        if (!IsValid(Actor) || Actor == Pawn) continue;
        if (const auto* Presentation = Actor->FindComponentByClass<UMythicEntityPresentationComponent>())
            Nominate(Presentation->GetPresentationInstance());
    }
    if (const auto* Npcs = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>()) {
        for (const auto& [Entity, View] : Npcs->GetViews()) {
            if (FVector::DistSquaredXY(Origin, View.Frame.Motion.Location) <= RangeSquared)
                Nominate(View.Frame.Instance);
        }
    }
    Ranked.Sort();
    TArray<FMythicEntityPresentationInstance> Visible;
    for (const auto& Candidate : Ranked) {
        if (HasSight(PC, Candidate.Actor, Candidate.Center)) Visible.Add(Candidate.Instance);
        if (Visible.Num() == RequestLimit) break;
    }
    if (Visible.IsEmpty()) return false;
    ++LocalLockRequest; bLockRequestPending=true;
    ServerRequestLock(LocalLockRequest,true,Direction,WorldCursor,Point,Visible); return true;
}
void UMythicCombatUtilityComponent::ClearTargetLock() {
    auto* PC=Controller(); if (!PC || !PC->IsLocalController()) return;
    ApplyLocalLock({}); bLockRequestPending=false;
    if (!bStopping && LocalLockRequest!=MAX_uint32) ServerRequestLock(++LocalLockRequest,false,FVector::ForwardVector,false,FVector::ZeroVector,{});
}
void UMythicCombatUtilityComponent::ResetLocalUtilityState() { ClearTargetLock(); }
void UMythicCombatUtilityComponent::ServerRequestLock_Implementation(uint32 RequestId, bool bAcquire,
    FVector_NetQuantizeNormal Direction, bool bWorldCursor, FVector_NetQuantize Point,
    const TArray<FMythicEntityPresentationInstance>& VisibleCandidates) {
    auto* PC=Controller();
    if (!PC || !PC->HasAuthority() || RequestId==0 || RequestId<=AuthorityLockRequest) return;
    AuthorityLockRequest=RequestId; AuthorityLock.Reset();
    if (!bAcquire || !ValidPolicy(*this) || !HasLiveOwner() || !IsRecipientAllowed(PC)
        || VisibleCandidates.IsEmpty() || VisibleCandidates.Num() > GetDefault<UMythicControlsSettings>()->LockCandidatesPerRequest) {
        ClientSetLock(RequestId, {});
        RefreshTick();
        return;
    }
    const double Now=ServerTime();
    if (Now-LastLockRequestTime<0.15 || Direction.ContainsNaN() || Point.ContainsNaN() || !FMath::IsNearlyEqual(Direction.SizeSquared(),1.0,0.03)) {
        ClientSetLock(RequestId,{}); RefreshTick(); return;
    }
    LastLockRequestTime=Now;
    APawn* Pawn = PC->GetPawn();
    const FVector Origin = Pawn->GetActorLocation();
    FVector Eye; FRotator Rotation; Pawn->GetActorEyesViewPoint(Eye,Rotation);
    const FVector ClaimedDelta=FVector(Point)-Eye;
    // CaptureAim bounds camera-to-eye by 10000 and its ray by 20000. Only nomination uses this
    // finite envelope; the target still needs the much smaller acquisition range and real LOS.
    if (Eye.ContainsNaN() || ClaimedDelta.IsNearlyZero() || ClaimedDelta.SizeSquared()>FMath::Square(30000.0)
        || FVector::DotProduct(ClaimedDelta.GetSafeNormal(),FVector(Direction))<0.99) {
        ClientSetLock(RequestId,{}); RefreshTick(); return;
    }
    TArray<FLockCandidate> Candidates;
    TSet<FMythicEntityPresentationInstance> Seen;
    for (const auto& Instance : VisibleCandidates) {
        if (Seen.Contains(Instance)) continue;
        Seen.Add(Instance);
        FTargetPoint Target;
        if (!GetTargetPoint(Instance, true, Target)) continue;
        // Only the client knows the cursor pixel. Recompute direction scores for view-center targeting.
        double Score = Seen.Num();
        if (!bWorldCursor && !FitsAim(Target.Center, Eye, Direction, false, Score)) continue;
        const double Distance = FVector::DistSquared(Origin, Target.Center);
        if (Distance <= FMath::Square(LockAcquireRange)) Candidates.Add({Instance, Target.Actor, Target.Center, Score, Distance});
    }
    Candidates.Sort();
    for (const auto& Candidate : Candidates) {
        if (HasSight(PC, Candidate.Actor, Candidate.Center, false)) {
            AuthorityLock = Candidate.Instance;
            break;
        }
    }
    AuthorityAvatar=Pawn;
    const auto* Presentation=Pawn->FindComponentByClass<UMythicEntityPresentationComponent>();
    AuthorityAvatarInstance=Presentation ? Presentation->GetPresentationInstance() : FMythicEntityPresentationInstance();
    LockLastVisible=Now; ClientSetLock(RequestId,AuthorityLock); RefreshTick();
}
void UMythicCombatUtilityComponent::ClientSetLock_Implementation(uint32 RequestId,FMythicEntityPresentationInstance Instance) {
    if (RequestId!=LocalLockRequest || bStopping) return;
    bLockRequestPending=false;
    // A reliable owner RPC can beat actor replication. Retain the opaque answer without rendering or assisting
    // until the exact local registration resolves; authority owns the maintain/expiry decision.
    ApplyLocalLock(Instance);
}
void UMythicCombatUtilityComponent::ApplyLocalLock(FMythicEntityPresentationInstance Instance) {
    const bool Changed=LocalLock!=Instance; LocalLock=Instance;
    if (Changed) SuppressLockYawAssist();
    UpdateLocalLock(); RefreshTick();
    if (Changed) OnUtilityProjectionChanged.Broadcast();
}
void UMythicCombatUtilityComponent::UpdateLocalLock() {
    auto* PC = Controller();
    FTargetPoint Target;
    const bool Visible = LocalLock.IsValid() && HasLiveOwner() && GetTargetPoint(LocalLock, false, Target)
        && HasSight(PC, Target.Actor, Target.Center);
    if (const auto* LP=PC ? PC->GetLocalPlayer() : nullptr) if (auto* Attention=LP->GetSubsystem<UMythicEntityAttentionSubsystem>()) {
        if (Visible) { Attention->SetHardTarget(LocalLock); PublishedAttentionLock=LocalLock; }
        else if (PublishedAttentionLock.IsValid()) { Attention->ClearHardTargetIfMatches(PublishedAttentionLock); PublishedAttentionLock.Reset(); }
    }
    if (bLocalLockVisible!=Visible) { bLocalLockVisible=Visible; OnUtilityProjectionChanged.Broadcast(); }
}
FMythicEntityPresentationInstance UMythicCombatUtilityComponent::GetVisibleLockedInstance() const {
    // Projection consumes the bounded 10Hz visibility sample. Gameplay nomination below always retraces.
    FTargetPoint Target;
    return bLocalLockVisible && HasLiveOwner() && GetTargetPoint(LocalLock, false, Target) ? LocalLock : FMythicEntityPresentationInstance();
}
bool UMythicCombatUtilityComponent::TryGetLockedAimDirection(float Range,FVector& Direction) {
    Direction=FVector::ZeroVector;
    if (!ValidPolicy(*this) || !FMath::IsFinite(Range) || Range <= 0 || !bLocalLockVisible) return false;
    FTargetPoint Target;
    auto* PC = Controller();
    FVector Eye, Aim, Point;
    bool WorldCursor = false;
    double Score;
    if (!GetTargetPoint(LocalLock, false, Target) || !HasSight(PC, Target.Actor, Target.Center)
        || !CaptureAim(Range, Eye, Aim, WorldCursor, Point)
        || FVector::DistSquared(PC->GetPawn()->GetActorLocation(), Target.Center) > FMath::Square(Range)
        || !FitsAim(Target.Center, Eye, Aim, WorldCursor, Score)) return false;
    Direction = (Target.Center - Eye).GetSafeNormal();
    return !Direction.IsNearlyZero();
}
void UMythicCombatUtilityComponent::SuppressLockYawAssist() {
    LockYawSuppressedUntil=FPlatformTime::Seconds()+0.5;
}
void UMythicCombatUtilityComponent::NotifyManualLook(FVector2D Value) {
    if (!Value.ContainsNaN() && !Value.IsNearlyZero()) SuppressLockYawAssist();
}
void UMythicCombatUtilityComponent::AdvanceLockYawAssist(float DeltaSeconds) {
    auto* PC=Controller();
    const auto* Settings=UMythicUserSettings::Get();
    auto* Intent=PC ? PC->AbilityIntentComponent.Get() : nullptr;
    if (bStopping || !PC || !PC->IsLocalController() || !Intent || !Settings || !Settings->GetLockYawAssist()
        || PC->IsGameplayAbilityInputBlocked() || PC->IsLookInputIgnored() || !HasLiveOwner()) {
        SuppressLockYawAssist(); return;
    }
    const FMythicCameraMode Mode=Intent->GetSelectedCameraMode();
    if (LastLockYawRig.Get()!=Mode.CameraRig.Get()) { LastLockYawRig=Mode.CameraRig; SuppressLockYawAssist(); }
    if (!Mode.CameraRig || !Mode.bAllowLockYawAssist || Mode.AbilityAimPolicy!=EMythicAbilityAimPolicy::ViewCenter
        || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds<=0 || LastLockYawFrame==GFrameCounter) return;
    const auto* LP=PC->GetLocalPlayer();
    const auto User=LP ? LP->GetSlateUser() : nullptr;
    const auto Viewport=LP && LP->ViewportClient ? LP->ViewportClient->GetGameViewportWidget() : nullptr;
    if (!FSlateApplication::IsInitialized() || !User || !Viewport
        || (!Viewport->HasUserFocus(User->GetUserIndex()).IsSet() && !Viewport->HasUserFocusedDescendants(User->GetUserIndex()))) {
        SuppressLockYawAssist(); return;
    }
    if (FPlatformTime::Seconds()<LockYawSuppressedUntil) return;
    // Marker grace is insufficient. Reuse fresh canonical local nomination gates, with the acquisition range.
    FVector AdmissibleDirection;
    if (!TryGetLockedAimDirection(LockAcquireRange,AdmissibleDirection)) return;
    FTargetPoint Subject;
    if (!GetTargetPoint(LocalLock, false, Subject)) return;
    const FVector Target = Subject.Center;

    using namespace UE::Cameras;
    auto* Host=IGameplayCameraSystemHost::FindActiveHost(PC);
    const auto Evaluator=Host ? Host->GetCameraSystemEvaluator() : nullptr;
    if (!Evaluator || !Evaluator->GetRootNodeEvaluator()) return;
    FCameraRigEvaluationInfo Info;
    Evaluator->GetRootNodeEvaluator()->GetActiveCameraRigInfo(Info);
    if (!Info.RootEvaluator || !Info.EvaluationContext || !Info.EvaluationContext->IsActive()
        || Info.EvaluationContext->GetPlayerController()!=PC || PC->GetWorld()!=GetWorld()
        || Info.CameraRig.Get()!=Mode.CameraRig.Get()) return;
    const auto& Evaluated=Evaluator->GetEvaluatedResult();
    if (!Evaluated.bIsValid) return;
    const FVector Camera=Evaluated.CameraPose.GetLocation();
    const FRotator Rotation=Evaluated.CameraPose.GetRotation();
    FVector ToTarget=Target-Camera; ToTarget.Z=0;
    if (Camera.ContainsNaN() || Rotation.ContainsNaN() || ToTarget.IsNearlyZero()) return;
    const double Error=FMath::FindDeltaAngleDegrees(Rotation.Yaw,ToTarget.Rotation().Yaw);
    // At most 90 degrees/second, and no abrupt catch-up after a stalled frame.
    const double MaximumStep=90.0*FMath::Min(static_cast<double>(DeltaSeconds),0.1);
    const double Step=FMath::Clamp(Error,-MaximumStep,MaximumStep);
    if (!FMath::IsFinite(Step) || FMath::IsNearlyZero(Step,0.001)) return;
    FCameraOperationParams Params; Params.Evaluator=Evaluator.Get(); Params.EvaluationContext=Info.EvaluationContext;
    FYawPitchCameraOperation Operation; Operation.Yaw=FConsumableDouble::Delta(Step);
    // Operate on this exact active rig only. A global Main-layer operation could spill into blending rigs.
    FCameraNodeEvaluatorHierarchy Hierarchy(Info.RootEvaluator);
    LastLockYawFrame=GFrameCounter;
    Hierarchy.CallExecuteOperation(Params,Operation);
}

bool UMythicCombatUtilityComponent::TryCapturePingIntent(FMythicEntityPresentationInstance& Subject,FVector& Point) {
    Subject.Reset(); Point=FVector::ZeroVector;
    FVector Eye,Direction; bool WorldCursor=false;
    if (!ValidPolicy(*this) || !CaptureAim(PingRange,Eye,Direction,WorldCursor,Point,&Subject)) return false;
    auto* PC=Controller();
    if (Subject.IsValid()) {
        return HasSight(PC, nullptr, Point) && FVector::DistSquared(PC->GetPawn()->GetActorLocation(), Point) <= FMath::Square(PingRange);
    }
    const FVector Delta=Point-Eye;
    if (Delta.SizeSquared()>FMath::Square(PingRange)) Point=Eye+Delta.GetSafeNormal()*PingRange;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(MythicPingSubject),false,PC->GetPawn()); FHitResult Hit;
    if (GetWorld()->LineTraceSingleByChannel(Hit,Eye,Point+Direction*25,ECC_Visibility,Params)) {
        Point=Hit.ImpactPoint;
        if (auto* Actor=Hit.GetActor()) if (auto* Presentation=Actor->FindComponentByClass<UMythicEntityPresentationComponent>()) {
            const auto Instance=Presentation->GetPresentationInstance(); if (ResolvePublic(Instance)==Presentation) Subject=Instance;
        }
    }
    return HasSight(PC,nullptr,Point) && FVector::DistSquared(PC->GetPawn()->GetActorLocation(),Point)<=FMath::Square(PingRange);
}
bool UMythicCombatUtilityComponent::SubmitPing(EMythicPingIntent Intent,FMythicEntityPresentationInstance Subject,FVector Point) {
    auto* PC=Controller();
    if (!PC || !PC->IsLocalController() || PC->IsGameplayAbilityInputBlocked() || !HasLiveOwner() || !ValidPolicy(*this)
        || Point.ContainsNaN() || static_cast<uint8>(Intent)>static_cast<uint8>(EMythicPingIntent::Acknowledge)) return false;
    ServerSubmitPing(Intent,Subject,Point,0.); return true;
}
bool UMythicCombatUtilityComponent::IsRecipientAllowed(AMythicPlayerController* Recipient) const {
    auto* PC=Controller(); auto* Session=GetWorld()->GetSubsystem<UMythicPartySubsystem>();
    if (!PC || !Session || !Session->IsReadyController(PC) || !Session->IsReadyController(Recipient)) return false;
    if (Recipient==PC) return true;
    const auto* SourcePS=PC->GetPlayerState<AMythicPlayerState>(); const auto* TargetPS=Recipient->GetPlayerState<AMythicPlayerState>();
    return SourcePS && TargetPS && Session->AreTogether(SourcePS->GetPersistentEntityId(),TargetPS->GetPersistentEntityId());
}
void UMythicCombatUtilityComponent::DirectCompanions(EMythicPingIntent Intent,
    const FMythicEntityPresentationInstance& Subject, const FVector& Point, TConstArrayView<AMythicPlayerController*> Controllers) {
    auto* Parties = GetWorld()->GetSubsystem<UMythicPartySubsystem>();
    if (!Parties) return;
    FMythicEntityId Id;
    EMythicCompanionOrder Order;
    switch (Intent) {
    case EMythicPingIntent::Danger: {
        const auto* Registry = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
        if (!Registry || !Registry->ResolveAuthorityEntity(Subject, Id) || Id.GetDomain() != EMythicEntityDomain::LivingWorld) return;
        Order = EMythicCompanionOrder::AttackTarget;
        break;
    }
    case EMythicPingIntent::NeedHelp:
    case EMythicPingIntent::Regroup:
        Order = EMythicCompanionOrder::Follow;
        break;
    case EMythicPingIntent::Wait:
        Order = EMythicCompanionOrder::Hold;
        break;
    case EMythicPingIntent::GoHere:
    case EMythicPingIntent::DefendHere:
        Order = EMythicCompanionOrder::MoveTo;
        break;
    default:
        return;
    }
    for (auto* Recipient : Controllers) {
        if (!IsRecipientAllowed(Recipient)) continue;
        const auto* Player = Recipient->GetPlayerState<AMythicPlayerState>();
        if (Player) Parties->IssueOrders(Player->GetPersistentEntityId(), Order, Point, Id);
    }
}

bool UMythicCombatUtilityComponent::HasSentHelp() const {
    const double Now = ServerTime();
    return LocalPings.ContainsByPredicate([Now](const auto &Ping) {
        return Ping.bOwn && Ping.bRescue && Ping.ExpiryServerTime > Now;
    });
}

void UMythicCombatUtilityComponent::CallForHelp() {
    const auto* PC = Controller();
    const auto* Life = OwnerLife();
    if (PC && PC->IsLocalController() && !PC->IsWorldInputBlocked() && Life && Life->IsDowned()
        && Life->GetReviveProgress01() <= 0.f && !HasSentHelp()) {
        ServerSubmitPing(EMythicPingIntent::NeedHelp, {}, FVector::ZeroVector, Life->GetLifeState().BleedOutAt);
    }
}

void UMythicCombatUtilityComponent::ServerSubmitPing_Implementation(EMythicPingIntent Intent,
    FMythicEntityPresentationInstance Subject, FVector_NetQuantize Point, double Deadline) {
    auto* PC = Controller();
    if (!PC || !PC->HasAuthority() || !CanSendPing(Deadline) || !ValidPolicy(*this) || bStopping || bSubmittingPing
        || Point.ContainsNaN() || Intent > EMythicPingIntent::Acknowledge || !IsRecipientAllowed(PC)) return;
    if (Deadline != 0.) {
        // A distress call can only reveal the sender's own position.
        if (Intent != EMythicPingIntent::NeedHelp || Deadline < 0. || OwnerLife()->GetReviveProgress01() > 0.f
            || (HelpDeadline == Deadline && AuthorityPing.ExpiryServerTime > ServerTime())) return;
        Subject.Reset();
        Point = PC->GetPawn()->GetActorLocation();
    }
    TGuardValue<bool> SubmissionGuard(bSubmittingPing,true);
    const double Now = ServerTime();
    const auto *Policy = GetDefault<UMythicControlsSettings>();
    // Count even refused targets, since testing their sight and range costs time.
    RecentRequests.RemoveAll([Now](double At) { return At <= Now - 1. || At > Now; });
    if (RecentRequests.Num() >= Policy->PingRequestsPerSecond) return;
    RecentRequests.Add(Now);
    if (FVector::DistSquared(PC->GetPawn()->GetActorLocation(),Point)>FMath::Square(PingRange)) return;
    FTargetPoint Target;
    if (Subject.IsValid()) {
        if (!GetTargetPoint(Subject, true, Target, EUse::Ping)) return;
        Point = Target.Center;
    }
    if (!HasSight(PC, Target.Actor, Point, false)
        || FVector::DistSquared(PC->GetPawn()->GetActorLocation(), Point) > FMath::Square(PingRange)) return;
    TArray<AMythicPlayerController*> Controllers;
    GetWorld()->GetSubsystem<UMythicPartySubsystem>()->GetReadyControllers(Controllers);
    TArray<TWeakObjectPtr<UMythicCombatUtilityComponent>> EligibleRecipients;
    for (auto* RecipientPC:Controllers) if (IsRecipientAllowed(RecipientPC)) {
        if (auto* Component=RecipientPC->FindComponentByClass<UMythicCombatUtilityComponent>()) EligibleRecipients.Add(Component);
    }
    if (EligibleRecipients.IsEmpty()) return;
    RevokeAuthorityPing();
    if (bStopping || !CanSendPing(Deadline) || !IsRecipientAllowed(PC)) return;
    HelpDeadline = Deadline;
    AuthorityPing.bRescue = Deadline > 0.;
    AuthorityPing.DurationSeconds = PingLifetime;
    AuthorityAvatar=PC->GetPawn();
    const auto* Presentation=PC->GetPawn()->FindComponentByClass<UMythicEntityPresentationComponent>();
    AuthorityAvatarInstance=Presentation ? Presentation->GetPresentationInstance() : FMythicEntityPresentationInstance();
    AuthorityPing.SenderToken=SenderToken; AuthorityPing.PingId=FGuid::NewGuid(); AuthorityPing.Subject=Subject;
    AuthorityPing.Location=Point; AuthorityPing.Intent=Intent; AuthorityPing.ExpiryServerTime=Now+PingLifetime;
    for (auto Component:EligibleRecipients) { FRecipient Entry; Entry.Component=Component; Recipients.Add(Entry); }
    DirectCompanions(Intent, Subject, Point, Controllers);
    RefreshAuthorityPing(true); RefreshTick();
}
void UMythicCombatUtilityComponent::RevokeAuthorityPing() {
    const FMythicPartyPing Previous=AuthorityPing; AuthorityPing={};
    HelpDeadline = 0.;
    TArray<FRecipient> PreviousRecipients=MoveTemp(Recipients); Recipients.Reset();
    for (const auto& Recipient:PreviousRecipients) if (auto* Component=Recipient.Component.Get()) Component->ClientRemovePing(Previous.SenderToken,Previous.PingId);
    RefreshTick();
}
void UMythicCombatUtilityComponent::RefreshAuthorityPing(bool bForce) {
    if (!AuthorityPing.PingId.IsValid()) return;
    const double Now=ServerTime();
    if (Now>=AuthorityPing.ExpiryServerTime || !CanSendPing(HelpDeadline) || !IsRecipientAllowed(Controller())) { RevokeAuthorityPing(); return; }
    if (!bForce && Now<NextPingRefresh) return;
    NextPingRefresh = Now + GetDefault<UMythicControlsSettings>()->PingFollowSeconds;
    FTargetPoint Target;
    if (AuthorityPing.bRescue) {
        Target.Actor = Controller()->GetPawn();
        AuthorityPing.Location = Target.Actor->GetActorLocation();
        AuthorityPing.Subject = AuthorityAvatarInstance;
    } else if (AuthorityPing.Subject.IsValid()) {
        if (GetTargetPoint(AuthorityPing.Subject, true, Target, EUse::Ping)
            && HasSight(Controller(), Target.Actor, Target.Center, false)
            && FVector::DistSquared(Controller()->GetPawn()->GetActorLocation(), Target.Center) <= FMath::Square(PingRange)) {
            AuthorityPing.Location = Target.Center;
        } else {
            AuthorityPing.Subject.Reset();
        }
    }
    const FGuid Current=AuthorityPing.PingId;
    // Never retain an array reference across an owning-client RPC: listen-server UI callbacks can reenter.
    for (int32 Index=Recipients.Num()-1;Index>=0;--Index) {
        if (AuthorityPing.PingId!=Current || !Recipients.IsValidIndex(Index)) return;
        auto* Component=Recipients[Index].Component.Get(); auto* PC=Component ? Component->Controller() : nullptr;
        if (!Component || !IsRecipientAllowed(PC)) {
            const auto Old=Recipients[Index].Last; Recipients.RemoveAtSwap(Index);
            if (Component) Component->ClientRemovePing(Old.SenderToken,Old.PingId);
            continue;
        }
        FMythicPartyPing Message=AuthorityPing;
        Message.bOwn = Component == this;
        if (Message.Subject.IsValid() && (!HasSight(PC, Target.Actor, Message.Location, false)
            || (Target.Actor && !Target.Actor->IsNetRelevantFor(PC, PC->GetPawn(), PC->GetPawn()->GetActorLocation())))) Message.Subject.Reset();
        const auto Last=Recipients[Index].Last;
        if (!bForce && Last.PingId==Message.PingId && Last.Subject==Message.Subject && FVector(Last.Location).Equals(Message.Location,5.0)) continue;
        Recipients[Index].Last=Message;
        Component->ClientReceivePing(Message);
    }
}
void UMythicCombatUtilityComponent::ClientReceivePing_Implementation(FMythicPartyPing Ping) {
    const auto* PC=Controller();
    if (bStopping || !PC || !PC->IsLocalController() || !Ping.SenderToken.IsValid() || !Ping.PingId.IsValid()
        || !FMath::IsFinite(Ping.DurationSeconds) || Ping.DurationSeconds <= 0.f
        || Ping.Location.ContainsNaN() || !FMath::IsFinite(Ping.ExpiryServerTime) || Ping.ExpiryServerTime<=ServerTime()
        || static_cast<uint8>(Ping.Intent)>static_cast<uint8>(EMythicPingIntent::Acknowledge)) return;
    PruneLocalPings();
    auto* Existing = LocalPings.FindByPredicate([&](const FMythicPartyPing& Value) { return Value.SenderToken == Ping.SenderToken; });
    const bool bFirst = !Existing || Existing->PingId != Ping.PingId;
    if (Existing) *Existing = Ping;
    else LocalPings.Add(Ping);
    if (bFirst) OnSignalReceived.Broadcast(Ping);
    RefreshTick(); OnUtilityProjectionChanged.Broadcast();
}
void UMythicCombatUtilityComponent::ClientRemovePing_Implementation(FGuid Sender,FGuid Id) {
    if (LocalPings.RemoveAll([&](const FMythicPartyPing& Value){ return Value.SenderToken==Sender && Value.PingId==Id; })>0) OnUtilityProjectionChanged.Broadcast();
    RefreshTick();
}
TArray<FMythicPartyPing> UMythicCombatUtilityComponent::GetActivePings() const {
    TArray<FMythicPartyPing> Result;
    GatherActivePings(Result);
    return Result;
}

void UMythicCombatUtilityComponent::GatherActivePings(TArray<FMythicPartyPing>& Result) const {
    Result.Reset(LocalPings.Num());
    const double Now=ServerTime(); const auto* PC=Controller();
    const auto* LP=PC ? PC->GetLocalPlayer() : nullptr;
    const auto* Attention=LP ? LP->GetSubsystem<UMythicEntityAttentionSubsystem>() : nullptr;
    for (auto Ping:LocalPings) if (Ping.ExpiryServerTime>Now) {
        FMythicEntityAttentionObservation Observation;
        // Unknown/deferred local visibility exposes only the communicated point. UI reads do not create traces.
        if (!FMythicEntityPresentationView(GetWorld(), Ping.Subject).IsVisible() || !Attention || !Attention->FindObservation(Ping.Subject, Observation)
            || !Observation.bOnScreen || !Observation.bHasLineOfSight) Ping.Subject.Reset();
        Result.Add(MoveTemp(Ping));
    }
}
void UMythicCombatUtilityComponent::PruneLocalPings() {
    const double Now=ServerTime();
    if (LocalPings.RemoveAll([Now](const FMythicPartyPing& Ping){ return Ping.ExpiryServerTime<=Now; })>0) OnUtilityProjectionChanged.Broadcast();
}
void UMythicCombatUtilityComponent::HandlePartnersChanged() { RefreshAuthorityPing(true); }
void UMythicCombatUtilityComponent::HandleUnregistered(const FMythicEntityPresentationInstance& Instance,UMythicEntityPresentationComponent*) {
    if (LocalLock==Instance) ClearTargetLock();
    if (AuthorityLock==Instance) { AuthorityLock.Reset(); ClientSetLock(AuthorityLockRequest,{}); }
    if (AuthorityPing.Subject==Instance) { AuthorityPing.Subject.Reset(); RefreshAuthorityPing(true); }
    bool Changed=false; for (auto& Ping:LocalPings) if (Ping.Subject==Instance) { Ping.Subject.Reset(); Changed=true; }
    if (Changed) OnUtilityProjectionChanged.Broadcast();
    if (Instance==AuthorityAvatarInstance) AuthorityEndUtilitySession();
    RefreshTick();
}
void UMythicCombatUtilityComponent::AuthorityEndUtilitySession() {
    if (!Controller() || !Controller()->HasAuthority()) return;
    AuthorityLock.Reset(); AuthorityAvatar.Reset(); AuthorityAvatarInstance.Reset();
    RevokeAuthorityPing(); if (!bStopping) ClientSetLock(AuthorityLockRequest,{}); RefreshTick();
}
void UMythicCombatUtilityComponent::TickComponent(float DeltaTime,ELevelTick TickType,FActorComponentTickFunction* Tick) {
    Super::TickComponent(DeltaTime,TickType,Tick);
    auto* PC=Controller(); if (!PC || bStopping) return;
    if (PC->HasAuthority() && (AuthorityLock.IsValid() || AuthorityPing.PingId.IsValid())) {
        if (!CanSendPing(HelpDeadline) || AuthorityAvatar.Get()!=PC->GetPawn() || !ResolvePublic(AuthorityAvatarInstance)) AuthorityEndUtilitySession();
        else {
            if (AuthorityLock.IsValid()) {
                FTargetPoint Target;
                bool Keep = !AuthorityPing.bRescue && GetTargetPoint(AuthorityLock, true, Target)
                    && FVector::DistSquared(PC->GetPawn()->GetActorLocation(), Target.Center) <= FMath::Square(LockMaintainRange);
                if (Keep && HasSight(PC, Target.Actor, Target.Center, false)) LockLastVisible = ServerTime();
                else if (Keep) Keep=ServerTime()-LockLastVisible<=LockLineOfSightGrace;
                if (!Keep) { AuthorityLock.Reset(); ClientSetLock(AuthorityLockRequest,{}); }
            }
            RefreshAuthorityPing(false);
        }
    }
    if (PC->IsLocalController()) { UpdateLocalLock(); PruneLocalPings(); }
    RefreshTick();
}
void UMythicCombatUtilityComponent::RefreshTick() {
    SetComponentTickEnabled(!bStopping && (LocalLock.IsValid() || AuthorityLock.IsValid() || !LocalPings.IsEmpty() || AuthorityPing.PingId.IsValid()));
}
