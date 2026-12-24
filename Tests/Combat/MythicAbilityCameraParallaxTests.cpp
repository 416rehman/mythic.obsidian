#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Player/MythicAbilityIntentComponent.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GameFramework/Character.h"
#include "Mass/MythicCombatContactProxySubsystem.h"
#include "Mass/MythicNpcPresentation.h"
#include "Misc/ScopeExit.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAbilityCameraParallaxTest,"Mythic.Combat.Abilities.CameraParallax",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicAbilityCameraParallaxTest::RunTest(const FString&) {
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto* World=Game->GetWorld();
    World->InitializeActorsForPlay(FURL());
    auto* Source=World->SpawnActor<AActor>();
    const FVector Eye(0,0,200),Camera=Eye+FVector(-300,100,150),AimPoint=Eye+FVector(800,0,0);
    const FVector Ray=(AimPoint-Camera).GetSafeNormal();
    const auto AddWall=[&](FVector Location,FVector Extent) {
        auto* Wall=World->SpawnActor<AActor>(); auto* Box=NewObject<UBoxComponent>(Wall);
        Wall->SetRootComponent(Box); Wall->AddInstanceComponent(Box); Box->SetBoxExtent(Extent);
        Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly); Box->SetCollisionObjectType(ECC_WorldStatic);
        Box->SetCollisionResponseToAllChannels(ECR_Ignore); Box->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
        Box->RegisterComponent(); Wall->SetActorLocation(Location); return Wall;
    };
    auto* Target=AddWall(AimPoint,FVector(1,200,200));
    FVector Direction;
    TestTrue(TEXT("offset third-person camera converges on the visible point"),UMythicAbilityIntentComponent::ResolveCameraAim(World,Source,Eye,Camera,Ray,1200,Direction));
    TestTrue(TEXT("wire direction originates at pawn eyes, removing camera parallax"),Direction.Equals(FVector::ForwardVector,0.001));
    TestFalse(TEXT("raw camera direction is measurably different from accepted eye direction"),Ray.Equals(Direction,0.01));
    auto* Obstruction=AddWall(Camera+Ray*50,FVector(10,20,20));
    TestFalse(TEXT("obstacle between camera and player cannot fire backwards"),UMythicAbilityIntentComponent::ResolveCameraAim(World,Source,Eye,Camera,Ray,1200,Direction));
    TestTrue(TEXT("rejected sample clears the output"),Direction.IsZero());
    Obstruction->Destroy(); Target->Destroy();
    TestTrue(TEXT("clear sky supplies one bounded normalized ray"),UMythicAbilityIntentComponent::ResolveCameraAim(World,Source,Eye,Camera,Ray,1200,Direction) && Direction.IsNormalized());
    TestFalse(TEXT("missing local range is rejected"),UMythicAbilityIntentComponent::ResolveCameraAim(World,Source,Eye,Camera,Ray,0,Direction));
    TestFalse(TEXT("camera beyond the fixed local distance limit is rejected"),UMythicAbilityIntentComponent::ResolveCameraAim(World,Source,Eye,Eye+FVector(11000,0,0),-FVector::ForwardVector,1200,Direction));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAimAtBodyTest,"Mythic.Combat.Abilities.AimAtBody",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)

bool FMythicAimAtBodyTest::RunTest(const FString&) {
    return RunNpcTest(*this, [](FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
        auto& World = *Fixture.World;
        const auto Entity = Fixture.Place(MythicTestIdentity::GuardRole());
        auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
        auto* Screen = World.GetSubsystem<UMythicNpcPresentationSubsystem>();
        if (!Views || !Screen) return false;
        Views->Publish(*Fixture.Manager, *Fixture.Living, Entity);
        const auto* View = Views->Find(Entity);
        if (!Test.TestNotNull(TEXT("the guard is published"), View)) return false;
        const auto Instance = View->Frame.Instance;
        const auto Body = View->ContactAt(UMythicClockSubsystem::Now(World));
        auto* Source = World.SpawnActor<AActor>();
        const FVector Eye = Body.Center + FVector(-250, 0, 90), Camera = Eye + FVector(-350, 60, 90);
        const FVector Ray = (Body.Center - Camera).GetSafeNormal();
        const auto AimsAt = [&](const FVector& Point) {
            FVector Direction;
            return UMythicAbilityIntentComponent::ResolveCameraAim(&World, Source, Eye, Camera, Ray, 1200, Direction)
                && Direction.Equals((Point - Eye).GetSafeNormal(), .001);
        };
        Test.TestFalse(TEXT("a body that is not on screen cannot be aimed at"), AimsAt(Body.Center));
        Screen->Stationary.Add(Instance, {});
        ON_SCOPE_EXIT { Screen->Stationary.Remove(Instance); };
        Test.TestTrue(TEXT("the aim goes to the body under the crosshair"), AimsAt(Body.Center));

        auto* Contacts = World.GetSubsystem<UMythicCombatContactProxySubsystem>();
        // Collision follows the body in steps, so the ray can reach it first.
        const FVector Lagging = Body.Center - Ray * 30.;
        Contacts->SyncCandidates({{Entity, {}, Lagging, Body.Radius, Body.HalfHeight, 0.f, true, 0.f}},
            GetDefault<UMythicCombatSettings>()->ContactProxy);
        Test.TestTrue(TEXT("the guard has a collision body"), Contacts->HasProxyForEntity(Entity));
        Test.TestTrue(TEXT("the aim goes to the guard, not to the shared actor NPCs collide through"), AimsAt(Body.Center));

        auto* Player = World.SpawnActor<ACharacter>();
        Player->GetCapsuleComponent()->SetCollisionProfileName(UCollisionProfile::Pawn_ProfileName);
        Player->SetActorLocation(FMath::Lerp(Eye, Body.Center, .5) - FVector::UpVector * 20.);
        Test.TestTrue(TEXT("a nearer player is aimed at first"), AimsAt(Player->GetActorLocation()));
        Player->SetActorLocation(Camera + Ray * 120.);
        return Test.TestTrue(TEXT("someone behind the player does not draw the aim"), AimsAt(Body.Center));
    });
}
#endif
