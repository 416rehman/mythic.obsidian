
#include "MythicCorpse.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

#include "MythicCorpseConfig.h"
#include "MythicCorpseHazardSubsystem.h"
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "AnimationRuntime.h"
#include "Components/CapsuleComponent.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Mass/MythicNpcAgent.h"
#include "Replication/MythicNpcReplication.h"
#include "MassEntitySubsystem.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceBase.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "Components/SceneComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/AssetManager.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Controller.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Player/MythicPlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GAS/MythicTags_GAS.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "Itemization/MythicLootSettings.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "TimerManager.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace {
DEFINE_LOG_CATEGORY_STATIC(LogMythCorpseMotion, Log, All);
TAutoConsoleVariable<int32> CorpseMotionDebug(TEXT("mythic.Corpse.MotionDebug"), 0, TEXT("Log corpse motion admission and settling on this process."));
const TSoftObjectPtr<USkeletalMesh> MaleRagdollRig(FSoftObjectPath(
    TEXT("/Game/Polyart/ModularStylizedChars/Meshes/SkeletalMeshes/Characters/SK_Garret_FullBody.SK_Garret_FullBody")));
const TSoftObjectPtr<USkeletalMesh> FemaleRagdollRig(FSoftObjectPath(
    TEXT("/Game/Polyart/ModularStylizedChars/Meshes/SkeletalMeshes/Characters/SK_Elara_FullBody.SK_Elara_FullBody")));
const TSoftObjectPtr<UAnimSequence> MaleRagdollIdle(FSoftObjectPath(
    TEXT("/Game/Polyart/SharedResources/Characters/AnimationStuff/Animations/Locomotion/Male/MM_Idle.MM_Idle")));
const TSoftObjectPtr<UAnimSequence> FemaleRagdollIdle(FSoftObjectPath(
    TEXT("/Game/Polyart/SharedResources/Characters/AnimationStuff/Animations/Locomotion/Female/MF_Idle.MF_Idle")));
const FName RagdollPelvisBone(TEXT("pelvis"));
const FName RagdollChestBone(TEXT("spine_05"));
const FName RagdollHeadBone(TEXT("head"));
const FName RagdollFootLeftBone(TEXT("foot_l"));
const FName RagdollFootRightBone(TEXT("foot_r"));
TSharedPtr<FStreamableHandle> RagdollRigPreload;
constexpr float CollapseDuration = .3f;
constexpr float RagdollDuration = 1.2f;
constexpr float RagdollMinDuration = .45f;
constexpr double RagdollMaxWallTime = 2.5;
constexpr float GroundedCollapseMaxDuration = 1.f;
constexpr float MaxGroundedCollapseStep = .12f;
constexpr float RagdollMaxStartAge = .25f;
constexpr float RagdollMaxDistance = 2400.f;
constexpr float MaxInheritedDeathSpeed = 260.f;
constexpr float MaxBodyImpactSpeed = 520.f;
constexpr float MaxBodyLaunchSpeed = 550.f;
constexpr float ReferenceMassKg = 85.f;
constexpr float RagdollBrakingDistance = 35.f;
constexpr int32 MaxLocalRagdolls = 3;
constexpr float DeathEntryBlendDuration = .14f;
constexpr float OccupiedDecayRetry = 2.f;
constexpr float ObservedDecayGrace = 4.f;
constexpr float ObservedDecayRetry = .75f;
constexpr float LyingBodyHalfHeight = 20.f;
constexpr uint32 CorpseAgeMarker = 0x43525053;
TArray<TWeakObjectPtr<AMythicCorpse>> ActiveLocalTransitions;

bool CanStartLocalTransition() {
    ActiveLocalTransitions.RemoveAllSwap([](const TWeakObjectPtr<AMythicCorpse> &Body) { return !Body.IsValid(); }, EAllowShrinking::No);
    return ActiveLocalTransitions.Num() < MaxLocalRagdolls;
}

bool IsCloseToLocalView(const UWorld &World, const FVector &Location) {
    const UGameInstance *GameInstance = World.GetGameInstance();
    if (!GameInstance) {
        return false;
    }
    for (const ULocalPlayer *Player : GameInstance->GetLocalPlayers()) {
        if (const APlayerController *Controller = Player ? Player->GetPlayerController(&World) : nullptr) {
            FVector ViewLocation;
            FRotator ViewRotation;
            Controller->GetPlayerViewPoint(ViewLocation, ViewRotation);
            if (FVector::DistSquared(ViewLocation, Location) <= FMath::Square(RagdollMaxDistance)) {
                return true;
            }
        }
    }
    return false;
}

double ServerWorldSeconds(const UWorld &World) {
    const AGameStateBase *GameState = World.GetGameState();
    return GameState ? GameState->GetServerWorldTimeSeconds() : World.GetTimeSeconds();
}

bool CanPlayDeathAnimation(const UAnimSequenceBase *Animation, const USkeleton *Skeleton) {
    return Animation && Animation->GetSkeleton() == Skeleton
        && FMath::IsFinite(Animation->GetPlayLength()) && Animation->GetPlayLength() > UE_SMALL_NUMBER;
}

FTransform BodyTilt(float Alpha, const FVector& FallDirection, float BankDegrees) {
    const FVector Direction = FallDirection.IsNearlyZero() ? FVector::ForwardVector : FallDirection.GetSafeNormal2D();
    const FQuat Tip(FVector::CrossProduct(FVector::UpVector, Direction), FMath::DegreesToRadians(85.f) * Alpha);
    const FQuat Bank(Direction, FMath::DegreesToRadians(BankDegrees) * Alpha);
    return FTransform(Bank * Tip);
}

FVector RagdollTorsoAxis(const USkinnedMeshComponent& Pose) {
    return Pose.GetBoneLocation(RagdollHeadBone) - Pose.GetBoneLocation(RagdollPelvisBone);
}

bool IsRagdollUpright(const USkinnedMeshComponent& Pose) {
    const FVector Axis = RagdollTorsoAxis(Pose);
    return Axis.Z > 30.f && Axis.Z > Axis.Size2D();
}

bool CanSeedRagdollFrom(const USkeletalMeshComponent& Pose, const USkeletalMesh& Rig, const UPhysicsAsset& PhysicsAsset) {
    const USkeletalMesh* SourceMesh = Pose.GetSkeletalMeshAsset();
    if (!SourceMesh || !Pose.IsRegistered() || Pose.GetComponentSpaceTransforms().IsEmpty()) {
        return false;
    }
    const FReferenceSkeleton& Source = SourceMesh->GetRefSkeleton();
    const FReferenceSkeleton& Target = Rig.GetRefSkeleton();
    for (const USkeletalBodySetup* Body : PhysicsAsset.SkeletalBodySetups) {
        if (!Body) {
            return false;
        }
        int32 SourceBone = Source.FindBoneIndex(Body->BoneName);
        int32 TargetBone = Target.FindBoneIndex(Body->BoneName);
        if (SourceBone == INDEX_NONE || TargetBone == INDEX_NONE) {
            return false;
        }
        for (; SourceBone != INDEX_NONE && TargetBone != INDEX_NONE;
            SourceBone = Source.GetParentIndex(SourceBone), TargetBone = Target.GetParentIndex(TargetBone)) {
            if (Source.GetBoneName(SourceBone) != Target.GetBoneName(TargetBone)) {
                return false;
            }
        }
        if (SourceBone != TargetBone) {
            return false;
        }
    }
    return true;
}

struct FRagdollLaunch {
    int32 SimulatedBodies = 0;
    double MaxSeedGap = 0.0;
};

FRagdollLaunch LaunchRagdoll(USkeletalMeshComponent& Rig, const UPhysicsAsset& Asset,
    const FVector& LinearVelocity, const FVector& AngularVelocity) {
    struct FLaunchBody {
        FBodyInstance* Instance;
        FVector CenterOfMass;
    };
    TArray<FLaunchBody, TInlineAllocator<24>> Bodies;
    double Mass = 0.0;
    FVector WeightedCenter = FVector::ZeroVector;
    FRagdollLaunch Launch;
    for (const USkeletalBodySetup* Setup : Asset.SkeletalBodySetups) {
        FBodyInstance* Body = Setup ? Rig.GetBodyInstance(Setup->BoneName, false) : nullptr;
        if (!Body || !Body->IsInstanceSimulatingPhysics()) {
            continue;
        }
        const int32 Bone = Rig.GetBoneIndex(Setup->BoneName);
        if (Bone == INDEX_NONE) {
            continue;
        }
        const FTransform Seed = Rig.GetBoneTransform(Bone);
        const FTransform Current = Body->GetUnrealWorldTransform();
        const double SeedGap = FVector::Distance(Seed.GetLocation(), Current.GetLocation());
        Launch.MaxSeedGap = FMath::Max(Launch.MaxSeedGap, SeedGap);
        if (SeedGap > .5 || !Seed.GetRotation().Equals(Current.GetRotation(), .002)) {
            Body->SetBodyTransform(Seed, ETeleportType::TeleportPhysics);
        }
        const double BodyMass = Body->GetBodyMass();
        const FVector Center = Body->GetCOMPosition();
        Bodies.Add({Body, Center});
        WeightedCenter += Center * BodyMass;
        Mass += BodyMass;
    }
    Launch.SimulatedBodies = Bodies.Num();
    if (Mass <= UE_SMALL_NUMBER) {
        return Launch;
    }
    const FVector Center = WeightedCenter / Mass;
    // A coherent spin lets the whole body tumble before the joints respond to the ground.
    for (const FLaunchBody& Body : Bodies) {
        Body.Instance->SetLinearVelocity(LinearVelocity + FVector::CrossProduct(AngularVelocity, Body.CenterOfMass - Center), false);
        Body.Instance->SetAngularVelocityInRadians(AngularVelocity, false);
    }
    return Launch;
}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFittedPoseDriverTest, "Mythic.Appearance.FittedPoseDriver",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicFittedPoseDriverTest::RunTest(const FString&) {
    auto* Catalog = UMythicAppearanceCatalog::Get();
    if (!TestNotNull(TEXT("Configured appearance catalog"), Catalog)) return false;
    const auto Init = UWorld::InitializationValues().CreateNavigation(false).CreateAISystem(false);
    auto* World = UWorld::CreateWorld(EWorldType::Editor, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("Fitted pose world"), World)) return false;
    auto* Owner = World->SpawnActor<AActor>();
    auto* Renderer = NewObject<UMythicAppearanceRenderer>(Owner);
    Renderer->Catalog = Catalog;
    for (bool bFemale : {false, true}) {
        Renderer->RenderedState = {};
        Renderer->CurrentParts.Reset();
        if (!TestTrue(TEXT("Real catalog resolves an ambient body"), Catalog->ResolveAmbientOutfit(314, bFemale, true, Renderer->RenderedState))) continue;
        USkeletalMeshComponent* Head = nullptr;
        for (const auto& Row : Renderer->RenderedState.Parts) {
            const auto* Definition = Catalog->FindPart(Row.Part);
            if (!TestNotNull(TEXT("Rendered part exists in catalog"), Definition)) continue;
            auto* Part = NewObject<USkeletalMeshComponent>(Owner);
            Renderer->CurrentParts.Add(Definition->Id, Part);
            if (Definition->Region != FName(TEXT("Head"))) continue;
            Head = Part;
            Head->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Head->SetSkeletalMeshAsset(Definition->Mesh.LoadSynchronous());
            Head->RegisterComponentWithWorld(World);
            Head->RefreshBoneTransforms();
        }
        auto* Pose = Renderer->GetWorldPoseDriver();
        TestTrue(TEXT("Selected driver is the actual equipped fitted head"), Head && Pose == Head);
        auto* Rig = (bFemale ? FemaleRagdollRig : MaleRagdollRig).LoadSynchronous();
        const auto* Physics = Rig ? Rig->GetPhysicsAsset() : nullptr;
        TestTrue(TEXT("The corpse can seed its matching rig from this live fitted component"), Pose && Rig && Physics && CanSeedRagdollFrom(*Pose, *Rig, *Physics));
        if (Head) Head->DestroyComponent();
    }
    World->DestroyWorld(false);
    return true;
}
#endif

FMythicCorpseMotion FMythicCorpseMotion::Resolve(const FMythicLethalBodyImpact& Impact, const FVector& VictimVelocity,
    const FVector& Forward, float MassKg, uint32 Seed, const FMythicCorpseMotionSettings& Settings) {
    FMythicCorpseMotion Result;
    Result.Seed = Seed;
    Result.CarriedVelocity = VictimVelocity.ContainsNaN() ? FVector::ZeroVector
        : (VictimVelocity * FMath::Clamp(Settings.MomentumRetention, 0.f, 1.f)).GetClampedToMaxSize(MaxInheritedDeathSpeed);
    const bool bHasImpact = Impact.Source != EMythicCorpseImpactSource::None && !Impact.Direction.ContainsNaN() && !Impact.Direction.IsNearlyZero();
    if (bHasImpact) {
        const float EffectiveMassKg = FMath::IsFinite(MassKg) ? FMath::Clamp(MassKg, 45.f, 250.f) : ReferenceMassKg;
        const float Strength = .65f + .75f * FMath::Clamp(Impact.DamageFraction, 0.f, 1.75f) + (Impact.bCritical ? .2f : 0.f);
        const float WeaponImpulse = FMath::IsFinite(Impact.WeaponImpactScale) ? FMath::Clamp(Impact.WeaponImpactScale, 0.f, 3.f) : 1.f;
        const FRandomStream HitVariation(static_cast<int32>(HashCombineFast(Seed, 0xb35a27u)));
        const float Speed = FMath::Clamp(Settings.ImpactSpeed * Strength * WeaponImpulse * ReferenceMassKg / EffectiveMassKg
            * HitVariation.FRandRange(.9f, 1.12f), 0.f, MaxBodyImpactSpeed);
        const FVector Direction = Impact.Direction.GetSafeNormal();
        Result.ImpactVelocity = Direction * Speed;
        const float Lift = Speed * HitVariation.FRandRange(.035f, .12f);
        Result.ImpactVelocity.Z = FMath::Clamp(Result.ImpactVelocity.Z + Lift, -145.0, 85.0);
        Result.ImpactVelocity = Result.ImpactVelocity.GetClampedToMaxSize(MaxBodyImpactSpeed);
        Result.QuantizedWeaponImpactScale = FMath::RoundToInt(WeaponImpulse * 64.f);
        Result.ContactSide = FMath::RoundToInt(FMath::Clamp(Impact.Contact.X, -1.0, 1.0) * 100.0);
        Result.ContactHeight = FMath::RoundToInt(FMath::Clamp(Impact.Contact.Y, -1.0, 1.0) * 100.0);
        Result.Source = Impact.Source;
    }
    FVector Direction = (Result.CarriedVelocity + Result.ImpactVelocity).GetSafeNormal2D();
    const bool bStationary = Direction.IsNearlyZero();
    if (bStationary) {
        Direction = Forward.GetSafeNormal2D();
        if (Direction.IsNearlyZero() || Direction.ContainsNaN()) {
            Direction = FVector::ForwardVector;
        }
    }
    const FRandomStream Variation(static_cast<int32>(Seed));
    const float Spread = bStationary ? 68.f : FMath::Clamp(Settings.ImpactYawVariation, 0.f, 25.f);
    Result.FallDirection = Direction.RotateAngleAxis(Variation.FRandRange(-Spread, Spread), FVector::UpVector);
    return Result;
}

FMythicCorpsePresentation FMythicCorpseMotion::ResolvePresentation() const {
    const FVector Forward = FallDirection.IsNearlyZero() ? FVector::ForwardVector : FallDirection.GetSafeNormal2D();
    const float HitStrength = FMath::Clamp(static_cast<float>(ImpactVelocity.Size2D()) / MaxBodyImpactSpeed, 0.f, 1.f);
    const float MotionStrength = FMath::Clamp(static_cast<float>((CarriedVelocity + ImpactVelocity).Size2D())
        / MaxBodyLaunchSpeed, 0.f, 1.f);
    const FRandomStream Variation(static_cast<int32>(HashCombineFast(Seed, 0xc7b763u)));
    const float Bank = Variation.FRandRange(-1.15f, 1.15f) + ContactSide * .008f;
    const float Twist = Variation.FRandRange(-1.05f, 1.05f) + ContactSide * .004f;
    const float TipSpeed = Variation.FRandRange(2.4f, 3.2f) + 1.65f * FMath::Max(HitStrength, MotionStrength);

    FMythicCorpsePresentation Result;
    Result.LaunchVelocity = (CarriedVelocity + ImpactVelocity).GetClampedToMaxSize(MaxBodyLaunchSpeed);
    Result.AngularVelocity = FVector::CrossProduct(FVector::UpVector, Forward) * TipSpeed
        + Forward * Bank + FVector::UpVector * Twist;
    Result.GroundSlide = FMath::Lerp(8.f, 80.f, MotionStrength) * Variation.FRandRange(.74f, 1.16f);
    Result.GroundBankDegrees = FMath::Clamp(Bank * 18.f, -36.f, 36.f);
    return Result;
}

void AMythicCorpse::PreloadLocalRagdollRigs() {
    if (!RagdollRigPreload.IsValid()) {
        TArray<FSoftObjectPath> Assets = {MaleRagdollRig.ToSoftObjectPath(), FemaleRagdollRig.ToSoftObjectPath(),
            MaleRagdollIdle.ToSoftObjectPath(), FemaleRagdollIdle.ToSoftObjectPath()};
        RagdollRigPreload = UAssetManager::GetStreamableManager().RequestAsyncLoad(Assets, FStreamableDelegate());
    }
}

void AMythicCorpse::SetLocalMotion(FName State, FName Reason) {
    LocalMotionState = State;
    LocalMotionReason = Reason;
    if (CorpseMotionDebug.GetValueOnGameThread() != 0) {
        const double Now = GetWorld() ? ServerWorldSeconds(*GetWorld()) : 0.0;
        UE_LOG(LogMythCorpseMotion, Log, TEXT("Corpse motion %s net=%d state=%s reason=%s age=%.3f"),
            *GetPathName(), static_cast<int32>(GetNetMode()), *State.ToString(), *Reason.ToString(), FMath::Max(0.0, Now - DeathTime));
    }
}

AMythicCorpse::AMythicCorpse() {
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    PrimaryActorTick.TickGroup = TG_PostPhysics;
    bReplicates = true;
    bReplicateUsingRegisteredSubObjectList = true;
    SetNetCullDistanceSquared(FMath::Square(6000.f));

    NetDormancy = DORM_DormantAll;

    SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
    SetRootComponent(SceneRoot);

    InteractionBounds = CreateDefaultSubobject<USphereComponent>(TEXT("InteractionBounds"));
    InteractionBounds->SetupAttachment(SceneRoot);
    InteractionBounds->InitSphereRadius(60.0f);
    InteractionBounds->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    InteractionBounds->SetCollisionObjectType(ECC_WorldDynamic);
    InteractionBounds->SetCollisionResponseToAllChannels(ECR_Ignore);
    // Focus uses overlaps. A search prompt must not block sight to another body in the pile.
    InteractionBounds->SetCollisionResponseToChannel(ECC_Visibility, ECR_Overlap);

    CorpseMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("CorpseMesh"));
    CorpseMesh->SetupAttachment(SceneRoot);
    CorpseMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    ContainerInventory = CreateDefaultSubobject<UMythicInventoryComponent>(TEXT("ContainerInventory"));
    ContainerInventory->SetIsReplicated(false);
    static const ConstructorHelpers::FObjectFinder<UInventoryProfile> Profile(
        TEXT("/Game/Mythic/Itemization/Profiles/Storage/IP_Storage.IP_Storage"));
    ContainerInventory->InventoryProfile = Profile.Object;
}

void AMythicCorpse::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMythicCorpse, DecompStage);
    DOREPLIFETIME(AMythicCorpse, DeathTime);
    DOREPLIFETIME(AMythicCorpse, SourceNameHash);
    DOREPLIFETIME(AMythicCorpse, Faction);
    DOREPLIFETIME(AMythicCorpse, RoleTag);
    DOREPLIFETIME(AMythicCorpse, SourceTier);
    DOREPLIFETIME(AMythicCorpse, bRaisable);
    DOREPLIFETIME(AMythicCorpse, bAlreadyRaised);
    DOREPLIFETIME(AMythicCorpse, SourceKind);
    DOREPLIFETIME(AMythicCorpse, bSkinnable);
    DOREPLIFETIME(AMythicCorpse, bSkinned);
    DOREPLIFETIME(AMythicCorpse, KillContext);
    DOREPLIFETIME(AMythicCorpse, BodyParts);
    DOREPLIFETIME(AMythicCorpse, bHasSearchableLoot);
    DOREPLIFETIME(AMythicCorpse, bHarvestReady);
}

void AMythicCorpse::BeginPlay() {
    Super::BeginPlay();
    RegisterCorpseHazard();
}

void AMythicCorpse::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (UWorld *W = GetWorld()) {
        if (const auto Instance = GetSourceInstance(); Instance.IsValid()) {
            if (auto *Views = W->GetSubsystem<UMythicNpcReplicationSubsystem>()) Views->HideCorpse(Instance);
        }
        W->GetTimerManager().ClearTimer(DecayTimerHandle);
        W->GetTimerManager().ClearTimer(OpenerSweepHandle);
        W->GetTimerManager().ClearTimer(BodyMotionTimer);
    }
    if (BodyLoad) BodyLoad->CancelHandle();
    ActiveLocalTransitions.RemoveSingleSwap(this, EAllowShrinking::No);
    UnregisterCorpseHazard();
    Openers.Empty();
    Super::EndPlay(EndPlayReason);
}


void AMythicCorpse::RegisterCorpseHazard() {
    if (bHazardRegistered || !HasAuthority()) {
        return;
    }
    if (const UWorld *W = GetWorld()) {
        if (UMythicCorpseHazardSubsystem *Hazard = W->GetSubsystem<UMythicCorpseHazardSubsystem>()) {
            Hazard->RegisterCorpse(this);
            bHazardRegistered = true;
        }
    }
}

void AMythicCorpse::UnregisterCorpseHazard() {
    if (!bHazardRegistered) {
        return;
    }
    if (const UWorld *W = GetWorld()) {
        if (UMythicCorpseHazardSubsystem *Hazard = W->GetSubsystem<UMythicCorpseHazardSubsystem>()) {
            Hazard->UnregisterCorpse(this);
        }
    }
    bHazardRegistered = false;
}

void AMythicCorpse::MuteHazardSignals() {
    bHazardSignalsMuted = true;
}

AController *AMythicCorpse::ResolveController(AActor *Interactor) {
    if (AController *C = Cast<AController>(Interactor)) {
        return C;
    }
    if (const APawn *P = Cast<APawn>(Interactor)) {
        return P->GetController();
    }
    return nullptr;
}


void AMythicCorpse::ResolveEffectiveConfig() {
    const float BaseLifetime = Config ? Config->DecayLifetime : 300.0f;
    const float PerTier = Config ? Config->DecayLifetimePerTier : 120.0f;
    EffectiveThresholds = Config ? Config->StageThresholds : TArray<float>({60.0f, 150.0f, 240.0f});
    EffectiveMaxRaisableStage = Config ? Config->MaxRaisableStage : EMythicDecompStage::Decayed;
    bRaisable = Config ? Config->bRaisable : true;
    EffectiveDecayLifetime = FMythicCorpseRules::DecayLifetimeForTier(SourceTier, BaseLifetime, PerTier);
}

float AMythicCorpse::GetAgeSeconds() const {
    const UWorld *W = GetWorld();
    const float Now = W ? W->GetTimeSeconds() : 0.0f;
    return FMath::Max(0.0f, Now - DeathTime);
}

void AMythicCorpse::ServerInitializeFromDeath(const FMythicCorpseIdentity &Identity, int32 Tier, const FTransform &DeathTransform,
                                              UMythicInventoryComponent *ContentsToAbsorb) {
    if (!HasAuthority()) {
        return;
    }
    SetActorTransform(DeathTransform);

    SourceNameHash = Identity.SourceNameHash;
    SourceEntityId = Identity.SourceEntityId;
    DeathIncidentId = Identity.DeathIncidentId;
    Faction = Identity.Faction;
    RoleTag = Identity.RoleTag;
    SourceKind = Identity.SourceKind;
    SourceTier = (Tier != 0) ? Tier : Identity.SourceTier;
    KillContext = Identity.KillContext;

    ResolveEffectiveConfig();

    bSkinnable = SourceKind.MatchesTag(AI_KIND_CREATURE);
    bSkinned = false;

    bAlreadyRaised = false;
    SetDecompStage(EMythicDecompStage::Fresh);
    if (const UWorld *W = GetWorld()) {
        DeathTime = W->GetTimeSeconds();
    }

    if (ContentsToAbsorb && ContainerInventory) {
        ContentsToAbsorb->TransferAllTakeableItemsToInventory(
            ContainerInventory, FGameplayTag());
    }

    bDecayStarted = false;
    AdvanceDecay();
    bDecayStarted = true;

    RegisterCorpseHazard();

    FlushNetDormancy();
}

namespace {
FTransform BindSocket(const USkeletalMesh &Rig, FName SocketName) {
    const auto *Socket = Rig.FindSocket(SocketName);
    const auto &Bones = Rig.GetRefSkeleton();
    const int32 Bone = Bones.FindBoneIndex(Socket ? Socket->BoneName : SocketName);
    if (Bone == INDEX_NONE) return FTransform::Identity;
    const FTransform Parent = FAnimationRuntime::GetComponentSpaceTransformRefPose(Bones, Bone);
    return Socket ? Socket->GetSocketLocalTransform() * Parent : Parent;
}
}

bool AMythicCorpse::ServerCaptureBody(const AActor &Source, const FVector &DeathVelocity,
    const FMythicLethalBodyImpact &Impact) {
    const auto *Husk = Cast<AMythicNpcHusk>(&Source);
    const auto *Profile = Husk ? Husk->GetProfile() : Cast<AMythicNPCCharacter>(&Source);
    if (!HasAuthority() || !GetWorld() || !Profile || !Profile->GetMesh()) return false;

    USkeletalMeshComponent &Driver = *Profile->GetMesh();
    auto *Rig = Driver.GetSkeletalMeshAsset();
    const auto *Natural = Cast<AMythicCreatureCharacter>(Profile);
    const auto *Renderer = Source.FindComponentByClass<UMythicAppearanceRenderer>();
    const auto *Catalog = Natural ? nullptr : UMythicAppearanceCatalog::Get();
    FMythicAppearancePublicState Outfit;
    const auto *Appearance = Renderer ? &Renderer->GetPublicState() : nullptr;
    FTransform MeshOffset = Driver.GetRelativeTransform();
    uint8 Coat = 0;
    if (Husk) {
        const auto *Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
        const auto Entity = Husk->GetMassSource();
        if (!Rig || !Mass || !Mass->GetEntityManager().IsEntityValid(Entity)) return false;
        const auto &Manager = Mass->GetEntityManager();
        const auto *Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
        if (!Identity || Identity->GetEntityId() != Husk->GetEntityId()) return false;
        if (Natural) {
            const auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
            const auto *Look = Living ? Living->FindCreaturePresentation(Husk->GetKindIndex()) : nullptr;
            if (const auto *Key = Manager.GetFragmentDataPtr<FMythicNpcAnimationFragment>(Entity)) Coat = Key->Coat;
            MeshOffset = FMythicCreatureVariationProfile::MeshOffset(
                MeshOffset, Look ? Look->MeshForwardYaw : 0.f, Husk->GetBodyScale());
        } else if (Profile->UsesAmbientAppearance() && Husk->GetEquipment().ResolveOutfit(*Identity, Husk->GetAttackClass() != nullptr, Outfit)) {
            Appearance = &Outfit;
        }
        const float Center = Husk->GetCenterHeight() > 0.f ? Husk->GetCenterHeight() : Profile->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        MeshOffset.AddToTranslation(FVector::UpVector * Center);
    }

    TArray<FMythicCorpseBodyPart> Captured;
    if (Catalog && Appearance && !Appearance->Parts.IsEmpty()) {
        const bool bReadsSockets = Appearance->Parts.ContainsByPredicate([Catalog](const FMythicAppearancePartState &Part) {
            const FMythicAppearancePart *Definition = Catalog->FindPart(Part.Part);
            return Definition && !Definition->Socket.IsNone();
        });
        if (!Husk && bReadsSockets && Driver.VisibilityBasedAnimTickOption != EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones) {
            Driver.TickAnimation(0.f, false);
            Driver.RefreshBoneTransforms();
        }
        for (const FMythicAppearancePartState &Part : Appearance->Parts) {
            const FMythicAppearancePart *Definition = Catalog->FindPart(Part.Part);
            if (!Definition || Definition->Mesh.IsNull()) return false;
            FMythicCorpseBodyPart &Row = Captured.AddDefaulted_GetRef();
            Row.AppearancePart = Part.Part;
            Row.Colors = Part.Colors;
            if (Husk) {
                // A Mass body has no server bone pose. The fitted rig supplies the socket bind transform.
                Row.RelativeTransform = Definition->Socket.IsNone() ? MeshOffset : BindSocket(*Rig, Definition->Socket) * MeshOffset;
            } else {
                const auto MeshWorld = Definition->Socket.IsNone() ? Driver.GetComponentTransform() : Driver.GetSocketTransform(Definition->Socket);
                Row.RelativeTransform = MeshWorld.GetRelativeTransform(GetActorTransform());
            }
        }
    } else if (Husk) {
        auto &Row = Captured.AddDefaulted_GetRef();
        Row.Mesh = Rig;
        Row.RelativeTransform = MeshOffset;
    } else {
        TArray<USkeletalMeshComponent *> Meshes;
        Profile->GetBodyMeshes(Meshes);
        for (const USkeletalMeshComponent *Mesh : Meshes) {
            if (Mesh && Mesh->GetSkeletalMeshAsset()) {
                FMythicCorpseBodyPart &Row = Captured.AddDefaulted_GetRef();
                Row.Mesh = Mesh->GetSkeletalMeshAsset();
                Row.RelativeTransform = Mesh->GetComponentTransform().GetRelativeTransform(GetActorTransform());
            }
        }
    }
    if (Captured.IsEmpty() || Captured.Num() > MythicAppearanceLimits::Parts) {
        return false;
    }

    FMythicCorpseBodyPart &FirstPart = Captured[0];
    if (Husk) {
        const auto *Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
        const auto *View = Views ? Views->Find(Husk->GetMassSource()) : nullptr;
        if (View) FirstPart.Replaces = View->Frame.Instance;
    }
    if (Natural) {
        FirstPart.CreatureSpeciesId = Husk ? Husk->GetKindIndex() : Natural->GetSpeciesId();
        FirstPart.CreatureCoatIndex = Husk ? Coat : Natural->GetIndividualCoatIndex();
        UAnimSequenceBase *Animation = Natural->GetDeathAnimation();
        if (Captured.Num() == 1 && CanPlayDeathAnimation(Animation, FirstPart.Mesh->GetSkeleton())) {
            FirstPart.DeathAnimation = Animation;
            if (!Husk) FirstPart.PoseSource = const_cast<AMythicNPCCharacter *>(Profile);
        }
    } else if (Appearance && Catalog) {
        FirstPart.RagdollFrame = Appearance->Frame;
        if (!Husk) FirstPart.PoseSource = const_cast<AMythicNPCCharacter *>(Profile);
        const UCharacterMovementComponent *Movement = Profile->GetCharacterMovement();
        const UMythicCorpseConfig *MotionConfig = Config ? Config.Get() : GetDefault<UMythicCorpseConfig>();
        const uint32 Seed = HashCombineFast(GetTypeHash(DeathIncidentId), GetTypeHash(SourceEntityId)) | 1u;
        FirstPart.DeathMotion = FMythicCorpseMotion::Resolve(Impact, DeathVelocity, Source.GetActorForwardVector(),
            Movement ? Movement->Mass : ReferenceMassKg, Seed, MotionConfig->DeathMotion);
    }

    FHitResult Floor;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicCorpseGround), false, &Source);
    Query.AddIgnoredActor(this);
    const FVector Origin = GetActorLocation();
    if (GetWorld()->LineTraceSingleByObjectType(Floor, Origin + FVector::UpVector * 40.f,
            Origin - FVector::UpVector * 500.f, FCollisionObjectQueryParams(ECC_WorldStatic), Query)) {
        FBox Bounds(ForceInit);
        const FVector Direction = GetActorTransform().InverseTransformVectorNoScale(FirstPart.DeathMotion.FallDirection);
        const float Bank = FirstPart.DeathMotion.ResolvePresentation().GroundBankDegrees;
        // A dedicated server has the driver rig but never needs to stream an outfit to settle its loot.
        const FTransform Tilt = FirstPart.DeathAnimation ? FTransform::Identity : BodyTilt(1.f, Direction, Bank);
        if (!FirstPart.AppearancePart.IsNone() && Rig) {
            Bounds = Rig->GetBounds().GetBox().TransformBy(MeshOffset * Tilt);
        } else {
            for (const auto &Part : Captured) {
                if (Part.Mesh) Bounds += Part.Mesh->GetBounds().GetBox().TransformBy(Part.RelativeTransform * Tilt);
            }
        }
        const float HeightAdjustment = Bounds.IsValid ? Floor.ImpactPoint.Z + 4.f - (Origin.Z + Bounds.Min.Z) : 0.f;
        FirstPart.UprightHeightOffset = -HeightAdjustment;
        AddActorWorldOffset(FVector::UpVector * HeightAdjustment);
    }

    BodyParts = MoveTemp(Captured);
    OnRep_BodyParts();
    FlushNetDormancy();
    ForceNetUpdate();
    return true;
}

void AMythicCorpse::OnRep_BodyParts() {
    const auto *World = GetWorld();
    if (!IsValid(World) || World->IsCleanedUp() || World->bIsTearingDown || IsActorBeingDestroyed()) return;
    if (GetNetMode() == NM_DedicatedServer) {
        SetLocalMotion(FName(TEXT("AuthorityOnly")));
        return;
    }
    if (!BodyMeshes.IsEmpty() || BodyParts.IsEmpty()) return;
    const UMythicAppearanceCatalog *Catalog = UMythicAppearanceCatalog::Get();
    TArray<USkeletalMesh *, TInlineAllocator<MythicAppearanceLimits::Parts>> Assets;
    TArray<FSoftObjectPath> Pending;
    for (const auto &Part : BodyParts) {
        if (Part.AppearancePart.IsNone()) {
            if (!IsValid(Part.Mesh)) return;
            Assets.Add(Part.Mesh.Get());
            continue;
        }
        const auto *Definition = Catalog ? Catalog->FindPart(Part.AppearancePart) : nullptr;
        if (!Definition) return;
        if (auto *Asset = Definition->Mesh.Get()) Assets.Add(Asset);
        else Pending.Add(Definition->Mesh.ToSoftObjectPath());
    }
    if (!Pending.IsEmpty()) {
        if (!BodyLoad) {
            BodyLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(
                MoveTemp(Pending), FStreamableDelegate::CreateUObject(this, &ThisClass::OnRep_BodyParts));
        }
        return;
    }
    for (int32 Index = 0; Index < BodyParts.Num(); ++Index) {
        const auto &Part = BodyParts[Index];
        USkeletalMeshComponent *Mesh = NewObject<USkeletalMeshComponent>(this);
        Mesh->SetupAttachment(SceneRoot);
        Mesh->SetRelativeTransform(Part.RelativeTransform);
        Mesh->SetSkeletalMeshAsset(Assets[Index]);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetGenerateOverlapEvents(false);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->RegisterComponent();
        Mesh->SetComponentTickEnabled(false);
        if (Part.CreatureCoatIndex > 0 && GetGameInstance()) {
            if (const auto *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld())) {
                if (const auto *Tuning = LivingWorld->FindCreaturePresentation(Part.CreatureSpeciesId)) {
                    Tuning->Variation.ApplyCoat(*Mesh, Part.CreatureCoatIndex);
                }
            }
        }
        if (const FMythicAppearancePart *Definition = Catalog ? Catalog->FindPart(Part.AppearancePart) : nullptr) {
            for (const FMythicAppearanceMaterial &Material : Definition->Materials) {
                const int32 Slot = Mesh->GetMaterialIndex(Material.Slot);
                if (Slot == INDEX_NONE) {
                    continue;
                }
                if (UMaterialInterface *Base = Material.Material.Get()) {
                    Mesh->SetMaterial(Slot, Base);
                }
                const FMythicAppearanceColor *Color = Part.Colors.FindByPredicate([&Material](const FMythicAppearanceColor &Entry) {
                    return Entry.Channel == Material.Channel;
                });
                const FMythicAppearancePalette *Palette = Color ? Catalog->FindPalette(Color->Palette, Material.PaletteDomain) : nullptr;
                if (UMaterialInstanceDynamic *MID = Palette ? Mesh->CreateDynamicMaterialInstance(Slot) : nullptr) {
                    for (const FMythicAppearanceScalar &Param : Palette->Scalars) {
                        MID->SetScalarParameterValue(Param.Parameter, Param.Value);
                    }
                    for (const FMythicAppearanceVector &Param : Palette->Vectors) {
                        MID->SetVectorParameterValue(Param.Parameter, Param.Value);
                    }
                }
            }
        }
        BodyMeshes.Add(Mesh);
    }

    BodyLoad.Reset();
    if (const auto Instance = GetSourceInstance(); Instance.IsValid()) {
        if (auto *Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>()) Views->ShowCorpse(Instance);
    }
    if (BodyParts.Num() == 1 && CanPlayDeathAnimation(BodyParts[0].DeathAnimation, Assets[0]->GetSkeleton())) {
        PlayAuthoredDeath();
        return;
    }
    const AGameStateBase *GameState = GetWorld()->GetGameState();
    const float ServerTime = GameState ? GameState->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
    CollapseElapsed = FMath::Max(0.f, ServerTime - DeathTime);
    FallbackBankDegrees = BodyParts[0].DeathMotion.ResolvePresentation().GroundBankDegrees;
    if (Catalog && StartLocalRagdoll(*Catalog, CollapseElapsed)) {
        return;
    }
    SetActorTickEnabled(!BodyMeshes.IsEmpty() && CollapseElapsed < CollapseDuration);
    Tick(0.f);
}

void AMythicCorpse::PlayAuthoredDeath() {
    USkeletalMeshComponent *Mesh = BodyMeshes[0];
    UAnimSequenceBase *Animation = BodyParts[0].DeathAnimation;
    const float ServerTime = ServerWorldSeconds(*GetWorld());
    const float Duration = Animation->GetPlayLength();
    const float Age = FMath::Clamp(ServerTime - DeathTime, 0.f, Duration);
    Mesh->PlayAnimation(Animation, false);
    SetLocalMotion(FName(TEXT("AuthoredDeath")));
    if (Age >= Duration) {
        SettleAuthoredDeath();
        return;
    }
    Mesh->SetPosition(Age, false);
    Mesh->TickAnimation(0.f, false);
    Mesh->RefreshBoneTransforms();
    Mesh->SetComponentTickEnabled(true);
    StartAuthoredPoseBlend(Age, Duration - Age);
    GetWorldTimerManager().SetTimer(BodyMotionTimer, this, &ThisClass::SettleAuthoredDeath, Duration - Age, false);
}

void AMythicCorpse::SettleAuthoredDeath() {
    USkeletalMeshComponent *Mesh = BodyMeshes[0];
    Mesh->Stop();
    Mesh->SetPosition(BodyParts[0].DeathAnimation->GetPlayLength(), false);
    Mesh->TickAnimation(0.f, false);
    Mesh->RefreshBoneTransforms();
    Mesh->SetComponentTickEnabled(false);
    FinishAuthoredPoseBlend();
    SetLocalMotion(FName(TEXT("AuthoredSettled")));
}

void AMythicCorpse::StartAuthoredPoseBlend(float Age, float Remaining) {
    const AMythicNPCCharacter *Source = BodyParts[0].PoseSource.Get();
    USkeletalMeshComponent *LiveMesh = Source ? Source->GetMesh() : nullptr;
    USkeletalMeshComponent *AnimatedMesh = BodyMeshes[0];
    if (!LiveMesh || LiveMesh->GetSkeletalMeshAsset() != AnimatedMesh->GetSkeletalMeshAsset() || Age > RagdollMaxStartAge
        || !IsCloseToLocalView(*GetWorld(), GetActorLocation()) || !CanStartLocalTransition()) {
        return;
    }

    EntryBonePose = LiveMesh->GetBoneSpaceTransforms();
    if (EntryBonePose.IsEmpty() || EntryBonePose.Num() != AnimatedMesh->GetBoneSpaceTransformsView().Num()) {
        EntryBonePose.Reset();
        return;
    }

    EntryMeshTransform = LiveMesh->GetComponentTransform();
    EntryBlendElapsed = 0.f;
    EntryBlendDuration = FMath::Min(Remaining, DeathEntryBlendDuration);
    AuthoredPoseBlend = NewObject<UPoseableMeshComponent>(this);
    AuthoredPoseBlend->SetupAttachment(SceneRoot);
    AuthoredPoseBlend->SetSkinnedAsset(AnimatedMesh->GetSkeletalMeshAsset());
    AuthoredPoseBlend->SetWorldTransform(EntryMeshTransform);
    AuthoredPoseBlend->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    AuthoredPoseBlend->SetCanEverAffectNavigation(false);
    AuthoredPoseBlend->RegisterComponent();
    for (int32 Index = 0; Index < AnimatedMesh->GetNumMaterials(); ++Index) {
        AuthoredPoseBlend->SetMaterial(Index, AnimatedMesh->GetMaterial(Index));
    }
    AuthoredPoseBlend->BoneSpaceTransforms = EntryBonePose;
    AuthoredPoseBlend->MarkRefreshTransformDirty();
    AuthoredPoseBlend->RefreshBoneTransforms();
    AuthoredPoseBlend->SetComponentTickEnabled(false);
    AnimatedMesh->SetHiddenInGame(true);
    AnimatedMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    AddTickPrerequisiteComponent(AnimatedMesh);
    ActiveLocalTransitions.Add(this);
    SetActorTickEnabled(true);
}

void AMythicCorpse::FinishAuthoredPoseBlend() {
    if (!AuthoredPoseBlend) {
        return;
    }
    BodyMeshes[0]->SetHiddenInGame(false);
    RemoveTickPrerequisiteComponent(BodyMeshes[0]);
    AuthoredPoseBlend->DestroyComponent();
    AuthoredPoseBlend = nullptr;
    EntryBonePose.Empty();
    ActiveLocalTransitions.RemoveSingleSwap(this, EAllowShrinking::No);
    SetActorTickEnabled(false);
}

bool AMythicCorpse::StartLocalRagdoll(const UMythicAppearanceCatalog &Catalog, float Age) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCorpse_StartRagdoll);
    const FMythicCorpseBodyPart &FirstPart = BodyParts[0];
    if (FirstPart.RagdollFrame.IsNone()) {
        SetLocalMotion(FName(TEXT("Falling")), FName(TEXT("NoRagdollFrame")));
        return false;
    }
    if (Age > RagdollMaxStartAge) {
        SetLocalMotion(FName(TEXT("Falling")), FName(TEXT("LateRelevance")));
        return false;
    }
    if (!IsCloseToLocalView(*GetWorld(), GetActorLocation())) {
        SetLocalMotion(FName(TEXT("Falling")), FName(TEXT("NoNearbyView")));
        return false;
    }

    const FMythicAppearanceFrame *Frame = Catalog.FindFrame(FirstPart.RagdollFrame);
    const bool bFemale = FirstPart.RagdollFrame == FName(TEXT("Female"));
    const bool bMale = FirstPart.RagdollFrame == FName(TEXT("Male"));
    USkeletalMesh *DriverAsset = bFemale ? FemaleRagdollRig.Get() : bMale ? MaleRagdollRig.Get() : nullptr;
    const UPhysicsAsset *PhysicsAsset = DriverAsset ? DriverAsset->GetPhysicsAsset() : nullptr;
    const AMythicNPCCharacter *Source = FirstPart.PoseSource.Get();
    const UMythicAppearanceRenderer *Renderer = Source ? Source->FindComponentByClass<UMythicAppearanceRenderer>() : nullptr;
    USkeletalMeshComponent *LivePose = Renderer ? Renderer->GetWorldPoseDriver() : nullptr;
    const bool bHasBudget = CanStartLocalTransition();
    const bool bHasRig = DriverAsset && PhysicsAsset && !PhysicsAsset->SkeletalBodySetups.IsEmpty();
    if (!bHasBudget || !bHasRig) {
        if (LivePose) {
            CaptureSettledPose(*LivePose);
            FallbackPoseTransform = SettledPose->GetRelativeTransform();
        }
        SetLocalMotion(FName(TEXT("Falling")), bHasBudget ? FName(TEXT("RigUnavailable")) : FName(TEXT("LocalBudget")));
        return false;
    }
    UClass* CopyPoseAnimation = Catalog.CopyPoseAnimation.Get();
    const bool bCopyLivePose = LivePose && CopyPoseAnimation && CanSeedRagdollFrom(*LivePose, *DriverAsset, *PhysicsAsset);
    UAnimSequence *IdleAnimation = bFemale ? FemaleRagdollIdle.Get() : MaleRagdollIdle.Get();
    if (!bCopyLivePose && (!IdleAnimation || !DriverAsset->GetSkeleton() || IdleAnimation->GetSkeleton() != DriverAsset->GetSkeleton())) {
        SetLocalMotion(FName(TEXT("Falling")), FName(TEXT("PoseUnavailable")));
        return false;
    }

    RagdollLeader = NewObject<USkeletalMeshComponent>(this);
    RagdollLeader->SetSkeletalMeshAsset(DriverAsset);
    RagdollLeader->SetupAttachment(bCopyLivePose ? static_cast<USceneComponent *>(LivePose) : SceneRoot);
    if (!bCopyLivePose) {
        const FMythicCorpseBodyPart* Head = Frame ? BodyParts.FindByPredicate([Frame](const auto& Part) {
            return Part.AppearancePart == Frame->HeadId;
        }) : nullptr;
        RagdollLeader->SetRelativeTransform(Head ? Head->RelativeTransform : FirstPart.RelativeTransform);
    }
    RagdollLeader->SetHiddenInGame(true, false);
    RagdollLeader->SetCanEverAffectNavigation(false);
    RagdollLeader->SetGenerateOverlapEvents(false);
    RagdollLeader->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    RagdollLeader->SetCollisionObjectType(ECC_PhysicsBody);
    RagdollLeader->SetCollisionResponseToAllChannels(ECR_Ignore);
    RagdollLeader->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
    RagdollLeader->PhysicsTransformUpdateMode = EPhysicsTransformUpdateMode::SimulationUpatesComponentTransform;
    RagdollLeader->KinematicBonesUpdateType = EKinematicBonesUpdateToPhysics::SkipAllBones;
    RagdollLeader->SetForcedLOD(1);
    RagdollLeader->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    RagdollLeader->RegisterComponent();
    if (bCopyLivePose) {
        RagdollLeader->SetAnimInstanceClass(CopyPoseAnimation);
    } else {
        RagdollLeader->AddWorldOffset(FVector::UpVector * FirstPart.UprightHeightOffset);
        RagdollLeader->PlayAnimation(IdleAnimation, false);
        RagdollLeader->SetPosition(FMath::Min(.12f, IdleAnimation->GetPlayLength()), false);
    }
    RagdollLeader->TickAnimation(0.f, false);
    RagdollLeader->RefreshBoneTransforms();
    RagdollLeader->bPauseAnims = true;
    RagdollLeader->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
    RagdollLeader->SetCollisionEnabled(ECollisionEnabled::PhysicsOnly);
    RagdollLeader->SetSimulatePhysics(true);
    RagdollLeader->SetAllBodiesSimulatePhysics(true);
    RagdollLeader->SetAllBodiesPhysicsBlendWeight(1.f);
    RagdollLeader->SetEnablePhysicsBlending(true);
    RagdollLeader->SetAllMotorsAngularPositionDrive(false, false);
    RagdollLeader->SetAllMotorsAngularVelocityDrive(false, false);
    RagdollLeader->SetEnableGravity(true);

    const FMythicCorpseMotion& Death = FirstPart.DeathMotion;
    const FMythicCorpsePresentation Presentation = Death.ResolvePresentation();
    const FRagdollLaunch Launch = LaunchRagdoll(*RagdollLeader, *PhysicsAsset, Presentation.LaunchVelocity, Presentation.AngularVelocity);
    if (Launch.SimulatedBodies == 0) {
        CaptureSettledPose(*RagdollLeader);
        FallbackPoseTransform = SettledPose->GetRelativeTransform();
        RagdollLeader->DestroyComponent();
        RagdollLeader = nullptr;
        SetLocalMotion(FName(TEXT("Falling")), FName(TEXT("NoSimulatedBodies")));
        return false;
    }
    const UPhysicsSettings* Physics = UPhysicsSettings::Get();
    RagdollMaxStep = FMath::Max(Physics->MaxPhysicsDeltaTime, UE_SMALL_NUMBER);
    RagdollMaxTravel = Presentation.MaxTravel;
    RagdollInitialPelvis = RagdollLeader->GetBoneLocation(RagdollPelvisBone);
    RagdollStartTime = FPlatformTime::Seconds();
    RagdollSimulatedTime = 0.f;
    RagdollSimulatedFrames = 0;
    bRagdollBraked = false;
    RagdollLeader->SetComponentTickEnabled(true);
    AttachBodyToPose(*RagdollLeader);
    ActiveLocalTransitions.Add(this);
    SetActorTickEnabled(true);
    SetLocalMotion(FName(TEXT("Ragdoll")), bCopyLivePose ? FName(TEXT("LivePose")) : FName(TEXT("AuthoredIdleSeed")));
    if (CorpseMotionDebug.GetValueOnGameThread() != 0) {
        const TCHAR* PoseSource = bCopyLivePose ? TEXT("MatchedLivePose") : !Source ? TEXT("SourceNotMapped")
            : !LivePose ? TEXT("SourcePoseNotReady") : !CopyPoseAnimation ? TEXT("CopyPoseClassNotReady") : TEXT("PhysicsBonesMismatch");
        UE_LOG(LogMythCorpseMotion, Log, TEXT("Corpse impact %s source=%d seed=%u carried=%s impulse=%s fall=%s weaponScale=%.2f contact=(%d,%d) launch=%s spin=%s bodies=%d seedGap=%.1f pose=%s"),
            *GetPathName(), static_cast<int32>(Death.Source), Death.Seed, *Death.CarriedVelocity.ToCompactString(),
            *Death.ImpactVelocity.ToCompactString(), *Death.FallDirection.ToCompactString(), Death.GetWeaponImpactScale(), Death.ContactSide, Death.ContactHeight,
            *Presentation.LaunchVelocity.ToCompactString(), *Presentation.AngularVelocity.ToCompactString(), Launch.SimulatedBodies, Launch.MaxSeedGap, PoseSource);
    }
    return true;
}

void AMythicCorpse::AttachBodyToPose(USkinnedMeshComponent &Pose) {
    const UMythicAppearanceCatalog *Catalog = UMythicAppearanceCatalog::Get();
    for (int32 Index = 0; Index < BodyMeshes.Num(); ++Index) {
        USkeletalMeshComponent *Mesh = BodyMeshes[Index];
        const FMythicAppearancePart *Part = Catalog ? Catalog->FindPart(BodyParts[Index].AppearancePart) : nullptr;
        const FName Socket = Part ? Part->Socket : NAME_None;
        Mesh->AttachToComponent(&Pose, FAttachmentTransformRules::SnapToTargetNotIncludingScale, Socket);
        Mesh->SetLeaderPoseComponent(Socket.IsNone() ? &Pose : nullptr, true);
    }
}

void AMythicCorpse::CaptureSettledPose(USkeletalMeshComponent &Source) {
    SettledPose = NewObject<UPoseableMeshComponent>(this);
    SettledPose->SetSkinnedAsset(Source.GetSkeletalMeshAsset());
    SettledPose->SetupAttachment(SceneRoot);
    SettledPose->SetWorldTransform(Source.GetComponentTransform());
    SettledPose->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SettledPose->SetHiddenInGame(true, false);
    SettledPose->SetCanEverAffectNavigation(false);
    SettledPose->RegisterComponent();
    // Post-physics component-space bones are the pose the clothing was displaying.
    const TArray<FTransform>& ComponentPose = Source.GetComponentSpaceTransforms();
    const FReferenceSkeleton& Skeleton = Source.GetSkeletalMeshAsset()->GetRefSkeleton();
    if (ComponentPose.Num() == Skeleton.GetNum()) {
        SettledPose->BoneSpaceTransforms.SetNum(ComponentPose.Num());
        for (int32 Bone = 0; Bone < ComponentPose.Num(); ++Bone) {
            const int32 Parent = Skeleton.GetParentIndex(Bone);
            SettledPose->BoneSpaceTransforms[Bone] = Parent == INDEX_NONE ? ComponentPose[Bone]
                : ComponentPose[Bone].GetRelativeTransform(ComponentPose[Parent]);
        }
        SettledPose->MarkRefreshTransformDirty();
    } else {
        SettledPose->CopyPoseFromSkeletalComponent(&Source);
    }
    SettledPose->RefreshBoneTransforms();
    AttachBodyToPose(*SettledPose);
    SettledPose->SetComponentTickEnabled(false);
}

void AMythicCorpse::SettleLocalRagdoll() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCorpse_SettleRagdoll);
    if (!RagdollLeader) {
        return;
    }
    CaptureSettledPose(*RagdollLeader);
    if (CorpseMotionDebug.GetValueOnGameThread() != 0) {
        const FVector VisibleAxis = RagdollTorsoAxis(*SettledPose);
        const FBodyInstance* Head = RagdollLeader->GetBodyInstance(RagdollHeadBone);
        const FBodyInstance* Pelvis = RagdollLeader->GetBodyInstance(RagdollPelvisBone);
        if (Head && Pelvis) {
            const FVector PhysicsPelvis = Pelvis->GetUnrealWorldTransform().GetLocation();
            const FVector PhysicsAxis = Head->GetUnrealWorldTransform().GetLocation() - PhysicsPelvis;
            const FVector VisibleTravel = SettledPose->GetBoneLocation(RagdollPelvisBone) - RagdollInitialPelvis;
            UE_LOG(LogMythCorpseMotion, Log, TEXT("Corpse simulated axis %s net=%d visibleRise=%.1f visibleRun=%.1f physicsRise=%.1f physicsRun=%.1f pelvisTravel=%.1f physicsTravel=%.1f travel=%s sim=%.3f wall=%.3f steps=%d braked=%d"),
                *GetPathName(), static_cast<int32>(GetNetMode()), VisibleAxis.Z, VisibleAxis.Size2D(), PhysicsAxis.Z, PhysicsAxis.Size2D(),
                VisibleTravel.Size2D(), (PhysicsPelvis - RagdollInitialPelvis).Size2D(), *VisibleTravel.ToCompactString(), RagdollSimulatedTime,
                FPlatformTime::Seconds() - RagdollStartTime, RagdollSimulatedFrames, bRagdollBraked);
        }
    }
    RagdollLeader->DestroyComponent();
    RagdollLeader = nullptr;
    if (IsRagdollUpright(*SettledPose) && StartGroundedCollapse()) {
        SetLocalMotion(FName(TEXT("Falling")), FName(TEXT("GroundedContinuation")));
        return;
    }
    AlignLocalInteraction(*SettledPose);
    ActiveLocalTransitions.RemoveSingleSwap(this, EAllowShrinking::No);
    SetActorTickEnabled(false);
    SetLocalMotion(FName(TEXT("RagdollSettled")), LocalMotionReason);
}

bool AMythicCorpse::StartGroundedCollapse() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCorpse_GroundedContinuation);
    const FVector Pivot = SettledPose->GetBoneLocation(RagdollPelvisBone);
    const FCollisionObjectQueryParams StaticObjects(ECC_WorldStatic);
    const FCollisionQueryParams Probe(SCENE_QUERY_STAT(MythicCorpseGroundedCollapse), false, this);
    const auto FindFloor = [this, &StaticObjects, &Probe](const FVector& Point, FHitResult& Hit) {
        return GetWorld()->LineTraceSingleByObjectType(Hit, Point + FVector::UpVector * 35.f, Point - FVector::UpVector * 180.f,
            StaticObjects, Probe) && Hit.ImpactNormal.Z > .65f;
    };
    FHitResult Ground;
    if (!FindFloor(Pivot, Ground)) {
        return false;
    }

    const FVector HeadOffset = SettledPose->GetBoneLocation(RagdollHeadBone) - Pivot;
    const FVector TorsoAxis = HeadOffset.GetSafeNormal();
    const FMythicCorpseMotion& Death = BodyParts[0].DeathMotion;
    const FMythicCorpsePresentation Presentation = Death.ResolvePresentation();
    const FVector Forward = Death.FallDirection.IsNearlyZero() ? GetActorForwardVector() : FVector(Death.FallDirection);
    const FVector Origin = GetActorLocation();
    const FVector PelvisOffset(Pivot.X - Origin.X, Pivot.Y - Origin.Y, 0.f);
    for (const float Heading : {0.f, 90.f, -90.f, 180.f}) {
        const FVector Direction = FVector::VectorPlaneProject(Forward.RotateAngleAxis(Heading, FVector::UpVector), Ground.ImpactNormal).GetSafeNormal();
        if (Direction.IsNearlyZero()) {
            continue;
        }
        const FQuat Rotation = FQuat(Direction, FMath::DegreesToRadians(Presentation.GroundBankDegrees))
            * FQuat::FindBetweenNormals(TorsoAxis, Direction);
        const FVector Shift(Direction.X * Presentation.GroundSlide, Direction.Y * Presentation.GroundSlide, 0.f);
        const FVector Slide = (PelvisOffset + Shift).GetClampedToMaxSize(Presentation.MaxTravel) - PelvisOffset;
        const FVector Landing = Pivot + Slide;
        const FVector Head = Landing + Rotation.RotateVector(HeadOffset);
        FHitResult PelvisGround;
        FHitResult HeadGround;
        if (!FindFloor(Landing, PelvisGround) || !FindFloor(Head, HeadGround)) {
            continue;
        }
        float HeightOffset = FMath::Max(PelvisGround.ImpactPoint.Z + 16.f - Landing.Z, HeadGround.ImpactPoint.Z + 12.f - Head.Z);
        for (const FName Foot : {RagdollFootLeftBone, RagdollFootRightBone}) {
            if (SettledPose->GetBoneIndex(Foot) != INDEX_NONE) {
                const FVector ProjectedFoot = Landing + Rotation.RotateVector(SettledPose->GetBoneLocation(Foot) - Pivot);
                FHitResult FootGround;
                if (FindFloor(ProjectedFoot, FootGround)) {
                    HeightOffset = FMath::Max(HeightOffset, FootGround.ImpactPoint.Z + 6.f - ProjectedFoot.Z);
                }
            }
        }
        const FVector Offset = FVector::UpVector * HeightOffset;
        FHitResult Obstruction;
        if (HeightOffset < -150.f || HeightOffset > 35.f
            || (!Slide.IsNearlyZero() && GetWorld()->SweepSingleByObjectType(Obstruction, Pivot, Pivot + Slide, FQuat::Identity,
                StaticObjects, FCollisionShape::MakeSphere(12.f), Probe))
            || GetWorld()->SweepSingleByObjectType(Obstruction, Landing + Offset, Head + Offset, FQuat::Identity,
                StaticObjects, FCollisionShape::MakeSphere(6.f), Probe)) {
            continue;
        }
        FGroundedCollapse &Grounded = GroundedCollapse.Emplace();
        Grounded.InitialPose = SettledPose->GetComponentTransform();
        Grounded.Rotation = Rotation;
        Grounded.Pivot = Pivot;
        Grounded.Slide = Slide;
        Grounded.HeightOffset = HeightOffset;
        const FRandomStream Variation(static_cast<int32>(HashCombineFast(Death.Seed, 0x723db1u)));
        Grounded.Duration = Variation.FRandRange(.35f, .55f);

        const USkinnedAsset *Asset = SettledPose->GetSkinnedAsset();
        if (Asset) {
            const FReferenceSkeleton &Skeleton = Asset->GetRefSkeleton();
            const FVector BodyForward = SettledPose->GetForwardVector();
            const FVector BodyRight = SettledPose->GetRightVector();
            const auto AddJoint = [this, &Grounded, &Skeleton](FName Name, const FVector &Axis, float Angle) {
                const int32 Bone = Skeleton.FindBoneIndex(Name);
                if (Bone == INDEX_NONE || !SettledPose->BoneSpaceTransforms.IsValidIndex(Bone)) {
                    return;
                }
                const int32 Parent = Skeleton.GetParentIndex(Bone);
                if (Parent == INDEX_NONE) {
                    return;
                }
                const FQuat Initial = SettledPose->BoneSpaceTransforms[Bone].GetRotation();
                const FVector LocalAxis = SettledPose->GetBoneTransform(Parent).GetRotation().UnrotateVector(Axis);
                const FQuat Delta(LocalAxis.GetSafeNormal(), FMath::DegreesToRadians(Angle));
                Grounded.Joints.Add({Bone, Initial, (Delta * Initial).GetNormalized()});
            };
            const float Lead = Death.ContactSide != 0 ? FMath::Sign(static_cast<float>(Death.ContactSide))
                : (Variation.FRand() < .5f ? -1.f : 1.f);
            const float Asymmetry = Variation.FRandRange(8.f, 20.f) * Lead;
            const float ArmSpread = Variation.FRandRange(16.f, 32.f);
            const float KneeFlex = Variation.FRandRange(8.f, 19.f);
            AddJoint(RagdollChestBone, BodyRight, Variation.FRandRange(-8.f, 5.f));
            AddJoint(FName(TEXT("upperarm_l")), BodyForward, ArmSpread + Asymmetry);
            AddJoint(FName(TEXT("upperarm_r")), BodyForward, -ArmSpread + Asymmetry);
            AddJoint(FName(TEXT("lowerarm_l")), BodyRight, Variation.FRandRange(-12.f, 23.f));
            AddJoint(FName(TEXT("lowerarm_r")), BodyRight, Variation.FRandRange(-12.f, 23.f));
            AddJoint(FName(TEXT("calf_l")), BodyRight, KneeFlex + Asymmetry * .45f);
            AddJoint(FName(TEXT("calf_r")), BodyRight, KneeFlex - Asymmetry * .45f);
        }
        CollapseElapsed = 0.f;
        SetActorTickEnabled(true);
        return true;
    }
    return false;
}

void AMythicCorpse::AlignLocalInteraction(const USkinnedMeshComponent &Pose) {
    if (HasAuthority() && GetNetMode() != NM_Standalone) {
        return;
    }
    const FVector Origin = GetActorLocation();
    const FVector Pelvis = Pose.GetBoneLocation(RagdollPelvisBone);
    if (Pelvis.ContainsNaN() || Pose.GetBoneIndex(RagdollPelvisBone) == INDEX_NONE) {
        return;
    }
    const FVector Offset = Pelvis - Origin;
    const FVector Horizontal = FVector(Offset.X, Offset.Y, 0.f).GetClampedToMaxSize(FMythicCorpsePresentation{}.MaxTravel);
    InteractionBounds->SetWorldLocation(Origin + Horizontal + FVector(0.f, 0.f, FMath::Clamp(Offset.Z, -75.0, 110.0)));
}

void AMythicCorpse::Tick(float DeltaSeconds) {
    Super::Tick(DeltaSeconds);
    if (RagdollLeader) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCorpse_ActiveRagdoll);
        // The synchronous solver clamps its step on slow frames, even when the game clock jumps ahead.
        RagdollSimulatedTime += FMath::Min(DeltaSeconds, RagdollMaxStep);
        ++RagdollSimulatedFrames;
        const FVector Travel = RagdollLeader->GetBoneLocation(RagdollPelvisBone) - RagdollInitialPelvis;
        if (!bRagdollBraked && Travel.SizeSquared2D() >= FMath::Square(FMath::Max(0.f, RagdollMaxTravel - RagdollBrakingDistance))) {
            bRagdollBraked = true;
            const FVector Outward = Travel.GetSafeNormal2D();
            for (const USkeletalBodySetup* Setup : RagdollLeader->GetPhysicsAsset()->SkeletalBodySetups) {
                FBodyInstance* Body = Setup ? RagdollLeader->GetBodyInstance(Setup->BoneName, false) : nullptr;
                if (Body && Body->IsInstanceSimulatingPhysics()) {
                    const FVector Velocity = Body->GetUnrealWorldVelocity();
                    const double OutwardSpeed = FVector::DotProduct(Velocity, Outward);
                    if (OutwardSpeed > 0.0) {
                        Body->SetLinearVelocity(Velocity - Outward * OutwardSpeed * .85, false);
                    }
                }
            }
        }
        const FBodyInstance* Pelvis = RagdollLeader->GetBodyInstance(RagdollPelvisBone);
        const bool bSleeping = RagdollSimulatedTime >= RagdollMinDuration && Pelvis && !Pelvis->IsInstanceAwake();
        if (bSleeping || RagdollSimulatedTime >= RagdollDuration || FPlatformTime::Seconds() - RagdollStartTime >= RagdollMaxWallTime
            || Travel.SizeSquared2D() >= FMath::Square(RagdollMaxTravel)) {
            SettleLocalRagdoll();
        }
        return;
    }
    if (GroundedCollapse) {
        FGroundedCollapse& Grounded = GroundedCollapse.GetValue();
        CollapseElapsed += DeltaSeconds;
        Grounded.BlendElapsed += FMath::Min(DeltaSeconds, MaxGroundedCollapseStep);
        const bool bFinished = Grounded.BlendElapsed >= Grounded.Duration || CollapseElapsed >= GroundedCollapseMaxDuration;
        const float Alpha = bFinished ? 1.f : FMath::SmoothStep(0.f, Grounded.Duration, Grounded.BlendElapsed);
        const FQuat Rotation = FQuat::Slerp(FQuat::Identity, Grounded.Rotation, Alpha);
        const double Angle = Grounded.Rotation.GetAngle();
        // Lower the pelvis as the heels come up off the ground.
        const double Drop = (1.0 - FMath::Cos(Angle * Alpha)) / (1.0 - FMath::Cos(Angle));
        const FVector Position = Grounded.Pivot + Grounded.Slide * Alpha + Rotation.RotateVector(Grounded.InitialPose.GetTranslation() - Grounded.Pivot)
            + FVector::UpVector * (Grounded.HeightOffset * Drop);
        SettledPose->SetWorldTransform(FTransform(Rotation * Grounded.InitialPose.GetRotation(), Position, Grounded.InitialPose.GetScale3D()));
        if (!Grounded.Joints.IsEmpty()) {
            for (const FGroundedJoint &Joint : Grounded.Joints) {
                SettledPose->BoneSpaceTransforms[Joint.Bone].SetRotation(FQuat::Slerp(Joint.Initial, Joint.Target, Alpha));
            }
            SettledPose->MarkRefreshTransformDirty();
            SettledPose->RefreshBoneTransforms();
        }
        if (bFinished) {
            AlignLocalInteraction(*SettledPose);
            GroundedCollapse.Reset();
            ActiveLocalTransitions.RemoveSingleSwap(this, EAllowShrinking::No);
            SetActorTickEnabled(false);
            if (CorpseMotionDebug.GetValueOnGameThread() != 0) {
                const FVector Axis = RagdollTorsoAxis(*SettledPose);
                UE_LOG(LogMythCorpseMotion, Log, TEXT("Corpse grounded axis %s net=%d visibleRise=%.1f visibleRun=%.1f"),
                    *GetPathName(), static_cast<int32>(GetNetMode()), Axis.Z, Axis.Size2D());
            }
            SetLocalMotion(FName(TEXT("RagdollSettled")), LocalMotionReason);
        }
        return;
    }
    if (AuthoredPoseBlend) {
        EntryBlendElapsed += DeltaSeconds;
        const TArrayView<const FTransform> TargetPose = BodyMeshes[0]->GetBoneSpaceTransformsView();
        if (EntryBlendElapsed >= EntryBlendDuration || TargetPose.Num() != EntryBonePose.Num()) {
            FinishAuthoredPoseBlend();
            return;
        }
        const float Alpha = FMath::SmoothStep(0.f, EntryBlendDuration, EntryBlendElapsed);
        FTransform BlendedTransform;
        BlendedTransform.Blend(EntryMeshTransform, BodyMeshes[0]->GetComponentTransform(), Alpha);
        AuthoredPoseBlend->SetWorldTransform(BlendedTransform);
        for (int32 Index = 0; Index < EntryBonePose.Num(); ++Index) {
            AuthoredPoseBlend->BoneSpaceTransforms[Index].Blend(EntryBonePose[Index], TargetPose[Index], Alpha);
        }
        AuthoredPoseBlend->MarkRefreshTransformDirty();
        AuthoredPoseBlend->RefreshBoneTransforms();
        return;
    }
    CollapseElapsed += DeltaSeconds;
    const FVector Direction = BodyParts.IsEmpty() ? FVector::ZeroVector
        : GetActorTransform().InverseTransformVectorNoScale(BodyParts[0].DeathMotion.FallDirection);
    const FTransform Tilt = BodyTilt(FMath::SmoothStep(0.f, CollapseDuration, CollapseElapsed), Direction, FallbackBankDegrees);
    if (SettledPose) {
        SettledPose->SetRelativeTransform(FallbackPoseTransform * Tilt);
    } else {
        for (int32 Index = 0; Index < BodyMeshes.Num(); ++Index) {
            BodyMeshes[Index]->SetRelativeTransform(BodyParts[Index].RelativeTransform * Tilt);
        }
    }
    if (CollapseElapsed >= CollapseDuration) {
        SetActorTickEnabled(false);
        SetLocalMotion(FName(TEXT("FallbackSettled")), LocalMotionReason);
    }
}

void AMythicCorpse::AdvanceDecay() {
    if (!HasAuthority()) {
        return;
    }
    UWorld *W = GetWorld();
    if (!W) {
        return;
    }

    const float Age = GetAgeSeconds();
    if (Age >= EffectiveDecayLifetime) {
        if (Server_HasOpeners() || Server_IsChannelLocked()) {
            W->GetTimerManager().SetTimer(DecayTimerHandle, this, &AMythicCorpse::AdvanceDecay, OccupiedDecayRetry, false);
            return;
        }
        if (Age < EffectiveDecayLifetime + ObservedDecayGrace
            && MythicPlacement::IsObserved(W, GetActorLocation(), InteractionBounds->GetScaledSphereRadius(), LyingBodyHalfHeight, this)) {
            const float Delay = FMath::Min(ObservedDecayRetry, EffectiveDecayLifetime + ObservedDecayGrace - Age);
            W->GetTimerManager().SetTimer(DecayTimerHandle, this, &AMythicCorpse::AdvanceDecay, Delay, false);
            return;
        }
        Destroy();
        return;
    }

    const EMythicDecompStage AgeStage = FMythicCorpseRules::StageForAge(Age, EffectiveThresholds);
    if (static_cast<uint8>(AgeStage) > static_cast<uint8>(DecompStage)) {
        SetDecompStage(AgeStage);
    }

    float NextEventTime = EffectiveDecayLifetime;
    for (const float T : EffectiveThresholds) {
        if (T > Age) {
            NextEventTime = FMath::Min(NextEventTime, T);
            break;
        }
    }
    const float Delay = FMath::Max(0.05f, NextEventTime - Age);
    W->GetTimerManager().SetTimer(DecayTimerHandle, this, &AMythicCorpse::AdvanceDecay, Delay,false);
}

void AMythicCorpse::SetDecompStage(EMythicDecompStage NewStage) {
    if (DecompStage == NewStage) {
        return;
    }
    DecompStage = NewStage;
    OnDecompStageChanged(DecompStage);
    FlushNetDormancy();
}

void AMythicCorpse::OnRep_DecompStage() {
    OnDecompStageChanged(DecompStage);
}

bool AMythicCorpse::CanBeRaised() const {
    const EMythicDecompStage MaxStage = Config ? Config->MaxRaisableStage : EMythicDecompStage::Decayed;
    const bool bConfigAllows = Config ? Config->bRaisable : true;
    return bConfigAllows && bRaisable && FMythicCorpseRules::IsRaisable(DecompStage, MaxStage, bAlreadyRaised);
}

void AMythicCorpse::ServerMarkRaised() {
    if (!HasAuthority()) {
        return;
    }
    bAlreadyRaised = true;
    MuteHazardSignals();
    FlushNetDormancy();
}

void AMythicCorpse::ServerBurnCorpse() {
    if (!HasAuthority()) {
        return;
    }
    UnregisterCorpseHazard();
    Destroy();
}

void AMythicCorpse::ServerNotifyLooted() {
    if (!HasAuthority()) {
        return;
    }
    MuteHazardSignals();
    FlushNetDormancy();
}

void AMythicCorpse::ServerMarkSkinned() {
    if (!HasAuthority()) {
        return;
    }
    bSkinned = true;
    bHarvestReady = false;
    FlushNetDormancy();
}


TConstArrayView<UMythicInventoryComponent *> AMythicCorpse::GetInventoryView() const {
    return {&ContainerInventory, ContainerInventory ? 1 : 0};
}

UAbilitySystemComponent *AMythicCorpse::GetSchematicsASC() const {
    return nullptr;
}


void AMythicCorpse::OnPrimaryInteract_Implementation(AActor *Interactor) {
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(ResolveController(Interactor));
    if (!PC || (!bHasSearchableLoot && !bHarvestReady) || !IsActorInRange(PC->GetPawn())) {
        return;
    }

    if (HasAuthority()) {
        if (!PC->LineOfSightTo(this)) {
            return;
        }
        if (!bHasSearchableLoot && !ServerHarvest(*PC)) {
            return;
        }
        Server_AddOpener(PC);
        ServerSendLoot(*PC, true);
    } else {
        PC->ServerInteractPrimary(this);
    }
}

void AMythicCorpse::OnSecondaryInteract_Implementation(AActor *Interactor) {
}

USceneComponent *AMythicCorpse::GetWidgetAttachmentComponent_Implementation() const {
    return InteractionBounds;
}

bool AMythicCorpse::GetInteractionData_Implementation(AActor *Interactor, FMythicInteractionData &OutInteractionData) const {
    const AController *Controller = ResolveController(Interactor);
    const bool bBodyVisible = (HasAuthority() ? !BodyParts.IsEmpty() : !BodyMeshes.IsEmpty())
        || IsValid(CorpseMesh->GetStaticMesh());
    if ((!bHasSearchableLoot && !bHarvestReady) || !bBodyVisible || !Controller || !IsActorInRange(Controller->GetPawn())) {
        return false;
    }
    OutInteractionData.PrimaryAction = bHasSearchableLoot ? InteractionAction : SkinAction;
    return true;
}

void AMythicCorpse::ServerInitializeHarvest(TConstArrayView<FMythicCreatureHarvestYield> Yields) {
    if (!HasAuthority() || Yields.IsEmpty() || Yields.Num() > UMythicLootSettings::Get().MaxSkinningRows) {
        return;
    }
    HarvestYields = TArray<FMythicCreatureHarvestYield>(Yields);
    PrepareHarvestDefinitions();
}

void AMythicCorpse::PrepareHarvestDefinitions() {
    if (!HasAuthority() || !bSkinnable || bSkinned || bHarvestReady || PendingHarvestDefinitions > 0
        || HarvestYields.IsEmpty() || HarvestYields.Num() > UMythicLootSettings::Get().MaxSkinningRows
        || (Config && !Config->bLootable)) {
        return;
    }
    UGameInstance *GameInstance = GetGameInstance();
    UMythicItemFactorySubsystem *Factory = GameInstance ? GameInstance->GetSubsystem<UMythicItemFactorySubsystem>() : nullptr;
    if (!Factory) {
        return;
    }
    TSet<UItemDefinition *> Definitions;
    for (const FMythicCreatureHarvestYield &Yield : HarvestYields) {
        if (!UMythicLootSettings::Get().CanSkin(Yield.Item, Yield.Quantity)) {
            UE_LOG(Myth, Warning, TEXT("Invalid skinning yield %s x%d"), *GetNameSafe(Yield.Item), Yield.Quantity);
            return;
        }
        Definitions.Add(Yield.Item);
    }
    PendingHarvestDefinitions = Definitions.Num();
    bHarvestDefinitionFailed = false;
    for (UItemDefinition *Definition : Definitions) {
        Factory->RequestItemDefinitionReadyAsync(Definition, FOnMythicItemDefinitionReady::CreateWeakLambda(this,
            [this](bool bReady) {
                bHarvestDefinitionFailed |= !bReady;
                if (--PendingHarvestDefinitions == 0 && !bHarvestDefinitionFailed && !bSkinned) {
                    bHarvestReady = true;
                    FlushNetDormancy();
                    ForceNetUpdate();
                }
            }));
    }
}

bool AMythicCorpse::ServerHarvest(AMythicPlayerController &Player) {
    if (!bHarvestReady || bSkinned) {
        return false;
    }
    UGameInstance *GameInstance = GetGameInstance();
    UMythicItemFactorySubsystem *Factory = GameInstance ? GameInstance->GetSubsystem<UMythicItemFactorySubsystem>() : nullptr;
    const UMythicLootSettings *LootSettings = GetDefault<UMythicLootSettings>();
    AGameStateBase *ItemOwner = GetWorld() ? GetWorld()->GetGameState() : nullptr;
    if (!Factory || !LootSettings || !ItemOwner) {
        return false;
    }

    int32 HuntingLevel = 0;
    if (const UProficiencyComponent *Proficiency = Player.GetProficiencyComponent()) {
        const FGameplayTag Hunting = FGameplayTag::RequestGameplayTag(TEXT("Proficiency.Hunting"), false);
        for (const FProficiency &Track : Proficiency->Proficiencies) {
            if (Track.Definition && Track.Definition->TrackTag == Hunting) {
                Proficiency->TryGetLevelForDefinition(Track.Definition, HuntingLevel);
                break;
            }
        }
    }

    FRandomStream Stream(static_cast<int32>(GetTypeHash(DeathIncidentId)));
    const EMythicYieldQuality Quality = FMythicSkinningRules::ResolveQuality(KillContext, GetDecompStage(), HuntingLevel,
        LootSettings->YieldQuality, LootSettings->PeltQuality, Stream.FRand());
    TArray<UMythicItemInstance *> Staged;
    bool bFailed = false;
    for (const FMythicCreatureHarvestYield &Yield : HarvestYields) {
        int32 Remaining = FMath::Clamp<int32>(FMythicSkinningRules::ComputeYieldCount(Yield.Quantity, HuntingLevel, SourceTier),
            1, LootSettings->MaxSkinningQuantity);
        while (Remaining > 0 && Staged.Num() < ContainerInventory->GetNumSlots()) {
            FMythicCreateItemRequest Request;
            Request.ItemDefinition = Yield.Item;
            Request.Quantity = FMath::Min(Remaining, FMath::Max(1, Yield.Item->StackSizeMax));
            Request.OwningActor = ItemOwner;
            Request.YieldQualityOverride = Quality;
            const FMythicCreateItemResult Result = Factory->CreateItemReady(Request);
            if (!Result.IsSuccess()) {
                break;
            }
            Remaining -= Result.Item->GetStacks();
            Staged.Add(Result.Item);
        }
        if (Remaining > 0) {
            bFailed = true;
            break;
        }
    }
    if (bFailed || !ContainerInventory->TryInsertItemsIntoEmptyCarriedSlots(Staged)) {
        for (UMythicItemInstance *Item : Staged) {
            Item->Destroy();
        }
        return false;
    }

    ServerMarkSkinned();
    ServerPublishLoot();
    return true;
}

bool AMythicCorpse::CanReceivePossessions() const {
    return HasAuthority() && !IsActorBeingDestroyed() && ContainerInventory && (!Config || Config->bLootable)
        && (!BodyParts.IsEmpty() || CorpseMesh->GetStaticMesh());
}

void AMythicCorpse::ServerPublishLoot(bool bAdmitPossessions) {
    if (!HasAuthority()) {
        return;
    }
    const bool bLootable = CanReceivePossessions();
    if (bAdmitPossessions && bLootable && DeathIncidentId.IsValid()) {
        if (auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld())) {
            Living->TransferNpcPossessionsToCorpse(*this);
        }
    }
    bHasSearchableLoot = bLootable
        && ContainerInventory->GetAllSlots().ContainsByPredicate([](const FMythicInventorySlotEntry &Slot) {
            return Slot.bCanPlayerTake && IsValid(Slot.SlottedItemInstance);
        });
    FlushNetDormancy();
    ForceNetUpdate();
}

void AMythicCorpse::ServerSendLoot(AMythicPlayerController &Player, bool bOpen, const FText &Status) const {
    if (!HasAuthority() || !Server_IsOpener(&Player) || !IsActorInRange(Player.GetPawn())) {
        return;
    }
    TArray<FMythicCorpseLootItem> Items;
    for (const FMythicInventorySlotEntry &Slot : ContainerInventory->GetAllSlots()) {
        const UMythicItemInstance *Item = Slot.SlottedItemInstance;
        const UItemDefinition *Definition = Item ? Item->GetItemDefinition() : nullptr;
        if (Slot.bCanPlayerTake && Definition) {
            FMythicCorpseLootItem &Row = Items.AddDefaulted_GetRef();
            Row.ItemId = Item->GetItemInstanceGuid();
            Row.Name = Definition->Name;
            Row.Slot = Item->GetSlot();
            Row.Quantity = Item->GetStacks();
        }
    }
    Player.ClientUpdateCorpseLoot(const_cast<AMythicCorpse *>(this), Items, Status, bOpen);
}

void AMythicCorpse::ServerRefreshLoot() {
    ServerPublishLoot();
    if (!bHasSearchableLoot) {
        ServerNotifyLooted();
    }
    for (const TWeakObjectPtr<AMythicPlayerController> &Opener : Openers) {
        if (AMythicPlayerController *Player = Opener.Get()) {
            ServerSendLoot(*Player, false);
        }
    }
}

void AMythicCorpse::OnFocused_Implementation(AActor *Interactor) {
}

void AMythicCorpse::OnUnfocused_Implementation(AActor *Interactor) {
}

bool AMythicCorpse::IsActorInRange(const AActor *Actor) const {
    if (ServerUseRangeSq <= 0.0f) {
        return true;
    }
    if (!Actor) {
        return false;
    }
    return FVector::DistSquared(Actor->GetActorLocation(), GetActorLocation()) <= ServerUseRangeSq;
}

void AMythicCorpse::Server_AddOpener(AMythicPlayerController *PC) {
    if (PC && HasAuthority()) {
        Openers.Add(PC);
        SetNetDormancy(DORM_Awake);
        if (UWorld *W = GetWorld()) {
            if (!W->GetTimerManager().IsTimerActive(OpenerSweepHandle)) {
                W->GetTimerManager().SetTimer(OpenerSweepHandle, this, &AMythicCorpse::Server_SweepOpeners,
                                              5.0f,true);
            }
        }
    }
}

bool AMythicCorpse::Server_IsOpener(const AMythicPlayerController *PC) const {
    return PC && Openers.Contains(const_cast<AMythicPlayerController *>(PC));
}

void AMythicCorpse::Server_BeginChannelLock() {
    if (!HasAuthority()) {
        return;
    }
    ++ActiveChannelRefs;
}

void AMythicCorpse::Server_EndChannelLock() {
    if (!HasAuthority()) {
        return;
    }
    ActiveChannelRefs = FMath::Max(0, ActiveChannelRefs - 1);
}

void AMythicCorpse::Server_RemoveOpener(AMythicPlayerController *PC) {
    if (PC) {
        Openers.Remove(PC);
    }
    for (auto It = Openers.CreateIterator(); It; ++It) {
        if (!It->IsValid()) {
            It.RemoveCurrent();
        }
    }
    if (HasAuthority() && Openers.Num() == 0) {
        if (UWorld *W = GetWorld()) {
            W->GetTimerManager().ClearTimer(OpenerSweepHandle);
        }
        if (NetDormancy != DORM_DormantAll) {
            SetNetDormancy(DORM_DormantAll);
            FlushNetDormancy();
        }
    }
}

void AMythicCorpse::Server_SweepOpeners() {
    if (!HasAuthority()) {
        return;
    }
    for (auto It = Openers.CreateIterator(); It; ++It) {
        const AMythicPlayerController *PC = It->Get();
        if (!PC || !IsActorInRange(PC->GetPawn())) {
            It.RemoveCurrent();
        }
    }
    if (Openers.Num() == 0) {
        if (UWorld *W = GetWorld()) {
            W->GetTimerManager().ClearTimer(OpenerSweepHandle);
        }
        if (NetDormancy != DORM_DormantAll) {
            SetNetDormancy(DORM_DormantAll);
            FlushNetDormancy();
        }
    }
}


void AMythicCorpse::SerializeCustomData(TArray<uint8> &OutCustomData) {
    if (!ContainerInventory) {
        return;
    }
    FSerializedInventoryData Data;
    if (!FSerializedInventoryData::Serialize(ContainerInventory, Data)) {
        UE_LOG(MythSaveLoad, Error, TEXT("Corpse inventory serialization failed"));
        OutCustomData.Reset();
        return;
    }

    FMemoryWriter MemWriter(OutCustomData);
    FObjectAndNameAsStringProxyArchive Ar(MemWriter, false);
    FSerializedInventoryData::StaticStruct()->SerializeItem(Ar, &Data, nullptr);
    uint32 Marker = CorpseAgeMarker;
    float Age = GetAgeSeconds();
    Ar << Marker;
    Ar << Age;
}

void AMythicCorpse::DeserializeCustomData(const TArray<uint8> &InCustomData) {
    TOptional<float> SavedAge;
    if (ContainerInventory && InCustomData.Num() > 0) {
        FMemoryReader MemReader(InCustomData);
        FObjectAndNameAsStringProxyArchive Ar(MemReader, false);

        FSerializedInventoryData Data;
        FSerializedInventoryData::StaticStruct()->SerializeItem(Ar, &Data, nullptr);

        AGameStateBase *ItemOuter = GetWorld() ? GetWorld()->GetGameState() : nullptr;
        if (Ar.IsError() || !FSerializedInventoryData::Deserialize(ContainerInventory, Data, {}, ItemOuter)) {
            UE_LOG(MythSaveLoad, Error, TEXT("Corpse inventory restore failed closed"));
        }
        if (!Ar.IsError() && MemReader.TotalSize() - MemReader.Tell() == sizeof(uint32) + sizeof(float)) {
            uint32 Marker = 0;
            float Age = 0.f;
            Ar << Marker;
            Ar << Age;
            if (Marker == CorpseAgeMarker && FMath::IsFinite(Age) && Age >= 0.f) {
                SavedAge = Age;
            }
        }
    }

    if (HasAuthority() && !bDecayStarted) {
        ResolveEffectiveConfig();
        if (const UWorld *W = GetWorld()) {
            const float Now = W->GetTimeSeconds();
            if (SavedAge.IsSet()) {
                DeathTime = Now - SavedAge.GetValue();
            } else if (DeathTime <= 0.0f || DeathTime > Now) {
                DeathTime = Now;
            }
        }
        AdvanceDecay();
        bDecayStarted = true;
    }
    OnRep_BodyParts();
    // Actors restore before Identity. The outgoing generation must never settle into the incoming body.
    ServerPublishLoot(false);
    PrepareHarvestDefinitions();
    RegisterCorpseHazard();
}
