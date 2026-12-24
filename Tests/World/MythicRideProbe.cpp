#include "Tests/World/MythicRideProbe.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "AI/Mounts/MythicRiddenPawn.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Camera/PlayerCameraManager.h"
#include "Camera/CameraComponent.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "Components/CapsuleComponent.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/Mounts/MythicTags_Mounts.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/FileManager.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/MythicInteractionComponent.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicCombatContactProxySubsystem.h"
#include "Mass/MythicMassSignals.h"
#include "Mass/MythicNpcPresentation.h"
#include "Mass/Processors/MythicNpcFightProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "Misc/Paths.h"
#include "Mythic.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicOcclusionMaterialCameraNode.h"
#include "Player/MythicPlayerState.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Replication/MythicNpcReplication.h"
#include "Tests/MythicTestControls.h"
#include "Settings/MythicIdentitySettings.h"
#include "UI/Nameplate/MythicNameplateDirector.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpseFallSubsystem.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Harvesting/MythicHarvestFocusComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"

namespace {
FVector OpenCourse(const ACharacter& Body, const FVector& Preferred, float Distance,
    const AActor* Passenger = nullptr, const FMythicNpcArrivalQuery* Threats = nullptr) {
    const auto Start = Body.GetActorLocation();
    const auto Shape = FCollisionShape::MakeSphere(Body.GetCapsuleComponent()->GetScaledCapsuleRadius());
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicRideCourse), false, &Body);
    if (Passenger) Query.AddIgnoredActor(Passenger);
    const int32 Samples = UMythicIdentitySettings::Get().SpawnRetryBudget;
    for (int32 Index = 0; Index < Samples; ++Index) {
        const int32 Step = Index % 2 ? (Index + 1) / 2 : -Index / 2;
        const auto Heading = Preferred.RotateAngleAxisRad(UE_TWO_PI * Step / Samples, FVector::UpVector);
        const auto End = Start + Heading * Distance;
        if (Body.GetWorld()->SweepTestByChannel(Start, End, FQuat::Identity, ECC_Pawn, Shape, Query)) continue;
        if (Threats) {
            double Proximity;
            const auto Walk = End + FVector::CrossProduct(FVector::UpVector, Heading) * (2.f * Distance);
            if (!Threats->IsConcealed(End, Proximity) || !Threats->IsConcealed(Walk, Proximity)) continue;
        }
        return Heading;
    }
    return Preferred;
}

const UMythicContextActionDefinition* RideAction(const FMythicNpcFrame& Frame) {
    if (!Frame.IsCharacter()) return nullptr;
    const auto* Kind = MythicNpcSpawner::GetKinds().Find(Frame.KindId);
    return Kind ? Kind->Riding.Action.Get() : nullptr;
}
}

FMythicRideProbe::FMythicRideProbe(bool bDrive, const FString& StopFile)
    : TargetFile(FPaths::GetPath(StopFile) / TEXT("Ride.target")), bDriver(bDrive) {}

void FMythicRideProbe::Begin(UWorld& World, APlayerController& Driver) {
    auto* Rider = Driver.GetPawn<AMythicCharacter_Player>();
    const auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    if (!Rider || !Living || !Views || !AMythicRiddenPawn::CanRide(*Rider)) return;
    const auto& Mass = World.GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
    const auto* State = Driver.GetPlayerState<AMythicPlayerState>();
    const auto Keeper = State->GetPersistentEntityId();
    for (const auto& [Entity, View] : Views->GetViews()) {
        if (!Mass.IsEntityActive(Entity) || !Mass.DoesEntityHaveElement<FMythicSaddleFragment>(Entity)) continue;
        const auto Feet = Mass.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation();
        const auto* Kind = Living->GetDomesticPopulation()->AvailableMount(Entity, Keeper, Feet, false);
        if (!Kind) continue;
        FMythicPlacementParams Site;
        Rider->GetCapsuleComponent()->GetScaledCapsuleSize(Site.CapsuleRadius, Site.CapsuleHalfHeight);
        Site.CellCenterXY = Feet - FVector::ForwardVector * (Kind->Riding.Action->MaximumRangeCentimeters * .5f);
        Site.ScatterRadius = Site.CapsuleRadius;
        Site.bRespectSpawnProtection = Site.bRequireConcealment = Site.bRequireOutdoorSpace = false;
        Site.ReachableGoal = Feet;
        FTransform Approach;
        if (!MythicPlacement::FindValidSpawn(&World, Site, Approach)) continue;
        if (!Rider->TeleportTo(Approach.GetLocation(), FRotator::ZeroRotator)) continue;
        Driver.ClientSetRotation((Feet - Rider->GetActorLocation()).GetSafeNormal2D().Rotation(), true);
        // A client can already be beside a different mount during server warmup.
        TUniquePtr<FArchive> Target(IFileManager::Get().CreateFileWriter(*TargetFile));
        bool bSaved = false;
        Instance = View.Frame.Instance;
        if (Target) Instance.NetSerialize(*Target, nullptr, bSaved);
        if (!Target || !bSaved || !Target->Close()) {
            UE_LOG(Myth, Error, TEXT("MythicRideQA could not share the public target"));
            return;
        }
        CallsBefore = State->GetStatLedgerComponent()->GetCounter(TAG_Stat_Mount_Summoned);
        Controller = &Driver;
        Animal = Entity;
        Identity = Mass.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
        Player = Rider;
        UE_LOG(Myth, Display, TEXT("MythicRideQA approach dedicated=%d player=%d"),
            World.IsNetMode(NM_DedicatedServer), Driver.PlayerState->GetPlayerId());
        return;
    }
}

bool FMythicRideProbe::Poll(UWorld& World, double Duration, double Now) {
    auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto* Domestic = Living->GetDomesticPopulation();
    const auto& Mass = World.GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
    auto* Seat = Controller->GetPawn<AMythicRiddenPawn>();
    if (Seat && !bOccupied) {
        ++Rides;
        PhaseStart = Now;
        bOccupied = true;
        Origin = Seat->GroundPose().GetLocation();
        const bool bSame = Seat->GetOccupant().Rider.Get() == Player.Get() && Domestic->Find(Identity) == Animal
            && Views->Resolve(Instance) == Animal && Mass.DoesEntityHaveElement<FMythicRiddenTag>(Animal)
            && Mass.GetFragmentDataChecked<FMythicSaddleFragment>(Animal).Seat == Seat;
        UE_LOG(Myth, Display, TEXT("MythicRideQA same_target=%d ride=%d"), bSame, Rides);
        if (Rides == 1) {
            const auto& Mount = Seat->GetOccupant();
            const float Range = Mount.Kind->Riding.Action->MaximumRangeCentimeters;
            const auto& State = *Controller->GetPlayerState<AMythicPlayerState>();
            const FMythicNpcArrivalQuery Threats(State, {}, Seat->GetActorLocation(), 3.f * Range);
            const auto Heading = OpenCourse(*Seat, Seat->GetActorForwardVector(), Range, Mount.Rider, &Threats);
            Controller->ClientSetRotation(Heading.Rotation(), true);
        } else {
            const auto* State = Controller->GetPlayerState<AMythicPlayerState>();
            const auto Calls = State->GetStatLedgerComponent()->GetCounter(TAG_Stat_Mount_Summoned);
            UE_LOG(Myth, Display, TEXT("MythicRideQA accepted_calls=%lld"), Calls - CallsBefore);
        }
    }
    if (Seat && Rides == 1 && !bMoved) {
        const auto& Pose = Mass.GetFragmentDataChecked<FTransformFragment>(Animal).GetTransform();
        const float Radius = Seat->GetCapsuleComponent()->GetScaledCapsuleRadius();
        if (FVector::Dist2D(Pose.GetLocation(), Origin) > Radius && Pose.GetLocation().Equals(Seat->GroundPose().GetLocation(), Radius)) {
            bMoved = true;
            UE_LOG(Myth, Display, TEXT("MythicRideQA moved=1"));
        }
    }
    if (Seat && Rides == 2 && !bLethal && Now >= PhaseStart + Duration) {
        const auto& Subject = Mass.GetFragmentDataChecked<FMythicIdentityFragment>(Animal);
        bLethal = FMythicDeathRecord(Identity, Subject.GetFaction(), Subject.GetRoleTag(), Subject.Cell, false).Publish(*Living)
            && MythicMass::MarkDead(World, Animal, Identity);
    }
    if (Seat || !bOccupied || Controller->GetPawn() != Player.Get()) return false;
    bOccupied = false;
    if (Rides == 1) {
        // The animal can take another step between release and this poll.
        const auto Feet = Mass.GetFragmentDataChecked<FMythicDomesticFragment>(Animal).Center;
        const auto* Shape = Player->GetCapsuleComponent();
        const auto Height = Player->GetActorLocation().Z - Shape->GetScaledCapsuleHalfHeight() - Feet.Z;
        const auto Gap = FVector::Dist2D(Feet, Player->GetActorLocation());
        const auto Radius = Mass.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Animal).Radius;
        const bool bResumed = Player->GetCharacterMovement()->IsMovingOnGround()
            && FMath::Abs(Height) <= Player->GetCharacterMovement()->MaxStepHeight
            && Gap >= Radius + Shape->GetScaledCapsuleRadius()
            && Views->Resolve(Instance) == Animal && !Mass.DoesEntityHaveElement<FMythicRiddenTag>(Animal)
            && !Mass.GetFragmentDataChecked<FMythicSaddleFragment>(Animal).Seat.IsValid();
        UE_LOG(Myth, Display, TEXT("MythicRideQA resumed=%d height=%.2f step=%.2f gap=%.2f spacing=%.2f ground=%d"),
            bResumed, Height, Player->GetCharacterMovement()->MaxStepHeight, Gap, Radius + Shape->GetScaledCapsuleRadius(),
            Player->GetCharacterMovement()->IsMovingOnGround());
        return false;
    }
    UE_LOG(Myth, Display, TEXT("MythicRideQA dead=%d"), bLethal && !Domestic->Owns(Identity)
        && Living->GetPersistentNPCRegistry()->IsPermaDead(Identity));
    return true;
}

void FMythicRideProbe::Approach(APlayerController& PC, UWorld& World, double Duration, double Now) {
    auto* Walker = PC.GetPawn<AMythicCharacter_Player>();
    if (!Walker || !PC.PlayerCameraManager) return;
    Player = Walker;
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto At = Walker->GetActorLocation();
    if (!Instance.IsValid()) {
        TUniquePtr<FArchive> TargetReader(IFileManager::Get().CreateFileReader(*TargetFile, FILEREAD_Silent));
        if (!TargetReader) return;
        bool bRead = false;
        Instance.NetSerialize(*TargetReader, nullptr, bRead);
        if (!bRead || !Instance.IsValid()) return;
    }
    const auto* View = Views->Find(Views->Resolve(Instance));
    if (!View || !View->Frame.Vitality) return;
    const auto* Action = RideAction(View->Frame);
    if (!Action) return;
    const auto Target = View->ContactAt(UMythicClockSubsystem::Now(World)).Center;
    const auto ToTarget = Target - At;
    if (Rides == 1 && Recall == ERecall::Ready) {
        const auto Away = OpenCourse(*Walker, -ToTarget.GetSafeNormal2D(), 2.f * Action->MaximumRangeCentimeters);
        PC.ClientSetRotation((-Away).Rotation(), true);
    } else if (Recall != ERecall::Backing) {
        MythicTestControls::AimAt(PC, At, Target);
    }
    if (Rides == 0) {
        const bool bFollow = ToTarget.SizeSquared() > FMath::Square(Action->MaximumRangeCentimeters);
        MythicTestControls::SetForward(PC, bDriving, bFollow);
        if (bFollow) return;
    }
    if (Rides == 1 && Recall != ERecall::Called) {
        if (Recall == ERecall::Ready) {
            MythicTestControls::SendKey(PC, EMythicControl::MoveBackward, true);
            Recall = ERecall::Backing;
        } else if (Recall == ERecall::Backing && ToTarget.Size2D() > Action->MaximumRangeCentimeters * 2.f) {
            MythicTestControls::SendKey(PC, EMythicControl::MoveBackward, false);
            Recall = ERecall::Stopping;
        } else if (Recall == ERecall::Stopping && Walker->GetVelocity().IsNearlyZero()
            && !View->Frame.Motion.bEngaged && AMythicRiddenPawn::CanRide(*Walker)) {
            MythicTestControls::SendKey(PC, EMythicControl::Whistle, true);
            Recall = ERecall::Called;
            Release = EMythicControl::Whistle;
            PhaseStart = Now;
            UE_LOG(Myth, Display, TEXT("MythicRideQA called=1 distance=%.1f"), ToTarget.Size2D());
        }
        return;
    }
    const auto* Director = PC.GetLocalPlayer()->GetSubsystem<UMythicNameplateDirector>();
    const auto* Rail = Director ? Director->GetDisplayedInteractionActionRail() : nullptr;
    const auto* Tap = Rail && Rail->Instance == Instance ? Rail->FindInteractionAction(false) : nullptr;
    if (!Tap || !Tap->bAvailable || Action->ActionTag != Tap->ActionTag) return;
    bRecording = true;
    if (Now >= PhaseStart + Duration) {
        MythicTestControls::SendKey(PC, EMythicControl::Interact, true);
        Release = EMythicControl::Interact;
        PhaseStart = Now;
    }
}

void FMythicRideProbe::Sample() const {
    if (!bRecording) return;
    auto* PC = Controller.Get();
    const auto* Rider = Player.Get();
    if (!PC || !PC->PlayerCameraManager || !Rider) return;
    auto* World = Rider->GetWorld();
    const auto* Rows = World->GetSubsystem<UMythicNpcPresentationSubsystem>();
    const auto* Falls = World->GetSubsystem<UMythicCorpseFallSubsystem>();
    const auto* Fades = World->GetSubsystem<UMythicCameraOcclusionSubsystem>();
    const auto* Camera = Rider->FindComponentByClass<UCameraComponent>();
    const auto* Shape = Rider->GetCapsuleComponent();
    const auto Eye = PC->PlayerCameraManager->GetCameraLocation();
    const auto Position = Rider->GetActorLocation();
    const auto& Settings = UMythicIdentitySettings::Get();
    const auto Clearance = [&](FVector Point) {
        FHitResult Hit;
        const FVector Start(Point.X, Point.Y, FMath::Max(Position.Z, Point.Z) + Settings.GroundNavExtentZ);
        const FVector End(Point.X, Point.Y, FMath::Min(Position.Z, Point.Z) - Settings.GroundNavExtentZ);
        return World->LineTraceSingleByObjectType(Hit, Start, End, FCollisionObjectQueryParams(ECC_WorldStatic),
            FCollisionQueryParams(SCENE_QUERY_STAT(MythicRideView), false, Rider)) ? Point.Z - Hit.ImpactPoint.Z : -UE_BIG_NUMBER;
    };
    TSet<FPrimitiveComponentId> Hidden;
    PC->BuildHiddenComponentList(Eye, Hidden);
    const bool bInView = !Hidden.Contains(Rider->GetMesh()->GetPrimitiveSceneId());
    const bool bCamera = Camera && Camera->IsActive() && Clearance(Eye) > 0.
        && (!bInView || FVector::DistSquared(Eye, Position) >= FMath::Square(Shape->GetScaledCapsuleRadius()))
        && !World->OverlapBlockingTestByChannel(Eye, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(Settings.GroundClearance),
            FCollisionQueryParams(SCENE_QUERY_STAT(MythicRideCamera), false, Rider));
    const auto* Attached = Cast<AMythicRiddenPawn>(Rider->GetAttachParentActor());
    const bool bGrounded = Attached || FMath::Abs(Clearance(Position) - Shape->GetScaledCapsuleHalfHeight())
        <= Rider->GetCharacterMovement()->MaxStepHeight;
    int32 Bodies = int32(Rows && Rows->IsDrawn(Instance)) + int32(Falls && Falls->IsShown(Instance));
    for (TActorIterator<AMythicRiddenPawn> It(World); It; ++It) {
        if (It->GetOccupant().Instance == Instance && !It->IsHidden() && It->GetMesh()->IsVisible()) ++Bodies;
    }
    const bool bSeated = Rider->GetMesh()->GetSingleNodeInstance() != nullptr;
    const bool bPose = Attached ? !Attached->IsHidden() && Attached->GetOccupant().Instance == Instance : !bSeated;
    const bool bVisible = Rider->AppearanceRenderer && Rider->AppearanceRenderer->IsVisualReady() && !Rider->IsHidden()
        && Fades && !Fades->IsFading(*Rider);
    const auto Previous = PC->PlayerCameraManager->GetLastFrameCameraCacheView().Rotation.Vector();
    const bool bForward = FVector::DotProduct(Previous, PC->PlayerCameraManager->GetCameraRotation().Vector()) > 0.;
    UE_LOG(Myth, Display, TEXT("MythicRideQA frame=%llu attached=%d body=%d pose=%d grounded=%d camera=%d visible=%d forward=%d in_view=%d"),
        GFrameCounter, Attached != nullptr, Bodies == 1, bPose, bGrounded, bCamera, bVisible, bForward, bInView);
}

void FMythicRideProbe::Observe(UWorld& World, double Duration, double Now) {
    auto& PC = *Controller.Get();
    if (Release) {
        MythicTestControls::SendKey(PC, *Release, false);
        Release.Reset();
    }
    TActorIterator<AMythicRiddenPawn> It(&World);
    auto* Seat = It && !It->IsHidden() ? *It : nullptr;
    if (!Seat && bOccupied) {
        UE_LOG(Myth, Display, TEXT("MythicRideQA visible=0"));
        bOccupied = bAnimated = bCheckedView = false;
        PhaseStart = Now;
        return;
    }
    if (!Seat) {
        if (!bDriver) return;
        if (Rides < 2) {
            Approach(PC, World, Duration, Now);
        } else if (!bCheckedView && Now >= PhaseStart + Duration * .5) {
            bCheckedView = true;
            const auto* Walker = PC.GetPawn<AMythicCharacter_Player>();
            const auto* Camera = Walker ? Walker->FindComponentByClass<UCameraComponent>() : nullptr;
            const bool bRestored = Walker && PC.GetViewTarget() == Walker && Camera && Camera->IsActive() && PC.PlayerCameraManager
                && FVector::DistSquared(PC.PlayerCameraManager->GetCameraLocation(), Walker->GetActorLocation())
                    >= FMath::Square(Walker->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
            UE_LOG(Myth, Display, TEXT("MythicRideQA camera_restored=%d"), bRestored);
        }
        return;
    }
    if (!bOccupied) {
        UE_LOG(Myth, Display, TEXT("MythicRideQA visible=1"));
        ++Rides;
        bOccupied = true;
    }
    const auto* Rider = Seat->GetOccupant().Rider.Get();
    if (!Rider || Rider->GetAttachParentActor() != Seat) return;
    if (!bAnimated) {
        const auto* Presentation = World.GetSubsystem<UMythicNpcPresentationSubsystem>();
        auto* Gait = Seat->GetMesh()->GetSingleNodeInstance();
        auto* Pose = Rider->GetMesh()->GetSingleNodeInstance();
        if (!Gait || !Pose || !Gait->GetCurrentAsset() || !Pose->GetCurrentAsset()
            || (Presentation && Presentation->IsDrawn(Seat->GetOccupant().Instance))) return;
        if (bDriver && (PC.GetPawn() != Seat || !PC.PlayerCameraManager)) return;
        bAnimated = true;
        PhaseStart = Now;
        UE_LOG(Myth, Display, TEXT("MythicRideQA animated=1"));
        if (bDriver) {
            UE_LOG(Myth, Display, TEXT("MythicRideQA occupied=1"));
            if (Rides == 1) {
                Origin = Seat->GetActorLocation();
                bDriving = true;
                MythicTestControls::SendKey(PC, EMythicControl::MoveForward, true);
            }
        }
    }
    if (bDriver && PC.GetPawn() == Seat && !bCheckedView && Now >= PhaseStart + Duration * .5) {
        bCheckedView = true;
        const auto* Director = PC.GetLocalPlayer()->GetSubsystem<UMythicNameplateDirector>();
        const auto* Body = Rider->FindComponentByClass<UMythicEntityPresentationComponent>();
        const bool bHidden = Director && Body && Body->GetPresentationInstance().IsValid()
            && !Director->GetActiveProjections().ContainsByPredicate([Body](const FMythicNameplateProjection& Projection) {
                return Body->RepresentsInstance(Projection.Instance);
            });
        UE_LOG(Myth, Display, TEXT("MythicRideQA self_hidden=%d"), bHidden);
        const auto* Contacts = World.GetSubsystem<UMythicCombatContactProxySubsystem>();
        const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
        const auto Entity = Views ? Views->Resolve(Seat->GetOccupant().Instance) : FMassEntityHandle{};
        UE_LOG(Myth, Display, TEXT("MythicRideQA single_body=%d nearby_contacts=%d"),
            Entity.IsSet() && Contacts && !Contacts->HasProxyForEntity(Entity), Contacts ? Contacts->GetActiveProxyCount() : 0);
        const auto* Interaction = PC.FindComponentByClass<UMythicInteractionComponent>();
        const auto* Harvest = PC.FindComponentByClass<UMythicHarvestFocusComponent>();
        const bool bClear = Director && !Director->GetDisplayedInteractionActionRail()
            && Interaction && !Interaction->GetDisplayedInteractable()
            && Harvest && !Harvest->GetDisplayedHarvestNode().IsValid();
        UE_LOG(Myth, Display, TEXT("MythicRideQA prompts_clear=%d"), bClear);
        const double Distance = FVector::Distance(PC.PlayerCameraManager->GetCameraLocation(), Rider->GetActorLocation());
        if (Distance < Rider->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()) {
            const auto* Camera = Rider->FindComponentByClass<UCameraComponent>();
            UE_LOG(Myth, Error, TEXT("MythicRideQA camera blocked distance=%.1f owner=%d active=%d capsule=%d"),
                Distance, Rider->GetOwner() == &PC, Camera && Camera->IsActive(),
                int32(Rider->GetCapsuleComponent()->GetCollisionResponseToChannel(ECC_Camera)));
        }
    }
    if (!bDriver || Rides != 1 || PC.GetPawn() != Seat) return;
    const bool bStopped = Seat->GetVelocity().IsNearlyZero();
    if (bDriving && ((bStopped && Now >= PhaseStart + Duration) || FVector::DistSquaredXY(Seat->GetActorLocation(), Origin)
        >= FMath::Square(Seat->GetOccupant().Kind->Riding.Action->MaximumRangeCentimeters))) {
        MythicTestControls::SendKey(PC, EMythicControl::MoveForward, false);
        bDriving = false;
    }
    if (!bDriving && bStopped && Now >= PhaseStart + Duration) {
        MythicTestControls::SendKey(PC, EMythicControl::Interact, true);
        Release = EMythicControl::Interact;
        PhaseStart = Now;
    }
}
#endif
