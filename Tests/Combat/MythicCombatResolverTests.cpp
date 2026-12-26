#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"

#include "AI/Mounts/MythicRiddenPawn.h"
#include "AI/Party/PartySubsystem.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicCombatContactProxySubsystem.h"
#include "Mass/Processors/CombatContactProxyProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassExecutor.h"
#include "MassLODSubsystem.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavigationProcessors.h"
#include "MassNavigationSubsystem.h"
#include "MassProcessingContext.h"
#include "Misc/ScopeExit.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"

namespace {
void RunMassProcessor(UWorld &World, FMassEntityManager &Manager, UMassProcessor *Processor) {
    if (!Processor->IsInitialized()) {
        Processor->CallInitialize(&World, Manager.AsShared());
    }
    UE::Mass::FProcessingContext Context(Manager.AsShared(), World.GetDeltaSeconds());
    UE::Mass::Executor::Run(*Processor, Context);
}

FMassEntityHandle CreateResolverAgent(FMassEntityManager &Manager, UMythicPersistentNPCRegistry *People,
                                      const FVector &FeetLocation, float Radius, float HalfHeight,
                                      FMythicFactionId Faction, bool bDead, FMythicEntityId &OutEntityId) {
    const UScriptStruct *Composition[] = {
        FMythicIdentityFragment::StaticStruct(),
        FMythicConditionFragment::StaticStruct(),
        FMythicNPCTag::StaticStruct(),
        FTransformFragment::StaticStruct(),
        FAgentRadiusFragment::StaticStruct(),
        FMythicCombatCapsuleFragment::StaticStruct(),
        FMassVelocityFragment::StaticStruct(),
        FMassNavigationObstacleGridCellLocationFragment::StaticStruct(),
        FMythicPsychodynamicFragment::StaticStruct()
    };
    const FMassArchetypeHandle Archetype = Manager.CreateArchetype(MakeArrayView(Composition));
    const FMassEntityHandle Entity = Manager.CreateEntity(Archetype);
    FMythicIdentityFragment &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    auto& Inputs = MythicTestIdentity::Edit(Identity);
    Inputs.RoleTag = MythicTestIdentity::BanditRole();
    Inputs.Faction = Faction;
    Inputs.TrueFaction = Faction;
    Inputs.NameSeed = GetTypeHash(FeetLocation);
    Inputs.EntityId = People
        ? People->AllocateEntityIdentity(Identity.GetNameSeed(), EMythicEntityIdentityProvenance::Runtime)
        : FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    OutEntityId = Identity.GetEntityId();

    Manager.GetFragmentDataChecked<FTransformFragment>(Entity).SetTransform(FTransform(FeetLocation));
    Manager.GetFragmentDataChecked<FAgentRadiusFragment>(Entity).Radius = Radius;
    FMythicCombatCapsuleFragment &Capsule = Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Entity);
    Capsule.Radius = Radius;
    Capsule.HalfHeight = HalfHeight;
    Capsule.CenterHeightOffset = HalfHeight;

    if (bDead) {
        Manager.GetFragmentDataChecked<FMythicConditionFragment>(Entity).Values.Life.Phase = EMythicLifePhase::Dead;
        Manager.AddTagToEntity(Entity, FMythicDeadTag::StaticStruct());
    }
    return Entity;
}

AActor *SpawnWallActor(UWorld &World, const FVector &Center, const FVector &Extent) {
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AActor *Wall = World.SpawnActor<AActor>(Params);
    if (!Wall) {
        return nullptr;
    }
    UBoxComponent *Box = NewObject<UBoxComponent>(Wall);
    Box->SetBoxExtent(Extent);
    Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Box->SetCollisionResponseToAllChannels(ECR_Ignore);
    Box->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Box->SetCollisionObjectType(ECC_WorldStatic);
    Wall->SetRootComponent(Box);
    Box->RegisterComponent();
    Wall->SetActorLocation(Center);
    return Wall;
}

AActor *SpawnPawnCapsuleActor(UWorld &World, const FVector &Center, float Radius, float HalfHeight) {
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AActor *Actor = World.SpawnActor<AActor>(Params);
    if (!Actor) {
        return nullptr;
    }
    UCapsuleComponent *Capsule = NewObject<UCapsuleComponent>(Actor);
    Capsule->InitCapsuleSize(Radius, HalfHeight);
    Capsule->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Capsule->SetCollisionObjectType(ECC_Pawn);
    Capsule->SetCollisionResponseToAllChannels(ECR_Block);
    Capsule->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
    Actor->SetRootComponent(Capsule);
    Capsule->RegisterComponent();
    Actor->SetActorLocation(Center);
    return Actor;
}

struct FProxyTestFixture {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    APlayerController *ViewerController = nullptr;
    ACharacter *ViewerPawn = nullptr;
    uint64 CreatedFrame = 0;

    bool Start() {
        Game->InitializeStandalone();
        UWorld *World = Game->GetWorld();
        if (!World || !World->SetGameMode(FURL())) {
            return false;
        }
        World->InitializeActorsForPlay(FURL());
        CreatedFrame = GFrameCounter;

        ViewerController = World->SpawnActor<APlayerController>();
        ViewerPawn = World->SpawnActor<ACharacter>(ACharacter::StaticClass(), FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator);
        if (!ViewerController || !ViewerPawn) {
            return false;
        }
        ViewerController->Possess(ViewerPawn);
        ViewerController->SetViewTarget(ViewerPawn);
        ViewerController->SetControlRotation(FRotator::ZeroRotator);
        return ViewerController->GetPawn() == ViewerPawn;
    }

    ~FProxyTestFixture() {
        DestroyOwnedAbilityTestWorld(Game.Get());
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCombatResolverParityTest,
    "Mythic.Combat.Resolver.MeleeAimedAoEParity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCombatResolverParityTest::RunTest(const FString &Parameters) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };

    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("world initializes"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());

    UMassEntitySubsystem *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    UMassNavigationSubsystem *Nav = World->GetSubsystem<UMassNavigationSubsystem>();
    UMythicLivingWorldSubsystem *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    UMythicActionEventSubsystem *Actions = World->GetSubsystem<UMythicActionEventSubsystem>();
    UMythicPersistentNPCRegistry *People = Living ? Living->GetPersistentNPCRegistry() : nullptr;
    if (!TestTrue(TEXT("subsystems available"), Mass && Nav && Living && Actions && People)) {
        return false;
    }

    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    const float Radius = Settings->CombatQuery.DefaultCapsuleRadiusCm;
    const float HalfHeight = Settings->CombatQuery.DefaultCapsuleHalfHeightCm;

    const FVector MassOrigin(0.0, 0.0, 0.0);
    const FVector RefOrigin(50000.0, 0.0, 0.0);
    const FVector AimHeightOffset(0.0, 0.0, HalfHeight);

    const FMythicFactionId HostileFaction = Living->GetFactionDatabase()
        ? Living->GetFactionDatabase()->FindFactionId(Living->GetRoleCatalog().EnemyFaction)
        : FMythicFactionId();

    FMassEntityManager &Manager = Mass->GetMutableEntityManager();
    FMythicEntityId TargetFrontId, TargetWallId, TargetLateralId, TargetDeadId, SharedId;
    const FMassEntityHandle MassFront = CreateResolverAgent(Manager, People, MassOrigin + FVector(120.0, 0.0, 0.0), Radius, HalfHeight, HostileFaction, false, TargetFrontId);
    const FMassEntityHandle MassBehindWall = CreateResolverAgent(Manager, People, MassOrigin + FVector(380.0, 0.0, 0.0), Radius, HalfHeight, HostileFaction, false, TargetWallId);
    const FMassEntityHandle MassLateral = CreateResolverAgent(Manager, People, MassOrigin + FVector(0.0, 300.0, 0.0), Radius, HalfHeight, HostileFaction, false, TargetLateralId);
    CreateResolverAgent(Manager, People, MassOrigin + FVector(90.0, 0.0, 0.0), Radius, HalfHeight, HostileFaction, true, TargetDeadId);
    const FMassEntityHandle SharedMass = CreateResolverAgent(Manager, People, MassOrigin + FVector(-140.0, 0.0, 0.0), Radius, HalfHeight, HostileFaction, false, SharedId);

    AActor *PhysicsTarget = SpawnPawnCapsuleActor(*World, MassOrigin + FVector(-140.0, 0.0, HalfHeight), Radius, HalfHeight);
    if (!TestNotNull(TEXT("reference capsule with a Mass identity"), PhysicsTarget)) {
        return false;
    }
    auto *Life = NewObject<UMythicLifeComponent>(PhysicsTarget);
    Life->RegisterComponent();
    Life->BindEntityIdentity(SharedId, SharedMass);

    SpawnWallActor(*World, MassOrigin + FVector(250.0, 0.0, HalfHeight), FVector(10.0, 200.0, 150.0));
    SpawnWallActor(*World, RefOrigin + FVector(250.0, 0.0, HalfHeight), FVector(10.0, 200.0, 150.0));

    AActor *RefFront = SpawnPawnCapsuleActor(*World, RefOrigin + FVector(120.0, 0.0, HalfHeight), Radius, HalfHeight);
    AActor *RefBehindWall = SpawnPawnCapsuleActor(*World, RefOrigin + FVector(380.0, 0.0, HalfHeight), Radius, HalfHeight);
    AActor *RefLateral = SpawnPawnCapsuleActor(*World, RefOrigin + FVector(0.0, 300.0, HalfHeight), Radius, HalfHeight);
    if (!TestTrue(TEXT("reference actors spawned"), RefFront && RefBehindWall && RefLateral)) {
        return false;
    }

    RunMassProcessor(*World, Manager, NewObject<UMassNavigationObstacleGridProcessor>(World));
    Manager.FlushCommands();

    FMythicCombatQueryFilter MassOnlyFilter;
    MassOnlyFilter.bIncludeMassEntities = true;
    MassOnlyFilter.bIncludeActors = false;
    MassOnlyFilter.bExcludeDead = true;

    FMythicCombatQueryFilter ActorOnlyFilter;
    ActorOnlyFilter.bIncludeMassEntities = false;
    ActorOnlyFilter.bIncludeActors = true;
    ActorOnlyFilter.bExcludeDead = true;

    // Melee parity (zero-length weapon hit sample)
    FMythicWeaponHitSample MassSample;
    MassSample.AttackerTransform = FTransform(MassOrigin);
    MassSample.LocalOffset = FVector(100.0, 0.0, HalfHeight);
    MassSample.SweepEndLocalOffset = MassSample.LocalOffset;
    MassSample.Radius = 90.0f;

    FMythicWeaponHitSample RefSample = MassSample;
    RefSample.AttackerTransform = FTransform(RefOrigin);

    TArray<FMythicCombatQueryHit> MassCombat, MassResources, RefCombat, RefResources;
    FMythicCombatQueryResolver::QueryWeaponHitSample(*World, MassSample, MassOnlyFilter, MassCombat, MassResources);
    FMythicCombatQueryResolver::QueryWeaponHitSample(*World, RefSample, ActorOnlyFilter, RefCombat, RefResources);
    TestEqual(TEXT("melee hits match physics count (excluding dead)"), MassCombat.Num(), 1);
    TestEqual(TEXT("melee physics count"), RefCombat.Num(), 1);
    if (MassCombat.Num() == 1 && RefCombat.Num() == 1) {
        TestEqual(TEXT("melee Mass hit selects front agent"), MassCombat[0].EntityId, TargetFrontId);
        TestTrue(TEXT("melee hit distance matches"), FMath::IsNearlyEqual(MassCombat[0].Distance, RefCombat[0].Distance, 1.0f));
    }

    // Swept melee parity
    TArray<FMythicCombatQueryHit> MassSweepHits, RefSweepHits;
    FMythicCombatQueryResolver::QuerySweep(*World, MassOrigin + AimHeightOffset, MassOrigin + AimHeightOffset + FVector(120.0, 0.0, 0.0), 30.0f, MassOnlyFilter, MassSweepHits);
    FMythicCombatQueryResolver::QuerySweep(*World, RefOrigin + AimHeightOffset, RefOrigin + AimHeightOffset + FVector(120.0, 0.0, 0.0), 30.0f, ActorOnlyFilter, RefSweepHits);
    TestEqual(TEXT("sweep hits match reference"), MassSweepHits.Num(), RefSweepHits.Num());
    if (!MassSweepHits.IsEmpty() && !RefSweepHits.IsEmpty()) {
        TestTrue(TEXT("sweep distance within 2cm"), FMath::IsNearlyEqual(MassSweepHits[0].Distance, RefSweepHits[0].Distance, 2.0f));
    }

    // Aimed ray parity (unoccluded + occluded behind wall)
    FMythicCombatQueryHit MassRayHit, RefRayHit;
    float MassBlockDist = 0.0f, RefBlockDist = 0.0f;
    const bool bMassRay = FMythicCombatQueryResolver::QueryRay(*World, MassOrigin + AimHeightOffset, MassOrigin + AimHeightOffset + FVector(200.0, 0.0, 0.0), MassOnlyFilter, MassRayHit, &MassBlockDist);
    const bool bRefRay = FMythicCombatQueryResolver::QueryRay(*World, RefOrigin + AimHeightOffset, RefOrigin + AimHeightOffset + FVector(200.0, 0.0, 0.0), ActorOnlyFilter, RefRayHit, &RefBlockDist);
    TestTrue(TEXT("aimed ray hits Mass agent"), bMassRay);
    TestTrue(TEXT("aimed ray hits Physics agent"), bRefRay);
    if (bMassRay && bRefRay) {
        TestTrue(TEXT("aimed ray distance matches physics reference"), FMath::IsNearlyEqual(MassRayHit.Distance, RefRayHit.Distance, 1.5f));
        const FVector MassLocalImpact = MassRayHit.ImpactPoint - MassOrigin;
        const FVector RefLocalImpact = RefRayHit.ImpactPoint - RefOrigin;
        TestTrue(TEXT("aimed ray impact point matches physics reference"), MassLocalImpact.Equals(RefLocalImpact, 2.0));
    }

    FMythicCombatQueryHit WallMassRayHit, WallRefRayHit;
    float WallMassBlockDist = 0.0f, WallRefBlockDist = 0.0f;
    const bool bWallMass = FMythicCombatQueryResolver::QueryRay(*World, MassOrigin + AimHeightOffset + FVector(180.0, 0.0, 0.0), MassOrigin + AimHeightOffset + FVector(450.0, 0.0, 0.0), MassOnlyFilter, WallMassRayHit, &WallMassBlockDist);
    const bool bWallRef = FMythicCombatQueryResolver::QueryRay(*World, RefOrigin + AimHeightOffset + FVector(180.0, 0.0, 0.0), RefOrigin + AimHeightOffset + FVector(450.0, 0.0, 0.0), ActorOnlyFilter, WallRefRayHit, &WallRefBlockDist);
    TestFalse(TEXT("wall blocks Mass ray behind cover"), bWallMass);
    TestFalse(TEXT("wall blocks Physics ray behind cover"), bWallRef);
    TestTrue(TEXT("blocking wall distance matches"), FMath::IsNearlyEqual(WallMassBlockDist, WallRefBlockDist, 1.5f));

    // AoE sphere parity (full 360 without LOS, full 360 with LOS, and 60-deg cone)
    TArray<FMythicCombatQueryHit> MassAoE, RefAoE;
    FMythicCombatQueryResolver::QuerySphere(*World, MassOrigin + AimHeightOffset, 450.0f, MassOnlyFilter, MassAoE);
    FMythicCombatQueryResolver::QuerySphere(*World, RefOrigin + AimHeightOffset, 450.0f, ActorOnlyFilter, RefAoE);
    // Mass arena has M1, M2, M3, M5 (M4 is dead); check Mass targets at positive X/Y vs Ref at +50000
    FMythicCombatQueryFilter ForwardSphereMass = MassOnlyFilter;
    ForwardSphereMass.bUseCone = true;
    ForwardSphereMass.bHorizontalCone = true;
    ForwardSphereMass.ConeDirection = FVector::ForwardVector;
    ForwardSphereMass.ConeCosine = FMath::Cos(FMath::DegreesToRadians(95.0f));
    FMythicCombatQueryFilter ForwardSphereRef = ForwardSphereMass;
    ForwardSphereRef.bIncludeMassEntities = false;
    ForwardSphereRef.bIncludeActors = true;

    FMythicCombatQueryResolver::QuerySphere(*World, MassOrigin + AimHeightOffset, 450.0f, ForwardSphereMass, MassAoE);
    FMythicCombatQueryResolver::QuerySphere(*World, RefOrigin + AimHeightOffset, 450.0f, ForwardSphereRef, RefAoE);
    TestEqual(TEXT("half-space AoE hits M1, M2, M3 equally"), MassAoE.Num(), RefAoE.Num());
    TestEqual(TEXT("half-space AoE hit count"), MassAoE.Num(), 3);

    ForwardSphereMass.bRequireLineOfSight = true;
    ForwardSphereRef.bRequireLineOfSight = true;
    FMythicCombatQueryResolver::QuerySphere(*World, MassOrigin + AimHeightOffset, 450.0f, ForwardSphereMass, MassAoE);
    FMythicCombatQueryResolver::QuerySphere(*World, RefOrigin + AimHeightOffset, 450.0f, ForwardSphereRef, RefAoE);
    TestEqual(TEXT("LOS AoE excludes M2 behind wall on both paths"), MassAoE.Num(), RefAoE.Num());
    TestEqual(TEXT("LOS AoE count"), MassAoE.Num(), 2);

    ForwardSphereMass.ConeCosine = FMath::Cos(FMath::DegreesToRadians(30.0f));
    ForwardSphereRef.ConeCosine = ForwardSphereMass.ConeCosine;
    FMythicCombatQueryResolver::QuerySphere(*World, MassOrigin + AimHeightOffset, 450.0f, ForwardSphereMass, MassAoE);
    FMythicCombatQueryResolver::QuerySphere(*World, RefOrigin + AimHeightOffset, 450.0f, ForwardSphereRef, RefAoE);
    TestEqual(TEXT("cone AoE excludes lateral M3 on both paths"), MassAoE.Num(), RefAoE.Num());
    TestEqual(TEXT("cone AoE count"), MassAoE.Num(), 1);

    const FVector SharedCenter = PhysicsTarget->GetActorLocation();
    TArray<FMythicCombatQueryHit> GridHits;
    FMythicCombatQueryResolver::QuerySphere(*World, SharedCenter, Radius, MassOnlyFilter, GridHits);
    if (TestEqual(TEXT("One grid contact with a bound life record"), GridHits.Num(), 1)) {
        TestFalse(TEXT("The grid never hands out a life record's actor"), GridHits[0].Actor.IsValid());
        TestEqual(TEXT("The grid keeps the Mass identity"), GridHits[0].EntityId, SharedId);
    }

    FMythicCombatQueryFilter UnifiedFilter;
    UnifiedFilter.bIncludeMassEntities = true;
    UnifiedFilter.bIncludeActors = true;
    UnifiedFilter.bExcludeDead = true;
    TArray<FMythicCombatQueryHit> DedupHits;
    FMythicCombatQueryResolver::QuerySphere(*World, SharedCenter, Radius, UnifiedFilter, DedupHits);
    TestEqual(TEXT("Mass and Chaos target deduplicates to 1 hit"), DedupHits.Num(), 1);
    if (DedupHits.Num() == 1) {
        TestEqual(TEXT("dedup preserves entity id"), DedupHits[0].EntityId, SharedId);
        TestEqual(TEXT("dedup preserves actor"), DedupHits[0].Actor.Get(), PhysicsTarget);
    }

    // Context snapshot parity across melee, sweep, aimed ray, and AoE sphere
    FMythicCombatQueryContext SnapshotCtx;
    SnapshotCtx.Capture(*World);
    TestTrue(TEXT("snapshot context valid"), SnapshotCtx.IsValid());

    TArray<FMythicCombatQueryHit> CtxCombat, CtxResources, CtxSweepHits, CtxAoE;
    FMythicCombatQueryResolver::QueryWeaponHitSample(SnapshotCtx, MassSample, MassOnlyFilter, CtxCombat, CtxResources);
    TestEqual(TEXT("context melee matches World overload"), CtxCombat.Num(), MassCombat.Num());
    if (CtxCombat.Num() == 1 && MassCombat.Num() == 1) {
        TestEqual(TEXT("context melee target matches"), CtxCombat[0].EntityId, MassCombat[0].EntityId);
        TestTrue(TEXT("context melee distance matches"), FMath::IsNearlyEqual(CtxCombat[0].Distance, MassCombat[0].Distance, 0.01f));
    }

    FMythicCombatQueryResolver::QuerySweep(SnapshotCtx, MassOrigin + AimHeightOffset, MassOrigin + AimHeightOffset + FVector(120.0, 0.0, 0.0), 30.0f, MassOnlyFilter, CtxSweepHits);
    TestEqual(TEXT("context sweep count matches"), CtxSweepHits.Num(), MassSweepHits.Num());
    if (!CtxSweepHits.IsEmpty() && !MassSweepHits.IsEmpty()) {
        TestTrue(TEXT("context sweep distance matches"), FMath::IsNearlyEqual(CtxSweepHits[0].Distance, MassSweepHits[0].Distance, 0.01f));
    }

    FMythicCombatQueryHit CtxRayHit;
    float CtxBlockDist = 0.0f;
    const bool bCtxRay = FMythicCombatQueryResolver::QueryRay(SnapshotCtx, MassOrigin + AimHeightOffset, MassOrigin + AimHeightOffset + FVector(200.0, 0.0, 0.0), MassOnlyFilter, CtxRayHit, &CtxBlockDist);
    TestEqual(TEXT("context aimed ray hit matches"), bCtxRay, bMassRay);
    if (bCtxRay && bMassRay) {
        TestEqual(TEXT("context ray entity matches"), CtxRayHit.EntityId, MassRayHit.EntityId);
        TestTrue(TEXT("context ray distance matches"), FMath::IsNearlyEqual(CtxRayHit.Distance, MassRayHit.Distance, 0.01f));
    }

    FMythicCombatQueryResolver::QuerySphere(SnapshotCtx, MassOrigin + AimHeightOffset, 450.0f, ForwardSphereMass, CtxAoE);
    TestEqual(TEXT("context cone AoE count matches"), CtxAoE.Num(), MassAoE.Num());
    int32 Visited = 0;
    const auto Gather = [&](FMythicCombatQueryFilter Filter) {
        return FMythicCombatQueryResolver::VisitMassSphere(SnapshotCtx, MassOrigin + AimHeightOffset, 450.f, Filter,
            [&](FMassEntityHandle Entity, const FMythicEntityId &Id) {
                ++Visited;
                TestTrue(TEXT("The visitor keeps the visible generation and identity"),
                    CtxAoE.Num() == 1 && Entity == CtxAoE[0].MassEntity && Id == CtxAoE[0].EntityId);
            });
    };
    auto Limited = ForwardSphereMass;
    Limited.MaxResults = 1;
    TestFalse(TEXT("The visitor rejects a competing target limit"), Gather(Limited));
    TestFalse(TEXT("Actor contacts require the unified query"), Gather(UnifiedFilter));
    TestEqual(TEXT("Unsupported filters produce no partial set"), Visited, 0);
    TestTrue(TEXT("Visit the same cone with line of sight"), Gather(ForwardSphereMass));
    TestEqual(TEXT("Every matching subject reaches the selector"), Visited, CtxAoE.Num());

    TArray<FMythicCombatQueryHit> CtxDedupHits;
    FMythicCombatQueryResolver::QuerySphere(SnapshotCtx, SharedCenter, Radius, UnifiedFilter, CtxDedupHits);
    TestEqual(TEXT("context Mass and Chaos target deduplicates to 1 hit"), CtxDedupHits.Num(), 1);
    if (CtxDedupHits.Num() == 1) {
        TestEqual(TEXT("context dedup preserves entity id"), CtxDedupHits[0].EntityId, SharedId);
        TestEqual(TEXT("context dedup preserves actor"), CtxDedupHits[0].Actor.Get(), PhysicsTarget);
    }

    TArray<FMythicCombatQueryHit> CtxRefAoE;
    FMythicCombatQueryResolver::QuerySphere(SnapshotCtx, RefOrigin + AimHeightOffset, 450.0f, ForwardSphereRef, CtxRefAoE);
    TestEqual(TEXT("context outside Mass envelope falls back to real Chaos"), CtxRefAoE.Num(), RefAoE.Num());

    SnapshotCtx.Capture(*World, FMythicCombatQueryContext::EActorQueries::Direct);
    Visited = 0;
    TestTrue(TEXT("Mass contacts keep their identities without cached physics bounds"), Gather(ForwardSphereMass));
    TestEqual(TEXT("No lost Mass contacts"), Visited, CtxAoE.Num());
    FMythicCombatQueryResolver::QuerySphere(SnapshotCtx, SharedCenter, Radius, UnifiedFilter, CtxDedupHits);
    TestTrue(TEXT("A mixed query still resolves the shared actor directly"),
        CtxDedupHits.Num() == 1 && CtxDedupHits[0].EntityId == SharedId && CtxDedupHits[0].Actor.Get() == PhysicsTarget);

    // Entity-keyed relationship checks (without casting NPC actor classes)
    const FMythicEntityId PlayerId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    TestFalse(TEXT("entity self-harm check via Resolve/CanHarm"), TargetFrontId == PlayerId);
    if (HostileFaction.IsValid()) {
        Actions->GetCombatLifeStates().Upsert(TargetFrontId, {}, MassFront);
        TestTrue(TEXT("Mass entity with hostile faction resolves hostile for player"),
                 UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(World, PlayerId, TargetFrontId));
    }

    const FVector TieOrigin = AimHeightOffset - RefOrigin;
    FMythicEntityId LeftId, RightId;
    auto AddSide = [&](float Side, FMythicEntityId &Id) {
        return CreateResolverAgent(Manager, nullptr, FVector(1.5f * Radius, Side, 0) - RefOrigin,
            Radius, HalfHeight, {}, false, Id);
    };
    const auto Left = AddSide(-Radius * .5f, LeftId);
    const auto Right = AddSide(Radius * .5f, RightId);
    RunMassProcessor(*World, Manager, NewObject<UMassNavigationObstacleGridProcessor>(World));
    Manager.FlushCommands();
    const auto Expected = LeftId.GetAuthorityGuid() < RightId.GetAuthorityGuid() ? LeftId : RightId;
    FMythicWeaponHitSample Swing;
    Swing.AttackerTransform = FTransform(TieOrigin);
    Swing.Radius = Radius;
    Swing.MaxTargets = 1;
    auto CheckTie = [&] {
        SnapshotCtx.Capture(*World, FMythicCombatQueryContext::EActorQueries::Direct);
        FMythicCombatQueryResolver::QuerySphere(SnapshotCtx, TieOrigin, Radius, MassOnlyFilter, CtxAoE);
        if (CtxAoE.Num() != 2 || CtxAoE[0].EntityId != Expected || CtxAoE[0].Distance != CtxAoE[1].Distance) return false;
        FMythicCombatQueryResolver::QueryWeaponHitSample(SnapshotCtx, Swing, MassOnlyFilter, CtxCombat, CtxResources);
        FMythicCombatQueryHit Ray;
        return CtxCombat.Num() == 1 && CtxCombat[0].EntityId == Expected
            && FMythicCombatQueryResolver::QueryRay(SnapshotCtx, TieOrigin, TieOrigin + FVector(3.f * Radius, 0, 0), MassOnlyFilter, Ray)
            && Ray.EntityId == Expected;
    };
    if (!TestTrue(TEXT("A swing, area and ray agree on equal reach"), CheckTie())) return false;
    Swap(MythicTestIdentity::Edit(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Left)).EntityId,
         MythicTestIdentity::Edit(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Right)).EntityId);
    return TestTrue(TEXT("The same NPC wins after swapping Mass slots"), CheckTie());
}

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FCheckContactProxiesLatent, TSharedPtr<FProxyTestFixture>, Fixture, FAutomationTestBase*, Test);

bool FCheckContactProxiesLatent::Update() {
    constexpr int32 Side = 16;
    if (Fixture->CreatedFrame == GFrameCounter) {
        return false;
    }
    UWorld *World = Fixture->Game->GetWorld();
    UMassEntitySubsystem *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    UMythicCombatContactProxySubsystem *ProxySub = World->GetSubsystem<UMythicCombatContactProxySubsystem>();
    UMythicLivingWorldSubsystem *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    UMythicClockSubsystem *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    UMythicPersistentNPCRegistry *People = Living ? Living->GetPersistentNPCRegistry() : nullptr;
    if (!Test->TestTrue(TEXT("contact proxy subsystems active"), Mass && ProxySub && Living && Clock && People)) {
        return true;
    }

    const FMythicMassViewers &Viewers = FMythicMassViewers::Read(*World);
    if (!Test->TestEqual(TEXT("viewer registered in Mass"), Viewers.NumPlayers(), 1)) {
        return true;
    }

    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    const float Radius = Settings->CombatQuery.DefaultCapsuleRadiusCm;
    const float HalfHeight = Settings->CombatQuery.DefaultCapsuleHalfHeightCm;
    const double Now = UMythicClockSubsystem::Now(*World);

    FMassEntityManager &Manager = Mass->GetMutableEntityManager();
    FMythicEntityId StationaryId, MovingIdleId, MovingEngagedId, HydratedId, DeadId, FarId;
    const FVector ViewerPos = Fixture->ViewerPawn->GetActorLocation();

    const FMassEntityHandle Stationary = CreateResolverAgent(Manager, People, ViewerPos + FVector(300.0, 0.0, 0.0), Radius, HalfHeight, {}, false, StationaryId);
    const FMassEntityHandle MovingIdle = CreateResolverAgent(Manager, People, ViewerPos + FVector(400.0, 0.0, 0.0), Radius, HalfHeight, {}, false, MovingIdleId);
    Manager.GetFragmentDataChecked<FMassVelocityFragment>(MovingIdle).Value = FVector(120.0, 0.0, 0.0);

    const FMassEntityHandle MovingEngaged = CreateResolverAgent(Manager, People, ViewerPos + FVector(500.0, 0.0, 0.0), Radius, HalfHeight, {}, false, MovingEngagedId);
    Manager.GetFragmentDataChecked<FMassVelocityFragment>(MovingEngaged).Value = FVector(120.0, 0.0, 0.0);
    Manager.GetFragmentDataChecked<FMythicConditionFragment>(MovingEngaged).Values.Life.InCombatUntil = Now + 10.0;

    const FMassEntityHandle Hydrated = CreateResolverAgent(Manager, People, ViewerPos + FVector(200.0, 0.0, 0.0), Radius, HalfHeight, {}, false, HydratedId);
    Manager.AddTagToEntity(Hydrated, FMythicHydratedTag::StaticStruct());

    const FMassEntityHandle Dead = CreateResolverAgent(Manager, People, ViewerPos + FVector(250.0, 0.0, 0.0), Radius, HalfHeight, {}, true, DeadId);

    const double FarDist = Settings->ContactProxy.DeactivationDistanceCm + 500.0;
    const FMassEntityHandle Far = CreateResolverAgent(Manager, People, ViewerPos + FVector(FarDist, 0.0, 0.0), Radius, HalfHeight, {}, false, FarId);

    UMythicCombatContactProxyProcessor *Processor = NewObject<UMythicCombatContactProxyProcessor>(World);
    RunMassProcessor(*World, Manager, Processor);

    Test->TestEqual(TEXT("All stationary and engaged NPCs have contact"), ProxySub->GetActiveProxyCount(), 3);
    Test->TestTrue(TEXT("stationary entity receives proxy"), ProxySub->HasProxyForEntity(Stationary));
    Test->TestFalse(TEXT("moving unengaged entity skips proxy"), ProxySub->HasProxyForEntity(MovingIdle));
    Test->TestTrue(TEXT("moving engaged entity receives proxy"), ProxySub->HasProxyForEntity(MovingEngaged));
    Test->TestTrue(TEXT("Social detail preserves physical contact"), ProxySub->HasProxyForEntity(Hydrated));
    Test->TestFalse(TEXT("dead entity skips proxy"), ProxySub->HasProxyForEntity(Dead));
    Test->TestFalse(TEXT("out-of-range entity skips proxy"), ProxySub->HasProxyForEntity(Far));

    const UInstancedStaticMeshComponent *ISM = ProxySub->GetProxyComponent();
    if (Test->TestNotNull(TEXT("proxy ISM created"), ISM)) {
        Test->TestEqual(TEXT("NPC contact can be swept without blocking the camera"), ISM->GetCollisionResponseToChannel(ECC_Camera), ECR_Overlap);
        Test->TestEqual(TEXT("NPCs still block physical movement"), ISM->GetCollisionResponseToChannel(ECC_Pawn), ECR_Block);
        Test->TestFalse(TEXT("proxy ISM overlaps remain off"), ISM->GetGenerateOverlapEvents());
        Test->TestEqual(TEXT("ISM instance count matches active slots"), ISM->GetInstanceCount(), 3);
    }

    Manager.AddTagToEntity(Hydrated, FMythicRiddenTag::StaticStruct());
    Manager.AddFragmentToEntity(Hydrated, FMythicSaddleFragment::StaticStruct());
    RunMassProcessor(*World, Manager, Processor);
    Test->TestTrue(TEXT("A mount under an NPC keeps its body"), ProxySub->HasProxyForEntity(Hydrated));
    Manager.GetFragmentDataChecked<FMythicSaddleFragment>(Hydrated).Seat = GetMutableDefault<AMythicRiddenPawn>();
    RunMassProcessor(*World, Manager, Processor);
    Test->TestFalse(TEXT("The occupied seat owns the only body"), ProxySub->HasProxyForEntity(Hydrated));

    FMythicCombatQueryFilter ActorOnlyFilter;
    ActorOnlyFilter.bIncludeMassEntities = false;
    ActorOnlyFilter.bIncludeActors = true;
    ActorOnlyFilter.SourceActor = Fixture->ViewerPawn;
    TArray<FMythicCombatQueryHit> ActorHits;
    FMythicCombatQueryResolver::QuerySphere(*World, ViewerPos + FVector(300.0, 0.0, HalfHeight), 150.0f, ActorOnlyFilter, ActorHits);
    Test->TestEqual(TEXT("combat resolver ignores contact proxy ISM actor"), ActorHits.Num(), 0);

    // Direct Chaos trace hits the contact proxy and resolves back to the Mass entity
    FHitResult ProxyHit;
    const FVector TraceStart = ViewerPos + FVector(150.0, 0.0, HalfHeight);
    const FVector TraceEnd = ViewerPos + FVector(400.0, 0.0, HalfHeight);
    FCollisionQueryParams Params(SCENE_QUERY_STAT(TestProxyHit), false, Fixture->ViewerPawn);
    const bool bProxyPhysicalHit = World->LineTraceSingleByObjectType(ProxyHit, TraceStart, TraceEnd, FCollisionObjectQueryParams(ECC_Pawn), Params);
    Test->TestTrue(TEXT("physical trace strikes contact proxy capsule"), bProxyPhysicalHit && ProxyHit.GetActor() == ProxySub->GetProxyActor());
    if (bProxyPhysicalHit) {
        FMassEntityHandle ResolvedMass;
        FMythicEntityId ResolvedId;
        Test->TestTrue(TEXT("proxy hit resolves to Mass identity"), ProxySub->ResolveEntityFromHit(ProxyHit, ResolvedMass, ResolvedId));
        Test->TestEqual(TEXT("resolved Mass handle matches Stationary"), ResolvedMass, Stationary);
        Test->TestEqual(TEXT("resolved EntityId matches Stationary"), ResolvedId, StationaryId);
    }

    Test->TestFalse(TEXT("Player movement still collides with agent contacts"),
        Fixture->ViewerPawn->GetCapsuleComponent()->GetMoveIgnoreActors().Contains(ProxySub->GetProxyActor()));

    const double HysteresisDist = (Settings->ContactProxy.ActivationDistanceCm + Settings->ContactProxy.DeactivationDistanceCm) * 0.5;
    Manager.GetFragmentDataChecked<FTransformFragment>(Stationary).SetTransform(FTransform(ViewerPos + FVector(HysteresisDist, 0.0, 0.0)));
    RunMassProcessor(*World, Manager, Processor);
    Test->TestTrue(TEXT("hysteresis band keeps active proxy"), ProxySub->HasProxyForEntity(Stationary));
    Test->TestEqual(TEXT("active proxy count remains 2"), ProxySub->GetActiveProxyCount(), 2);

    const auto FindBody = [&](double Distance) {
        Manager.GetFragmentDataChecked<FTransformFragment>(Stationary).SetTransform(FTransform(ViewerPos + FVector(Distance, 0.0, 0.0)));
        RunMassProcessor(*World, Manager, Processor);
        FTransform Body;
        ProxySub->GetProxyTransform(Stationary, Body);
        return Body.GetLocation().X - ViewerPos.X;
    };
    const double Nudge = Settings->ContactProxy.TransformUpdateThresholdCm + Settings->ContactProxy.TrailShare * HysteresisDist * 0.5;
    Test->TestEqual(TEXT("A body far from every player may trail its NPC"), FindBody(HysteresisDist - Nudge), HysteresisDist, 0.1);
    Test->TestEqual(TEXT("A body in reach of a player is where its NPC is"), FindBody(Radius), double(Radius), 0.1);
    Test->TestEqual(TEXT("It follows every step there"), FindBody(Radius + Nudge), Radius + Nudge, 0.1);

    Manager.GetFragmentDataChecked<FTransformFragment>(Stationary).SetTransform(FTransform(ViewerPos + FVector(FarDist, 0.0, 0.0)));
    RunMassProcessor(*World, Manager, Processor);
    Test->TestFalse(TEXT("past deactivation threshold retires proxy"), ProxySub->HasProxyForEntity(Stationary));
    Test->TestTrue(TEXT("remaining engaged proxy survives removal"), ProxySub->HasProxyForEntity(MovingEngaged));
    Test->TestEqual(TEXT("active proxy count drops to 1"), ProxySub->GetActiveProxyCount(), 1);

    const double Step = Settings->ContactProxy.ActivationDistanceCm * UE_SQRT_2 / Side;
    const FVector Center((Side - 1) * .5, (Side - 1) * .5, 0.);
    TArray<FMassEntityHandle> Crowd;
    Crowd.Reserve(Side * Side);
    for (int32 Index = 0; Index < Side * Side; ++Index) {
        const FVector Cell(Index % Side, Index / Side, 0.);
        const FVector Offset = (Cell - Center) * Step;
        FMythicEntityId Id;
        Crowd.Add(CreateResolverAgent(Manager, People, ViewerPos + Offset, Radius, HalfHeight, {}, false, Id));
    }
    RunMassProcessor(*World, Manager, Processor);
    Test->TestEqual(TEXT("The whole crowd and the earlier fighter retain contact"), ProxySub->GetActiveProxyCount(), Crowd.Num() + 1);
    for (const auto Entity : Crowd) {
        if (!Test->TestTrue(TEXT("Every nearby identity blocks player movement"), ProxySub->HasProxyForEntity(Entity))) break;
        Manager.AddTagToEntity(Entity, FMythicDeadTag::StaticStruct());
    }
    RunMassProcessor(*World, Manager, Processor);
    Test->TestTrue(TEXT("Retiring a crowd preserves the remaining body"),
        ProxySub->GetActiveProxyCount() == 1 && ProxySub->HasProxyForEntity(MovingEngaged) && ISM && ISM->GetInstanceCount() == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCombatContactProxyTest,
    "Mythic.Combat.Resolver.ContactProxies",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCombatContactProxyTest::RunTest(const FString &Parameters) {
    const FTransform ProxyXform = FMythicContactProxyRules::ComputeProxyTransform(
        FVector(100.0, 200.0, 300.0), 37.5f, 160.0f, FVector(37.5, 37.5, 80.0));
    TestTrue(TEXT("proxy scale derives directly from mesh bounding box extent"),
             ProxyXform.GetScale3D().Equals(FVector(1.0, 1.0, 2.0), 0.001));

    TSharedPtr<FProxyTestFixture> Fixture = MakeShared<FProxyTestFixture>();
    if (!TestTrue(TEXT("proxy viewer fixture starts"), Fixture->Start())) {
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(FCheckContactProxiesLatent(Fixture, this));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCombatScale400AttackersTest,
    "Mythic.Combat.Resolver.Scale400Attackers",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCombatScale400AttackersTest::RunTest(const FString &Parameters) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };

    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("scale world starts"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());

    UMassEntitySubsystem *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    UMassNavigationSubsystem *Nav = World->GetSubsystem<UMassNavigationSubsystem>();
    if (!TestTrue(TEXT("Mass & Navigation available"), Mass && Nav)) {
        return false;
    }

    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    const float Radius = Settings->CombatQuery.DefaultCapsuleRadiusCm;
    const float HalfHeight = Settings->CombatQuery.DefaultCapsuleHalfHeightCm;

    FMassEntityManager &Manager = Mass->GetMutableEntityManager();
    constexpr int32 NumAttackers = 400;
    TArray<FVector> AttackerOrigins;
    AttackerOrigins.Reserve(NumAttackers);
    for (int32 Index = 0; Index < NumAttackers; ++Index) {
        const int32 Row = Index / 20;
        const int32 Col = Index % 20;
        const FVector Pos(Row * 220.0, Col * 220.0, 0.0);
        AttackerOrigins.Add(Pos + FVector(0.0, 0.0, HalfHeight));
        FMythicEntityId AgentEntityId;
        CreateResolverAgent(Manager, nullptr, Pos, Radius, HalfHeight, {}, false, AgentEntityId);
    }

    // Four co-op party actors in the arena so every batch exercises both Mass obstacle grid and Chaos physics
    const FVector PartyOffsets[] = {
        FVector(5 * 220.0 + 110.0, 5 * 220.0, HalfHeight),
        FVector(5 * 220.0 + 110.0, 14 * 220.0, HalfHeight),
        FVector(14 * 220.0 + 110.0, 5 * 220.0, HalfHeight),
        FVector(14 * 220.0 + 110.0, 14 * 220.0, HalfHeight)
    };
    for (const FVector &PartyPos : PartyOffsets) {
        if (!TestNotNull(TEXT("co-op party actor spawned"), SpawnPawnCapsuleActor(*World, PartyPos, Radius, HalfHeight))) {
            return false;
        }
    }

    RunMassProcessor(*World, Manager, NewObject<UMassNavigationObstacleGridProcessor>(World));
    Manager.FlushCommands();

    FMythicCombatQueryFilter FullFilter;
    FullFilter.bIncludeMassEntities = true;
    FullFilter.bIncludeActors = true;
    FullFilter.bExcludeDead = true;

    FMythicCombatQueryFilter MassOnlyFilter = FullFilter;
    MassOnlyFilter.bIncludeActors = false;

    auto RunContextBatch = [&](FMythicCombatQueryContext &Ctx, const FMythicCombatQueryFilter &QueryFilter, int64 &OutTotalHits) {
        Ctx.Capture(*World);
        TArray<FMythicCombatQueryHit> Hits;
        TArray<FMythicCombatQueryHit> Resources;
        for (int32 Index = 0; Index < NumAttackers; ++Index) {
            const FVector &Origin = AttackerOrigins[Index];
            const int32 Kind = Index % 3;
            if (Kind == 0) {
                FMythicWeaponHitSample Sample;
                Sample.AttackerTransform = FTransform(Origin - FVector(0.0, 0.0, HalfHeight));
                Sample.LocalOffset = FVector(120.0, 0.0, HalfHeight);
                Sample.SweepEndLocalOffset = Sample.LocalOffset;
                Sample.Radius = 110.0f;
                Sample.MaxTargets = 8;
                FMythicCombatQueryResolver::QueryWeaponHitSample(Ctx, Sample, QueryFilter, Hits, Resources);
                OutTotalHits += Hits.Num();
            }
            else if (Kind == 1) {
                FMythicCombatQueryHit RayHit;
                if (FMythicCombatQueryResolver::QueryRay(Ctx, Origin - FVector(60.0, 0.0, 0.0), Origin + FVector(260.0, 0.0, 0.0), QueryFilter, RayHit)) {
                    ++OutTotalHits;
                }
            }
            else {
                FMythicCombatQueryResolver::QuerySphere(Ctx, Origin, 250.0f, QueryFilter, Hits);
                OutTotalHits += Hits.Num();
            }
        }
    };

    auto RunWorldBatch = [&](const FMythicCombatQueryFilter &QueryFilter, int64 &OutTotalHits) {
        TArray<FMythicCombatQueryHit> Hits;
        TArray<FMythicCombatQueryHit> Resources;
        for (int32 Index = 0; Index < NumAttackers; ++Index) {
            const FVector &Origin = AttackerOrigins[Index];
            const int32 Kind = Index % 3;
            if (Kind == 0) {
                FMythicWeaponHitSample Sample;
                Sample.AttackerTransform = FTransform(Origin - FVector(0.0, 0.0, HalfHeight));
                Sample.LocalOffset = FVector(120.0, 0.0, HalfHeight);
                Sample.SweepEndLocalOffset = Sample.LocalOffset;
                Sample.Radius = 110.0f;
                Sample.MaxTargets = 8;
                FMythicCombatQueryResolver::QueryWeaponHitSample(*World, Sample, QueryFilter, Hits, Resources);
                OutTotalHits += Hits.Num();
            }
            else if (Kind == 1) {
                FMythicCombatQueryHit RayHit;
                if (FMythicCombatQueryResolver::QueryRay(*World, Origin - FVector(60.0, 0.0, 0.0), Origin + FVector(260.0, 0.0, 0.0), QueryFilter, RayHit)) {
                    ++OutTotalHits;
                }
            }
            else {
                FMythicCombatQueryResolver::QuerySphere(*World, Origin, 250.0f, QueryFilter, Hits);
                OutTotalHits += Hits.Num();
            }
        }
    };

    auto MeasureSamples = [](int32 Count, auto &&Fn, double &OutP50, double &OutP95, double &OutP99) {
        TArray<double> Samples;
        Samples.Reserve(Count);
        for (int32 Iter = 0; Iter < Count; ++Iter) {
            const double StartSec = FPlatformTime::Seconds();
            Fn();
            Samples.Add((FPlatformTime::Seconds() - StartSec) * 1000.0);
        }
        Samples.Sort();
        OutP50 = Samples[Count / 2];
        OutP95 = Samples[FMath::Clamp(FMath::CeilToInt(Count * 0.95) - 1, 0, Count - 1)];
        OutP99 = Samples[FMath::Clamp(FMath::CeilToInt(Count * 0.99) - 1, 0, Count - 1)];
    };

    FMythicCombatQueryContext Context;
    int64 WarmupHits = 0;
    RunContextBatch(Context, FullFilter, WarmupHits);
    RunContextBatch(Context, FullFilter, WarmupHits);
    RunWorldBatch(FullFilter, WarmupHits);
    TestTrue(TEXT("warmup batches produced hits"), WarmupHits > 0);

    constexpr int32 Iterations = 100;
    double CaptureP50 = 0.0, CaptureP95 = 0.0, CaptureP99 = 0.0;
    MeasureSamples(Iterations, [&]() { Context.Capture(*World); }, CaptureP50, CaptureP95, CaptureP99);

    int64 FullHits = 0;
    double FullP50 = 0.0, FullP95 = 0.0, FullP99 = 0.0;
    MeasureSamples(Iterations, [&]() { RunContextBatch(Context, FullFilter, FullHits); }, FullP50, FullP95, FullP99);

    int64 MassOnlyHits = 0;
    double MassP50 = 0.0, MassP95 = 0.0, MassP99 = 0.0;
    MeasureSamples(Iterations, [&]() { RunContextBatch(Context, MassOnlyFilter, MassOnlyHits); }, MassP50, MassP95, MassP99);

    int64 WorldHits = 0;
    double WorldP50 = 0.0, WorldP95 = 0.0, WorldP99 = 0.0;
    MeasureSamples(20, [&]() { RunWorldBatch(FullFilter, WorldHits); }, WorldP50, WorldP95, WorldP99);

    AddInfo(FString::Printf(
        TEXT("Scale400Attackers (400 mixed queries/batch): ContextFull(Hits=%lld) p50=%.3f ms p95=%.3f ms p99=%.3f ms | ContextMassOnly(Hits=%lld) p50=%.3f ms p99=%.3f ms | CaptureOnly p50=%.3f ms p99=%.3f ms | AdhocWorld(20it,Hits=%lld) p50=%.3f ms p99=%.3f ms"),
        FullHits, FullP50, FullP95, FullP99, MassOnlyHits, MassP50, MassP99, CaptureP50, CaptureP99, WorldHits, WorldP50, WorldP99));
    TestTrue(TEXT("measured batches produced hits"), FullHits > 0 && MassOnlyHits > 0);
    TestTrue(FString::Printf(TEXT("400-attacker combat query p99 %.3f ms <= 1.000 ms"), FullP99), FullP99 <= 1.0);
    return true;
}

#endif
