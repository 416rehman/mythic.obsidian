#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Input/MythicTraversalComponent.h"
#include "Input/MythicControlsSettings.h"
#include "GAS/Abilities/MythicGA_SystemDash.h"
#include "AbilitySystemComponent.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/RootMotionSource.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include <limits>

namespace MythicDashSlopeTest {

/** The tilted top face of a rotated box, as a plane the tests can measure standing height and clearance against. */
struct FRamp {
    FVector Normal=FVector::UpVector, Top=FVector::ZeroVector, Uphill=FVector::ForwardVector;
    double Rise=0;
    double SurfaceZ(double X,double Y) const { return Top.Z-(Normal.X*(X-Top.X)+Normal.Y*(Y-Top.Y))/Normal.Z; }
    /** Capsule centre that leaves the bottom sphere a vertical gap above the plane, the CMC's own floor band. */
    double RestZ(double X,double Y,float Radius,float HalfHeight,double Gap=2.15) const {
        return SurfaceZ(X,Y)+Radius/Normal.Z+Gap+HalfHeight-Radius;
    }
    /** Signed distance of the bottom sphere's surface from the plane along the normal. */
    double Clearance(const FVector& Centre,float Radius,float HalfHeight) const {
        return FVector::DotProduct(Normal,Centre-FVector(0,0,HalfHeight-Radius)-Top)-Radius;
    }
};

UBoxComponent* MakeBox(UWorld* World,const FVector& Centre,const FVector& Extent,const FRotator& Rotation=FRotator::ZeroRotator) {
    auto* Actor=World->SpawnActor<AActor>();
    if (!Actor) return nullptr;
    auto* Shape=NewObject<UBoxComponent>(Actor);
    Actor->SetRootComponent(Shape); Actor->AddInstanceComponent(Shape);
    Shape->InitBoxExtent(Extent); Shape->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Shape->SetCollisionObjectType(ECC_WorldStatic); Shape->SetCollisionResponseToAllChannels(ECR_Block);
    Shape->RegisterComponent(); Actor->SetActorLocationAndRotation(Centre,Rotation);
    return Shape;
}

/** A pitched box whose top face passes through the world origin. */
bool MakeRamp(UWorld* World,float PitchDegrees,const FVector& Extent,FRamp& Ramp) {
    const FRotator Rotation(PitchDegrees,0,0);
    Ramp.Normal=Rotation.RotateVector(FVector::UpVector);
    if (Ramp.Normal.Z<=UE_KINDA_SMALL_NUMBER) return false;
    const FVector Centre(0,0,-Extent.Z/Ramp.Normal.Z);
    Ramp.Top=Centre+Ramp.Normal*Extent.Z;
    Ramp.Uphill=FVector(-Ramp.Normal.X,-Ramp.Normal.Y,0).GetSafeNormal();
    Ramp.Rise=-FVector::DotProduct(Ramp.Normal,Ramp.Uphill)/Ramp.Normal.Z;
    return MakeBox(World,Centre,Extent,Rotation)!=nullptr;
}

/** Teleport, then leave and re-enter walking so the CMC reads the floor under the new spot instead of a cached one. */
void Stand(ACharacter* Character,const FVector& Location,float Yaw) {
    auto* Move=Character->GetCharacterMovement();
    Character->SetActorLocationAndRotation(Location,FRotator(0,Yaw,0),false,nullptr,ETeleportType::TeleportPhysics);
    Move->StopMovementImmediately();
    Move->SetMovementMode(MOVE_Falling); Move->SetMovementMode(MOVE_Walking);
}

FString FloorString(const UCharacterMovementComponent* Move) {
    const auto& Floor=Move->CurrentFloor;
    return FString::Printf(TEXT("mode%d walkable%d line%d dist%.3f normal%s"),static_cast<int32>(Move->MovementMode),
        Floor.IsWalkableFloor(),Floor.bLineTrace,Floor.FloorDist,*Floor.HitResult.ImpactNormal.ToString());
}

class FDashSlopeCompletionCommand final : public IAutomationLatentCommand {
public:
    FDashSlopeCompletionCommand(FAutomationTestBase* InTest,UGameInstance* InGame,AMythicCharacter_Player* InAvatar,const FRamp& InRamp,const FVector& InExpected)
        : Test(InTest),Game(InGame),Avatar(InAvatar),Ramp(InRamp),Expected(InExpected),
          Radius(InAvatar->GetCapsuleComponent()->GetScaledCapsuleRadius()),Half(InAvatar->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()),
          Deadline(FPlatformTime::Seconds()+15.0) {}
    virtual ~FDashSlopeCompletionCommand() override {
        if (IsValid(Avatar.Get())) {
            if (auto* ASC=Cast<UMythicAbilitySystemComponent>(Avatar->GetAbilitySystemComponent()); ASC && EndedHandle.IsValid()) ASC->OnAbilityEnded.Remove(EndedHandle);
            if (auto* Traversal=Avatar->FindComponentByClass<UMythicTraversalComponent>()) Traversal->CancelTraversal();
        }
        if (Game.IsValid()) DestroyOwnedAbilityTestWorld(Game.Get());
    }
    virtual bool Update() override {
        if (FPlatformTime::Seconds()>Deadline) { Test->AddError(TEXT("dash completion exceeded its 15-second engine-frame deadline")); return true; }
        // TickTaskManager/TimerManager gate on the real engine frame. Never spin repeated World::Tick calls inside one automation update.
        if (LastEngineFrame==GFrameCounter) return false;
        LastEngineFrame=GFrameCounter;
        auto* World=Game->GetWorld();
        auto* Traversal=Avatar->FindComponentByClass<UMythicTraversalComponent>();
        auto* Move=Avatar->GetCharacterMovement();
        auto* ASC=Cast<UMythicAbilitySystemComponent>(Avatar->GetAbilitySystemComponent());
        if (!Traversal || !Move || !ASC) { Test->AddError(TEXT("dash lost its production owner")); return true; }
        if (!bStarted) {
            Start=Previous=Avatar->GetActorLocation(); FacingYaw=Avatar->GetActorRotation().Yaw;
            for (const auto& Spec:ASC->GetActivatableAbilities())
                if (Spec.SourceObject.Get()==Traversal && Spec.Ability && Spec.Ability->GetClass()==UMythicGA_SystemDash::StaticClass()) DashHandle=Spec.Handle;
            if (!Test->TestTrue(TEXT("traversal granted the production dash spec"),DashHandle.IsValid())) return true;
            EndedHandle=ASC->OnAbilityEnded.AddLambda([this](const FAbilityEndedData& Data) {
                if (Data.AbilitySpecHandle!=DashHandle || bEnded) return;
                bEnded=true; bCancelled=Data.bWasCancelled; EndedFrame=Frames;
                EndPosition=IsValid(Avatar.Get()) ? Avatar->GetActorLocation() : FVector::ZeroVector;
            });
            Test->AddInfo(FString::Printf(TEXT("Dash input fixture: local%d accept%d pending%s facing%.1f start%s floor[%s]"),
                Avatar->IsLocallyControlled(),ASC->CanAcceptAbilityInput(),*Avatar->GetPendingMovementInputVector().ToString(),FacingYaw,*Start.ToString(),*FloorString(Move)));
            // The fixture controller is a plain APlayerController, so the per-frame edge processing AMythicPlayerController::PostProcessInput runs is called here directly.
            Traversal->Dash(); ASC->ProcessAbilityInput(1.0f/60.0f,false);
            const auto* Spec=ASC->FindAbilitySpecFromHandle(DashHandle);
            bool bActive=Spec && Spec->IsActive();
            if (!bActive) {
                FGameplayTagContainer Failure;
                if (const auto* Instance=Spec ? Spec->GetPrimaryInstance() : nullptr) Instance->CanActivateAbility(DashHandle,ASC->AbilityActorInfo.Get(),nullptr,nullptr,&Failure);
                Test->AddInfo(FString::Printf(TEXT("Dodge input did not activate the dash (failure %s); activating the granted spec through TryActivateAbility"),*Failure.ToString()));
                bActive=ASC->TryActivateAbility(DashHandle);
                Spec=ASC->FindAbilitySpecFromHandle(DashHandle); bActive=bActive && Spec && Spec->IsActive();
            }
            if (!Test->TestTrue(TEXT("dash activates on the slope with no movement input"),bActive)) return true;
            bSeenSource=Move->GetRootMotionSource(TEXT("SystemDash")).IsValid();
            Test->TestTrue(TEXT("production dash installed its CMC root-motion source"),bSeenSource);
            bStarted=true;
        }
        World->Tick(LEVELTICK_All,1.0f/60.0f);
        ++Frames;
        bSeenSource|=Move->GetRootMotionSource(TEXT("SystemDash")).IsValid();
        const FVector Position=Avatar->GetActorLocation();
        MaxStep=FMath::Max(MaxStep,FVector::Distance(Position,Previous)); Previous=Position;
        const double Clear=Ramp.Clearance(Position,Radius,Half);
        MaxClearance=FMath::Max(MaxClearance,Clear); MinClearance=FMath::Min(MinClearance,Clear);
        if (!Move->IsMovingOnGround()) ++AirFrames;
        if (bEnded) ++SettledFrames;
        if (Frames>150) { Test->AddError(FString::Printf(TEXT("dash did not retire within 150 frames (ended%d cancelled%d)"),bEnded,bCancelled)); return true; }
        if (SettledFrames<30) return false;
        const FVector Delta=Position-Start;
        const double Along=FVector::DotProduct(FVector(Delta.X,Delta.Y,0),Ramp.Uphill);
        const double Lateral=(FVector(Delta.X,Delta.Y,0)-Ramp.Uphill*Along).Size();
        const double YawDrift=FRotator::NormalizeAxis(Avatar->GetActorRotation().Yaw-FacingYaw);
        const auto* Spec=ASC->FindAbilitySpecFromHandle(DashHandle);
        Test->AddInfo(FString::Printf(TEXT("Dash completed: frames%d endedFrame%d cancelled%d source%d air%d, start%s expected%s end%s final%s, along%.1f lateral%.1f maxstep%.2f clearance[%.2f..%.2f] yawdrift%.2f floor[%s]"),
            Frames,EndedFrame,bCancelled,bSeenSource,AirFrames,*Start.ToString(),*Expected.ToString(),*EndPosition.ToString(),*Position.ToString(),
            Along,Lateral,MaxStep,MinClearance,MaxClearance,YawDrift,*FloorString(Move)));
        Test->TestTrue(TEXT("production root-motion source was observed"),bSeenSource);
        Test->TestTrue(TEXT("dash ended within a second of simulated movement"),bEnded && EndedFrame<=60);
        Test->TestFalse(TEXT("dash reached its destination instead of timing out cancelled"),bCancelled);
        Test->TestTrue(TEXT("dash ended at the admitted destination"),bEnded && FVector::Distance(EndPosition,Expected)<60.0);
        Test->TestTrue(TEXT("backstep travelled uphill away from the facing"),Along>=300.0 && Lateral<30.0);
        Test->TestTrue(TEXT("successive CMC movement remained continuous rather than teleporting"),MaxStep>0.1 && MaxStep<60.0);
        Test->TestTrue(TEXT("capsule followed the slope instead of flying off it or sinking"),MaxClearance<60.0 && MinClearance>-5.0);
        Test->TestTrue(TEXT("avatar ends standing on the walkable ramp"),Move->IsMovingOnGround() && Move->CurrentFloor.IsWalkableFloor());
        Test->TestTrue(TEXT("a backstep never turns the character"),FMath::Abs(YawDrift)<5.0);
        Test->TestTrue(TEXT("completed dash releases its ability"),Spec && !Spec->IsActive());
        Test->TestFalse(TEXT("completed dash source is removed after real CMC cleanup"),Move->GetRootMotionSource(TEXT("SystemDash")).IsValid());
        Traversal->ReleaseDash(); ASC->ProcessAbilityInput(1.0f/60.0f,false);
        return true;
    }
private:
    FAutomationTestBase* Test;
    TStrongObjectPtr<UGameInstance> Game;
    TStrongObjectPtr<AMythicCharacter_Player> Avatar;
    FRamp Ramp;
    FVector Expected,Start=FVector::ZeroVector,Previous=FVector::ZeroVector,EndPosition=FVector::ZeroVector;
    float Radius,Half;
    double Deadline,FacingYaw=0;
    FGameplayAbilitySpecHandle DashHandle;
    FDelegateHandle EndedHandle;
    uint64 LastEngineFrame=MAX_uint64;
    int32 Frames=0,EndedFrame=-1,SettledFrames=0,AirFrames=0;
    double MaxStep=0,MaxClearance=-1e9,MinClearance=1e9;
    bool bStarted=false,bEnded=false,bCancelled=false,bSeenSource=false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDashBackstepsWhenIdle,
    "Mythic.Controls.DashBackstepsWhenIdle",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicDashBackstepsWhenIdle::RunTest(const FString&) {
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto* World=Game->GetWorld();
    if (!World->AreActorsInitialized()) World->InitializeActorsForPlay(FURL());
    auto* Character=World->SpawnActor<ACharacter>();
    if (!TestNotNull(TEXT("real spawned character"),Character)) return false;
    Character->SetActorRotation(FRotator(0,37,0));
    const FVector Forward=Character->GetActorForwardVector();
    const double Radians=FMath::DegreesToRadians(37.0);
    if (!TestTrue(TEXT("character faces an off-axis yaw"),FMath::Abs(Forward.X-FMath::Cos(Radians))<0.001 && FMath::Abs(Forward.Y-FMath::Sin(Radians))<0.001)) return false;
    const FVector Idle=UMythicTraversalComponent::ResolveDashDirection(Character,FVector::ZeroVector);
    const FVector Held(0.3,-0.7,0.5);
    const FVector Resolved=UMythicTraversalComponent::ResolveDashDirection(Character,Held);
    FVector Poison=FVector::ZeroVector; Poison.X=std::numeric_limits<double>::quiet_NaN();
    AddInfo(FString::Printf(TEXT("Dash direction: forward%s idle%s held%s resolved%s"),*Forward.ToString(),*Idle.ToString(),*Held.ToString(),*Resolved.ToString()));
    TestTrue(TEXT("idle dash backsteps straight away from the facing"),Idle.Equals(-Forward,0.001) && FMath::IsNearlyZero(Idle.Z));
    TestTrue(TEXT("backstep is unit length"),FMath::Abs(Idle.Size()-1.0)<0.001);
    TestTrue(TEXT("held movement wins and drops its vertical part"),Resolved.Equals(FVector(0.3,-0.7,0).GetSafeNormal(),0.001));
    TestTrue(TEXT("vertical-only input is not a held direction"),UMythicTraversalComponent::ResolveDashDirection(Character,FVector(0,0,1)).Equals(-Forward,0.001));
    TestTrue(TEXT("a NaN input is treated as no held direction"),UMythicTraversalComponent::ResolveDashDirection(Character,Poison).Equals(-Forward,0.001));
    TestTrue(TEXT("no character and no input resolves nowhere"),UMythicTraversalComponent::ResolveDashDirection(nullptr,FVector::ZeroVector).IsZero());
    TestTrue(TEXT("held movement needs no character"),UMythicTraversalComponent::ResolveDashDirection(nullptr,FVector(0,1,0)).Equals(FVector(0,1,0),0.001));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDashRouteFollowsSlope,
    "Mythic.Controls.DashRouteFollowsSlope",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicDashRouteFollowsSlope::RunTest(const FString&) {
    using namespace MythicDashSlopeTest;
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto* World=Game->GetWorld();
    auto* State=World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("authority state"),State)) return false;
    InitializeAbilityTestPlayer(State);
    auto* Avatar=InitializeAbilityTestAvatar(State);
    if (!TestNotNull(TEXT("production capsule avatar"),Avatar)) return false;
    auto* Move=Avatar->GetCharacterMovement(); auto* Capsule=Avatar->GetCapsuleComponent();
    const float Radius=Capsule->GetScaledCapsuleRadius(), Half=Capsule->GetScaledCapsuleHalfHeight();
    const double Requested=GetDefault<UMythicControlsSettings>()->DashDistance;
    if (!TestTrue(TEXT("authored dash settings are valid"),UMythicTraversalComponent::HasValidDashSettings())) return false;
    FRamp Ramp;
    if (!TestTrue(TEXT("real 25 degree ramp"),MakeRamp(World,25,FVector(600,500,10),Ramp))) return false;
    const FVector Flat(0,3000,0);
    if (!TestNotNull(TEXT("real flat floor beside the ramp"),MakeBox(World,Flat+FVector(0,0,-10),FVector(600,500,10)))) return false;
    AddInfo(FString::Printf(TEXT("Ramp: normal%s top%s uphill%s rise%.4f requested%.1f capsule%.1fx%.1f"),
        *Ramp.Normal.ToString(),*Ramp.Top.ToString(),*Ramp.Uphill.ToString(),Ramp.Rise,Requested,Radius,Half));
    if (!TestTrue(TEXT("ramp rises tan(25) per horizontal centimetre along X"),FMath::Abs(Ramp.Rise-FMath::Tan(FMath::DegreesToRadians(25.0)))<0.001 && FMath::Abs(Ramp.Uphill.Y)<0.001)) return false;

    Stand(Avatar,FVector(0,0,Ramp.RestZ(0,0,Radius,Half)),0);
    const FVector Start=Avatar->GetActorLocation();
    const auto& Floor=Move->CurrentFloor;
    AddInfo(FString::Printf(TEXT("Ramp stand: start%s floor[%s]"),*Start.ToString(),*FloorString(Move)));
    if (!TestTrue(TEXT("CMC stands on the tilted floor"),Move->IsMovingOnGround() && Floor.IsWalkableFloor() && !Floor.bLineTrace)) return false;
    TestTrue(TEXT("floor normal is the 25 degree ramp"),FMath::Abs(Floor.HitResult.ImpactNormal.Z-Ramp.Normal.Z)<0.01 && Floor.HitResult.ImpactNormal.Z<0.95);
    TestTrue(TEXT("avatar rests inside the CMC floor band"),Floor.FloorDist>=UCharacterMovementComponent::MIN_FLOOR_DIST-0.3f && Floor.FloorDist<=UCharacterMovementComponent::MAX_FLOOR_DIST+0.3f);

    FVector Destination;
    const bool bUp=UMythicTraversalComponent::BuildDashDestination(Avatar,Ramp.Uphill,Destination);
    AddInfo(FString::Printf(TEXT("Uphill: ok%d destination%s dist2d%.2f rise%.2f expectedRise%.2f restZ%.2f"),bUp,*Destination.ToString(),
        FVector::Dist2D(Start,Destination),Destination.Z-Start.Z,Requested*Ramp.Rise,Ramp.RestZ(Destination.X,Destination.Y,Radius,Half)));
    if (TestTrue(TEXT("uphill dash is admitted from a resting capsule"),bUp)) {
        TestTrue(TEXT("uphill dash covers the full authored distance"),FMath::Abs(FVector::Dist2D(Start,Destination)-Requested)<5.0);
        TestTrue(TEXT("uphill destination climbs with the slope"),FMath::Abs((Destination.Z-Start.Z)-Requested*Ramp.Rise)<20.0);
        TestTrue(TEXT("uphill destination sits on the ramp floor"),FMath::Abs(Destination.Z-Ramp.RestZ(Destination.X,Destination.Y,Radius,Half))<6.0);
    }
    const bool bDown=UMythicTraversalComponent::BuildDashDestination(Avatar,-Ramp.Uphill,Destination);
    AddInfo(FString::Printf(TEXT("Downhill: ok%d destination%s dist2d%.2f drop%.2f expectedDrop%.2f restZ%.2f"),bDown,*Destination.ToString(),
        FVector::Dist2D(Start,Destination),Destination.Z-Start.Z,-Requested*Ramp.Rise,Ramp.RestZ(Destination.X,Destination.Y,Radius,Half)));
    if (TestTrue(TEXT("downhill dash is admitted"),bDown)) {
        TestTrue(TEXT("downhill dash covers the full authored distance"),FMath::Abs(FVector::Dist2D(Start,Destination)-Requested)<5.0);
        TestTrue(TEXT("downhill destination drops with the slope"),FMath::Abs((Destination.Z-Start.Z)+Requested*Ramp.Rise)<20.0);
        TestTrue(TEXT("downhill destination sits on the ramp floor"),FMath::Abs(Destination.Z-Ramp.RestZ(Destination.X,Destination.Y,Radius,Half))<6.0);
    }
    const FVector WallCentre=Ramp.Uphill*130+FVector(0,0,Ramp.SurfaceZ(Ramp.Uphill.X*130,0)+100);
    if (!TestNotNull(TEXT("real wall across the ramp 120cm ahead"),MakeBox(World,WallCentre,FVector(10,250,150)))) return false;
    const bool bWall=UMythicTraversalComponent::BuildDashDestination(Avatar,Ramp.Uphill,Destination);
    const double WallDist=FVector::Dist2D(Start,Destination);
    AddInfo(FString::Printf(TEXT("Wall: ok%d destination%s dist2d%.2f"),bWall,*Destination.ToString(),WallDist));
    TestTrue(TEXT("wall across the ramp truncates or rejects the dash"),!bWall || (WallDist>=40.0 && WallDist<=100.0));
    if (bWall) TestTrue(TEXT("truncated route stops a capsule radius short of the wall face"),FMath::Abs(WallDist-(120.0-Radius-2.0))<4.0);

    Stand(Avatar,Flat+FVector(-100,0,Half+2.15),0);
    const FVector FlatStart=Avatar->GetActorLocation();
    AddInfo(FString::Printf(TEXT("Flat stand: start%s floor[%s]"),*FlatStart.ToString(),*FloorString(Move)));
    if (!TestTrue(TEXT("CMC stands on the flat floor"),Move->IsMovingOnGround() && Floor.IsWalkableFloor() && Floor.HitResult.ImpactNormal.Z>0.999)) return false;
    if (!TestNotNull(TEXT("real 30cm step in the path"),MakeBox(World,Flat+FVector(150,0,15),FVector(20,100,15)))) return false;
    const bool bStep=UMythicTraversalComponent::BuildDashDestination(Avatar,FVector::ForwardVector,Destination);
    AddInfo(FString::Printf(TEXT("Step: ok%d destination%s dist2d%.2f z%.2f expectedZ%.2f"),bStep,*Destination.ToString(),FVector::Dist2D(FlatStart,Destination),Destination.Z,Half+UCharacterMovementComponent::MIN_FLOOR_DIST));
    if (TestTrue(TEXT("a step below MaxStepHeight does not stop the dash"),bStep)) {
        TestTrue(TEXT("dash over the step keeps its full distance"),FMath::Abs(FVector::Dist2D(FlatStart,Destination)-Requested)<1.0);
        TestTrue(TEXT("dash over the step lands on the floor beyond it"),FMath::Abs(Destination.Z-(Half+UCharacterMovementComponent::MIN_FLOOR_DIST))<2.0);
    }
    if (!TestNotNull(TEXT("real 80cm block 70cm ahead"),MakeBox(World,Flat+FVector(-20,0,40),FVector(10,100,40)))) return false;
    const bool bBlock=UMythicTraversalComponent::BuildDashDestination(Avatar,FVector::ForwardVector,Destination);
    AddInfo(FString::Printf(TEXT("Block: ok%d destination%s dist2d%.2f"),bBlock,*Destination.ToString(),FVector::Dist2D(FlatStart,Destination)));
    TestFalse(TEXT("a wall inside 40cm rejects the dash"),bBlock);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDashCompletesOnSlope,
    "Mythic.Controls.DashCompletesOnSlope",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicDashCompletesOnSlope::RunTest(const FString&) {
    using namespace MythicDashSlopeTest;
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    bool bLatentOwnsWorld=false;
    ON_SCOPE_EXIT { if (!bLatentOwnsWorld) DestroyOwnedAbilityTestWorld(Game); };
    auto* World=Game->GetWorld();
    auto* State=World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("authority state"),State)) return false;
    InitializeAbilityTestPlayer(State);
    auto* Avatar=InitializeAbilityTestAvatar(State);
    if (!TestNotNull(TEXT("real movable character"),Avatar)) return false;
    FRamp Ramp;
    if (!TestTrue(TEXT("real 25 degree ramp"),MakeRamp(World,25,FVector(600,500,10),Ramp))) return false;
    World->GetWorldSettings()->NotifyBeginPlay();
    if (!TestTrue(TEXT("fixture begins normal actor lifecycle"),World->HasBegunPlay() && Avatar->HasActorBegunPlay())) return false;
    auto* Move=Avatar->GetCharacterMovement(); auto* Capsule=Avatar->GetCapsuleComponent();
    const float Radius=Capsule->GetScaledCapsuleRadius(), Half=Capsule->GetScaledCapsuleHalfHeight();
    // Face downhill so the idle backstep must climb: the old horizontal sweep rejected this route within centimetres.
    const FVector Downhill=-Ramp.Uphill;
    Stand(Avatar,FVector(0,0,Ramp.RestZ(0,0,Radius,Half)),static_cast<float>(Downhill.Rotation().Yaw));
    const FVector Start=Avatar->GetActorLocation();
    AddInfo(FString::Printf(TEXT("Slope stand: start%s forward%s uphill%s floor[%s]"),*Start.ToString(),*Avatar->GetActorForwardVector().ToString(),*Ramp.Uphill.ToString(),*FloorString(Move)));
    if (!TestTrue(TEXT("CMC stands on the tilted floor"),Move->IsMovingOnGround() && Move->CurrentFloor.IsWalkableFloor() && Move->CurrentFloor.HitResult.ImpactNormal.Z<0.95)) return false;
    if (!TestTrue(TEXT("avatar faces downhill"),Avatar->GetActorForwardVector().Equals(Downhill,0.01))) return false;
    const FVector Backstep=UMythicTraversalComponent::ResolveDashDirection(Avatar,FVector::ZeroVector);
    if (!TestTrue(TEXT("idle dash direction is the uphill backstep"),Backstep.Equals(Ramp.Uphill,0.01))) return false;
    FVector Expected;
    if (!TestTrue(TEXT("production route admits the uphill backstep before input"),UMythicTraversalComponent::BuildDashDestination(Avatar,Backstep,Expected))) return false;
    AddInfo(FString::Printf(TEXT("Expected destination%s dist2d%.2f rise%.2f"),*Expected.ToString(),FVector::Dist2D(Start,Expected),Expected.Z-Start.Z));
    if (!TestTrue(TEXT("admitted route climbs uphill"),FVector::DotProduct(Expected-Start,Ramp.Uphill)>300.0 && Expected.Z-Start.Z>100.0)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FDashSlopeCompletionCommand(this,Game,Avatar,Ramp,Expected));
    bLatentOwnsWorld=true;
    return true;
}

#endif
