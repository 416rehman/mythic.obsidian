#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AI/Creatures/MythicCreatureCharacter.h"
#include "World/EnvironmentController/MythicWeatherViewSubsystem.h"
#include "HAL/PlatformMisc.h"
#include "HAL/IConsoleManager.h"
#include "Mass/MythicPopulationAdmission.h"
#include "Settings/MythicPopulationSettings.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AIController.h"
#include "Animation/AnimInstance.h"
#include "Async/TaskGraphInterfaces.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Camera/PlayerCameraManager.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/NetDriver.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameModes/MythicTags_Session.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/FileManager.h"
#include "Interaction/IMythicInteractable.h"
#include "Interaction/MythicInteractionComponent.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Debug/MythicDebugPopulation.h"
#include "Player/MythicCharacter.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicIdentitySettings.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "Mass/MythicMassHumanoidView.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "Misc/CommandLine.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "UObject/UObjectHash.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "Mass/Processors/TerritoryPatrolSpawnerProcessor.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Spawn/MythicDesignerSpawner.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "WorldPartition/WorldPartitionStreamingSource.h"
#include "WorldPartition/WorldPartitionSubsystem.h"
#include "Debug/MythicPopulationProbeView.h"
#include "Settings/MythicClockSettings.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"

namespace MythicPopulationProbe {
using FObject = TSharedRef<FJsonObject>;
using FArray = TArray<TSharedPtr<FJsonValue>>;
constexpr float SampleInterval = 2.f;
constexpr int32 MaxContactBodies = 4;
constexpr int32 PhaseCount = 5;

void Append(FArray& Array, const FObject& Object) {
    Array.Add(MakeShared<FJsonValueObject>(Object));
}

void VectorField(FJsonObject& Object, const TCHAR* Key, const FVector& Value) {
    Object.SetArrayField(Key, {MakeShared<FJsonValueNumber>(Value.X), MakeShared<FJsonValueNumber>(Value.Y),
                               MakeShared<FJsonValueNumber>(Value.Z)});
}

FObject Counts(const TMap<FString, int32>& Values) {
    FObject Out = MakeShared<FJsonObject>();
    for (const auto& Pair : Values) {
        Out->SetNumberField(Pair.Key, Pair.Value);
    }
    return Out;
}

void Outfit(FJsonObject& Out, const FMythicAppearancePublicState& State) {
    Out.SetStringField(TEXT("frame"), State.Frame.ToString());
    FArray Parts;
    FArray Colors;
    for (const FMythicAppearancePartState& Part : State.Parts) {
        Parts.Add(MakeShared<FJsonValueString>(Part.Part.ToString()));
        for (const auto& Color : Part.Colors) {
            Colors.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s/%s/%s"), *Part.Part.ToString(),
                *Color.Channel.ToString(), *Color.Palette.ToString())));
        }
    }
    Out.SetArrayField(TEXT("outfit"), Parts);
    Out.SetArrayField(TEXT("colors"), Colors);
}

void Contacts(FJsonObject& Out, USkeletalMeshComponent& Driver) {
    FArray Samples;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicPopulationQAContact), false, Driver.GetOwner());
    for (const FName Bone : {FName(TEXT("foot_l")), FName(TEXT("foot_r"))}) {
        if (Driver.GetBoneIndex(Bone) == INDEX_NONE) {
            continue;
        }
        const FVector Foot = Driver.GetSocketLocation(Bone);
        FObject Sample = MakeShared<FJsonObject>();
        Sample->SetStringField(TEXT("bone"), Bone.ToString());
        VectorField(*Sample, TEXT("world"), Foot);
        VectorField(*Sample, TEXT("component"), Driver.GetSocketTransform(Bone, RTS_Component).GetTranslation());
        FHitResult Hit;
        if (Driver.GetWorld()->LineTraceSingleByChannel(Hit, Foot + FVector(0, 0, 40), Foot - FVector(0, 0, 100),
                ECC_Visibility, Query)) {
            Sample->SetNumberField(TEXT("ground_clearance_cm"), Foot.Z - Hit.ImpactPoint.Z);
        }
        Append(Samples, Sample);
    }
    Out.SetArrayField(TEXT("feet"), Samples);
}

FObject Body(AMythicNPCCharacter& NPC, UMythicEntityPresentationComponent& Presentation,
             UMythicPersistentNPCRegistry* Registry, bool bContacts) {
    FObject Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("instance"), Presentation.GetPresentationInstance().ToDebugString());
    Out->SetStringField(TEXT("actor"), NPC.GetName());
    VectorField(*Out, TEXT("world"), NPC.GetActorLocation());
    if (Registry) {
        const FMythicEntityId& Id = Presentation.GetAuthorityEntityId();
        Out->SetStringField(TEXT("authority_id"), Id.ToDebugString());
        if (const auto* Record = Registry->FindIdentityRecord(Id)) {
            Out->SetStringField(TEXT("origin"), StaticEnum<EMythicEntityIdentityProvenance>()->GetNameStringByValue(
                static_cast<int64>(Record->Provenance)));
        }
    }
    const auto* Renderer = NPC.FindComponentByClass<UMythicAppearanceRenderer>();
    if (Renderer) {
        Outfit(*Out, Renderer->GetPublicState());
        Out->SetBoolField(TEXT("fallback"), Renderer->IsUsingFallback());
    }
    USkeletalMeshComponent* Driver = NPC.GetMesh();
    if (Driver) {
        Out->SetNumberField(TEXT("pose_revision"), Driver->GetBoneTransformRevisionNumber());
        Out->SetBoolField(TEXT("driver_tick"), Driver->IsComponentTickEnabled());
        if (const UAnimInstance* Anim = Driver->GetAnimInstance()) {
            Out->SetStringField(TEXT("anim"), Anim->GetClass()->GetName());
        }
        if (bContacts) {
            Contacts(*Out, *Driver);
        }
    }
    TArray<USkeletalMeshComponent*> BodyParts;
    NPC.GetBodyMeshes(BodyParts);
    FArray Parts;
    for (USkeletalMeshComponent* Part : BodyParts) {
        if (!IsValid(Part) || !Part->GetSkeletalMeshAsset()) {
            continue;
        }
        FObject Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("asset"), Part->GetSkeletalMeshAsset()->GetPathName());
        Row->SetBoolField(TEXT("visible"), Part->IsVisible() && !Part->bHiddenInGame);
        Row->SetBoolField(TEXT("render_state"), Part->IsRenderStateCreated());
        Row->SetBoolField(TEXT("leader"), Driver && Part->LeaderPoseComponent.Get() == Driver);
        SampleMaterials(*Row, *Part, *Part->GetSkeletalMeshAsset());
        Row->SetNumberField(TEXT("pose_revision"), Part->GetBoneTransformRevisionNumber());
        Append(Parts, Row);
    }
    Out->SetArrayField(TEXT("meshes"), Parts);
    return Out;
}

bool MassPopulation(FJsonObject& Out, UWorld& World, UMythicLivingWorldSubsystem& LivingWorld,
                    UMythicPersistentNPCRegistry& Registry, const FMythicEntityId& Target) {
    UMassEntitySubsystem* Subsystem = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Subsystem) {
        return false;
    }
    FMassEntityManager& Manager = Subsystem->GetMutableEntityManager();
    FMassEntityQuery Query(Manager.AsShared());
    Query.AddTagRequirement<FMythicNPCTag>(EMassFragmentPresence::All);
    Query.AddTagRequirement<FMythicCreatureTag>(EMassFragmentPresence::None);
    Query.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Query.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
    FMassExecutionContext Context(Manager);
    TMap<FString, int32> Origins, Roles, Embodied;
    int32 Active = 0, DormantResidents = 0, CellMismatches = 0;
    TMap<FString, int32> SignificanceCounts;
    Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Significance = Chunk.GetFragmentView<FMythicSignificanceFragment>();
        for (int32 I = 0; I < Chunk.GetNumEntities(); ++I) {
            const auto& Identity = Identities[I];
            const auto* Record = Registry.FindIdentityRecord(Identity.GetEntityId());
            const FString Origin = Record ? StaticEnum<EMythicEntityIdentityProvenance>()->GetNameStringByValue(
                static_cast<int64>(Record->Provenance)) : TEXT("Unregistered");
            ++Origins.FindOrAdd(Origin);
            ++Roles.FindOrAdd(Identity.GetRoleTag().ToString());
            ++SignificanceCounts.FindOrAdd(StaticEnum<EMythicSignificanceTier>()->GetNameStringByValue(static_cast<int64>(Significance[I].Tier)));
            const AMythicNPCCharacter* Actor = LivingWorld.FindEmbodiedActor(Chunk.GetEntity(I));
            if (Actor && !Actor->IsHidden()) {
                ++Active;
                ++Embodied.FindOrAdd(Origin);
            } else if (const auto* Resident = Registry.FindResident(Identity.GetEntityId())) {
                ++DormantResidents;
                CellMismatches += Resident->LastCell != Identity.Cell;
            }
            if (Target.IsValid() && Identity.GetEntityId() == Target) {
                VectorField(Out, TEXT("target_cell"), FVector(Identity.Cell.X, Identity.Cell.Y, 0));
                Out.SetNumberField(TEXT("target_tier"), static_cast<int32>(Significance[I].Tier));
                Out.SetNumberField(TEXT("target_admission_stage"), static_cast<int32>(Significance[I].BodyAdmissionStage));
                Out.SetNumberField(TEXT("target_admission_blocker"), static_cast<int32>(Significance[I].BodyAdmissionBlocker));
                Out.SetStringField(TEXT("target_role"), Identity.GetRoleTag().ToString());
            }
        }
    });
    Out.SetObjectField(TEXT("mass_by_origin"), Counts(Origins));
    Out.SetObjectField(TEXT("mass_by_role"), Counts(Roles));
    Out.SetObjectField(TEXT("mass_by_tier"), Counts(SignificanceCounts));
    Out.SetObjectField(TEXT("mass_embodied_by_origin"), Counts(Embodied));
    Out.SetNumberField(TEXT("mass_embodied"), Active);
    Out.SetNumberField(TEXT("dormant_residents"), DormantResidents);
    Out.SetNumberField(TEXT("dormant_cell_mismatch"), CellMismatches);
    const auto Limits = FMythicAdmissionLimits::Resolve(World.GetNetMode(), FMythicMassViewers::Read(World));
    Out.SetNumberField(TEXT("body_budget"), Limits.ModularCeiling);
    Out.SetNumberField(TEXT("body_admission"), Limits.Modular);
    Out.SetNumberField(TEXT("cognitive_budget"), Limits.Minds);
    return Origins.FindRef(TEXT("TerritoryTraveler")) > 0;
}

struct FRoute {
    FMythicEntityId Target;
    FVector Anchor = FVector::ZeroVector;
    FString TargetRole;
    double Start = -1;
    int32 Phase = INDEX_NONE;
    TWeakObjectPtr<AMythicNPCCharacter> Subject;
    TWeakObjectPtr<AAIController> Mover;
    double MoveStarted = -1;
    double StopAt = -1;
    double MaxTestSpeed = 0;
    bool bStopped = false;
    double JumpedAt = -1;
    double LandedAt = -1;
    bool bReleasedJump = false;
    bool bAirborne = false;
    bool bLanded = false;

    AMythicNPCCharacter* GetTargetBody() const {
        AMythicNPCCharacter* NPC = Subject.Get();
        return NPC && NPC->GetEntityPresentationComponent_Implementation()->GetAuthorityEntityId() == Target ? NPC : nullptr;
    }
};

void ResetViewer(APlayerController& PC, const FRotator& Aim) {
    PC.SetControlRotation(Aim);
    PC.ClientSetRotation(Aim, true);
}

bool MoveViewer(APlayerController& PC, const FVector& Anchor, const FVector& Offset, FJsonObject& Evidence) {
    APawn* Pawn = PC.GetPawn();
    if (!Pawn) {
        return false;
    }
    UNavigationSystemV1* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(PC.GetWorld());
    const auto* Capsule = Pawn->FindComponentByClass<UCapsuleComponent>();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicPopulationQARoute), false, Pawn);
    for (const FVector& Adjustment : {FVector::ZeroVector, FVector(300,0,0), FVector(-300,0,0), FVector(0,300,0), FVector(0,-300,0)}) {
        const FVector Desired = Anchor + Offset + Adjustment;
        FNavLocation Nav;
        FVector Ground;
        const bool bOnNavigation = Navigation && Navigation->ProjectPointToNavigation(Desired, Nav, FVector(250,250,4000));
        if (bOnNavigation) {
            Ground = Nav.Location;
        } else {
            FHitResult Hit;
            if (!PC.GetWorld()->LineTraceSingleByObjectType(Hit, Desired + FVector(0,0,50000), Desired - FVector(0,0,50000),
                    FCollisionObjectQueryParams(ECC_WorldStatic), Query) || Hit.ImpactNormal.Z < .65) continue;
            Ground = Hit.ImpactPoint;
        }
        const FVector Destination = Ground + FVector(0, 0, Capsule ? Capsule->GetScaledCapsuleHalfHeight() + 8 : 100);
        const FRotator Aim = (Anchor - Destination).Rotation();
        if (Pawn->TeleportTo(Destination, FRotator(0, Aim.Yaw, 0))) {
            ResetViewer(PC, Aim);
            VectorField(Evidence, TEXT("ground"), Ground);
            Evidence.SetStringField(TEXT("ground_source"), bOnNavigation ? TEXT("navigation") : TEXT("world_static"));
            return true;
        }
    }
    return false;
}

void ExerciseCameraOcclusion(APlayerController& First, APlayerController& Second) {
    // Back to back, each partner stands between the other player and their camera.
    const APawn* Pawn = First.GetPawn();
    const auto* Capsule = Pawn->FindComponentByClass<UCapsuleComponent>();
    if (!Capsule) return;
    const FVector Origin = Pawn->GetActorLocation();
    const FVector Spacing = Pawn->GetActorRightVector() * Capsule->GetScaledCapsuleHalfHeight();
    if (Second.GetPawn()->TeleportTo(Origin + Spacing, Spacing.Rotation())) {
        const FVector Apart = (Second.GetPawn()->GetActorLocation() - Origin).GetSafeNormal2D();
        ResetViewer(First, (-Apart).Rotation());
        ResetViewer(Second, Apart.Rotation());
    }
}

struct FProbe final : IWorldPartitionStreamingSourceProvider {
    FString File;
    FString PendingCensus;
    TMap<FMassEntityHandle, FVector> LastPositions;
    int32 AddedAgents = 0;
    int32 RequestedAgents = 0;
    int32 RequiredViewers = 0;
    uint32 ProbeSeed = 0;
    bool bCatalogSampled = false;
    FString FocusInstance;
    double BothJoined = -1;
    double Interval = 24;
    double Warmup = 60;
    double FarDistance = 8000;
    TOptional<FVector> FixedAnchor;
    FRoute Route;
    FVector DestinationFocus = FVector::ZeroVector;
    FString DestinationRegion;
    TWeakObjectPtr<UWorldPartitionSubsystem> Streaming;
    bool bVisitTravelerTerritory = false;
    bool bCheckResidentReturn = false;
    bool bExercisePush = false;
    bool bExercisedCamera = false;
    bool bClockOnly = false;
    int32 InteractionApproachAttempts = 0;
    bool bSawTraveler = false;
    bool bVisitComplete = false;
    bool bObserverMoved = false;
    TArray<FMythicCellCoord> TravelerCells;
    int32 TravelerCellIndex = INDEX_NONE;
    double VisitStarted = -1.;
    double VisitedAt = -1.;
    FTransform ObserverStart;
    FRotator ObserverView;
    double NextCensus = 0;
    double NextActionSample = 0;
    struct FClockReading {
        double Captured;
        double Seconds;
    };
    TArray<FClockReading> ClockReadings;

    virtual bool GetStreamingSource(FWorldPartitionStreamingSource& Source) const override {
        if (!Streaming.IsValid()) return false;
        Source = FWorldPartitionStreamingSource(TEXT("MythicPopulationQARegion"), DestinationFocus, FRotator::ZeroRotator,
            EStreamingSourceTargetState::Activated, false, EStreamingSourcePriority::Normal, false);
        return true;
    }

    void ReleaseDestination() {
        if (auto* Partition = Streaming.Get()) Partition->UnregisterStreamingSourceProvider(this);
        Streaming.Reset();
    }

    ~FProbe() { ReleaseDestination(); }

    bool VisitTravelerTerritory(UWorld& World, UMythicLivingWorldSubsystem& LivingWorld, APlayerController& PC, FJsonObject& Out) {
        if (!bVisitTravelerTerritory || bVisitComplete) return true;
        APawn* Pawn = PC.GetPawn();
        const auto* Grid = LivingWorld.GetTerritoryGrid();
        const auto& Patrol = UMythicPopulationSettings::Get().Patrol;
        const auto* Factions = LivingWorld.GetFactionDatabase();
        const auto* Settlements = LivingWorld.GetSettlementRegistry();
        if (!Pawn || !Grid || !Factions || !Settlements) return false;
        const double Now = World.GetTimeSeconds();
        if (!bSawTraveler && VisitStarted < 0.) {
            ObserverStart = Pawn->GetActorTransform();
            ObserverView = PC.GetControlRotation();
            const FVector Origin = Pawn->GetActorLocation();
            for (int32 Y = 0; Y < Grid->GetHeight(); ++Y) {
                for (int32 X = 0; X < Grid->GetWidth(); ++X) {
                    const FMythicCellCoord Cell(X,Y);
                    const auto Territory = Grid->GetCell(Cell);
                    if (!Territory.DominantFaction.IsValid() || Territory.bPlayerOwned || Settlements->GetSettlementAtCell(Cell)
                        || !UMythicTerritoryPatrolSpawnerProcessor::IsTravelerCell(Territory.DominantFaction.Index, Cell, Patrol.TravelerSpawnChancePerCell)) continue;
                    FMythicFactionData Faction;
                    if (Factions->GetFaction(Territory.DominantFaction, Faction) && Faction.bAlive && Faction.Status == EMythicFactionStatus::Active) TravelerCells.Add(Cell);
                }
            }
            TravelerCells.StableSort([&](const auto& A, const auto& B) {
                return FVector::DistSquared2D(Origin, Grid->CellToWorld(A)) < FVector::DistSquared2D(Origin, Grid->CellToWorld(B));
            });
            TravelerCells.SetNum(FMath::Min(TravelerCells.Num(), 5));
            VisitStarted = Now;
        }
        if (!bSawTraveler && TravelerCellIndex < TravelerCells.Num()
            && (TravelerCellIndex == INDEX_NONE || Now - VisitStarted > 14. || (VisitedAt >= 0. && Now - VisitedAt >= FMath::Max(5.f, 4.f * Patrol.TerritoryPatrolSpawnIntervalSeconds)))) {
            ++TravelerCellIndex;
            VisitedAt = -1.;
            VisitStarted = Now;
            if (TravelerCells.IsValidIndex(TravelerCellIndex)) {
                DestinationFocus = Grid->CellToWorld(TravelerCells[TravelerCellIndex]);
                DestinationFocus.Z = ObserverStart.GetLocation().Z;
                if (!Streaming.IsValid()) {
                    Streaming = World.GetSubsystem<UWorldPartitionSubsystem>();
                    if (auto* Partition = Streaming.Get()) Partition->RegisterStreamingSourceProvider(this);
                }
            }
        }
        if (!bSawTraveler && TravelerCells.IsValidIndex(TravelerCellIndex)) {
            Out.SetStringField(TEXT("traveler_probe_cell"), TravelerCells[TravelerCellIndex].ToString());
            Out.SetNumberField(TEXT("traveler_probe_faction"), Grid->GetDominantFaction(TravelerCells[TravelerCellIndex]).Index);
            if (VisitedAt < 0. && (!Streaming.IsValid() || Streaming->IsStreamingCompleted(this))) {
                FJsonObject Evidence;
                if (MoveViewer(PC, DestinationFocus, FVector(100., 0., 0.), Evidence)) {
                    VisitedAt = Now;
                    bObserverMoved = true;
                }
            }
            Out.SetBoolField(TEXT("traveler_probe_at_cell"), VisitedAt >= 0. && Grid->WorldToCell(Pawn->GetActorLocation()) == TravelerCells[TravelerCellIndex]);
            return false;
        }
        if (bObserverMoved) {
            if (!Pawn->TeleportTo(ObserverStart.GetLocation(), ObserverStart.Rotator())) return false;
            ResetViewer(PC, ObserverView);
        }
        ReleaseDestination();
        bVisitComplete = true;
        Out.SetBoolField(TEXT("traveler_probe_restored"), true);
        Out.SetBoolField(TEXT("traveler_probe_observed"), bSawTraveler);
        return true;
    }

    void PrepareDestination(UWorld& World, const UMythicSettlementRegistry& Settlements, const UMythicTerritoryGrid& Grid) {
        TArray<int32> Ids;
        Settlements.GetAllSettlementIds(Ids);
        double Longest = -1;
        for (const int32 Id : Ids) {
            const auto* Data = Settlements.GetSettlementData(Id);
            if (!Data) continue;
            const FVector Center = Grid.CellToWorld(Data->CenterCell);
            const double Distance = FVector::DistSquared2D(Route.Anchor, Center);
            if (Distance <= Longest) continue;
            DestinationFocus = Data->SpawnPoints.IsEmpty() ? FVector(Center.X, Center.Y, Route.Anchor.Z) : Data->SpawnPoints[0].WorldLocation;
            DestinationRegion = Data->DisplayName.ToString();
            Longest = Distance;
        }
        if (!DestinationRegion.IsEmpty()) {
            Streaming = World.GetSubsystem<UWorldPartitionSubsystem>();
            if (auto* Partition = Streaming.Get()) Partition->RegisterStreamingSourceProvider(this);
        }
    }

    void FlushCensus() {
        if (!PendingCensus.IsEmpty() && FFileHelper::SaveStringToFile(PendingCensus, *File,
                FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append | FILEWRITE_AllowRead)) {
            PendingCensus.Reset();
        }
    }

    void SelectTarget(UWorld& World, UMythicPersistentNPCRegistry& Registry, const FVector& Origin) {
        double BestDistance = DBL_MAX;
        for (TActorIterator<AMythicNPCCharacter> It(&World); It; ++It) {
            const auto* Presentation = It->GetEntityPresentationComponent_Implementation();
            if (!Presentation || !Presentation->GetPublicIdentitySnapshot().IsActive() || It->IsHidden()) {
                continue;
            }
            const auto& Identity = Presentation->GetAuthorityEntityId();
            const auto* Resident = Registry.FindResident(Identity);
            const auto* Renderer = It->FindComponentByClass<UMythicAppearanceRenderer>();
            const auto* Record = Registry.FindIdentityRecord(Identity);
            if (!Resident || !Record || Record->Provenance != EMythicEntityIdentityProvenance::SettlementPopulation
                    || !Renderer || Renderer->GetPublicState().Parts.IsEmpty()) {
                continue;
            }
            const double Dist = FVector::DistSquared2D(It->GetActorLocation(), Origin);
            if (Dist < BestDistance) {
                BestDistance = Dist;
                Route.Target = Identity;
                Route.Subject = *It;
                Route.Anchor = It->GetActorLocation();
                Route.TargetRole = Resident->RoleTag.ToString();
            }
        }
    }

    void ExerciseMovement(UWorld& World) {
        AMythicNPCCharacter* NPC = Route.GetTargetBody();
        if (Route.Phase != 1 || !NPC) {
            return;
        }
        const double Now = World.GetTimeSeconds();
        if (Now - Route.Start < Interval + 5.) {
            return;
        }
        if (Route.bStopped) {
            if (Route.JumpedAt < 0 && NPC->CanJump()) {
                Route.JumpedAt = Now;
                NPC->Jump();
            } else if (Route.JumpedAt >= 0) {
                if (!Route.bReleasedJump && Now - Route.JumpedAt >= .15) {
                    NPC->StopJumping();
                    Route.bReleasedJump = true;
                }
                if (const auto* Movement = NPC->GetCharacterMovement()) {
                    Route.bAirborne |= Movement->IsFalling();
                    if (!Route.bLanded && Route.bAirborne && Movement->IsMovingOnGround() && NPC->GetLastLandedTime() >= Route.JumpedAt) {
                        Route.bLanded = true;
                        Route.LandedAt = NPC->GetLastLandedTime();
                    }
                }
            }
            return;
        }
        auto* AI = Cast<AAIController>(NPC->GetController());
        UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
        if (!AI || !Nav) {
            return;
        }
        if (Route.MoveStarted < 0) {
            for (const FVector& Offset : {FVector(1400, 250, 0), FVector(-300, 1400, 0), FVector(-1400, -250, 0)}) {
                FNavLocation Goal;
                if (Nav->ProjectPointToNavigation(NPC->GetActorLocation() + Offset, Goal, FVector(250, 250, 550))
                        && AI->MoveToLocation(Goal.Location, 40.f, true, true, false, false, nullptr, false)
                            == EPathFollowingRequestResult::RequestSuccessful) {
                    Route.MoveStarted = Now;
                    Route.Mover = AI;
                    break;
                }
            }
        } else if (Route.Mover.Get() == AI) {
            const double Speed = NPC->GetVelocity().Size2D();
            Route.MaxTestSpeed = FMath::Max(Route.MaxTestSpeed, Speed);
            if (Speed > 20. && Route.StopAt < 0) {
                Route.StopAt = Now + 2.5;
            }
            if ((Route.StopAt >= 0 && Now >= Route.StopAt) || Now - Route.MoveStarted > 9.) {
                AI->StopMovement();
                Route.bStopped = true;
            }
        }
    }

    void Advance(UWorld& World, UMythicPersistentNPCRegistry& Registry, FJsonObject& Out,
                 TArrayView<APlayerController*> Players) {
        // The near/far route moves two observers. A listen host with two remote clients still records all three cameras.
        constexpr int32 Observers = 2;
        if (Players.Num() < Observers) {
            return;
        }
        Players = Players.Left(Observers);
        const double Now = World.GetTimeSeconds();
        if (BothJoined < 0) {
            BothJoined = Now;
        }
        if (Now - BothJoined < Warmup) {
            if (!bClockOnly && !bExercisedCamera && Now - BothJoined >= Warmup / 2) {
                ExerciseCameraOcclusion(*Players[0], *Players[1]);
                bExercisedCamera = true;
            }
            return;
        }
        if (!Route.Target.IsValid()) {
            SelectTarget(World, Registry, FixedAnchor.Get(Players[0]->GetPawn()->GetActorLocation()));
            if (!Route.Target.IsValid()) {
                return;
            }
            if (FixedAnchor.IsSet()) Route.Anchor = FixedAnchor.GetValue();
        }
        auto* LivingWorld = World.GetSubsystem<UMythicLivingWorldSubsystem>();
        if (Route.Start < 0.) {
            if (!LivingWorld || !VisitTravelerTerritory(World, *LivingWorld, *Players[1], Out)) return;
            Route.Start = Now;
        }
        const int32 DesiredPhase = FMath::Min(FMath::FloorToInt((Now - Route.Start) / Interval), PhaseCount);
        if (LivingWorld && LivingWorld->GetSettlementRegistry() && LivingWorld->GetTerritoryGrid()) {
            const auto Cell = LivingWorld->GetTerritoryGrid()->WorldToCell(Route.Anchor);
            const auto* Settlement = LivingWorld->GetSettlementRegistry()->GetSettlementAtCell(Cell);
            if (Settlement) {
                Out.SetStringField(TEXT("target_region"), Settlement->DisplayName.ToString());
            }
            if (DesiredPhase == 3 && DestinationRegion.IsEmpty()) {
                PrepareDestination(World, *LivingWorld->GetSettlementRegistry(), *LivingWorld->GetTerritoryGrid());
            }
        }
        if (!DestinationRegion.IsEmpty()) Out.SetStringField(TEXT("destination_region"), DestinationRegion);
        if (const auto* Partition = Streaming.Get()) Out.SetBoolField(TEXT("destination_loaded"), Partition->IsStreamingCompleted(this));
        if (DesiredPhase == PhaseCount) ReleaseDestination();
        Out.SetStringField(TEXT("target_id"), Route.Target.ToDebugString());
        Out.SetBoolField(TEXT("fixed_anchor"), FixedAnchor.IsSet());
        if (bCheckResidentReturn) Out.SetBoolField(TEXT("check_resident_return"), true);
        if (FixedAnchor.IsSet()) VectorField(Out, TEXT("route_observer_anchor"), FixedAnchor.GetValue());
        if (const AMythicNPCCharacter* Body = Route.GetTargetBody()) {
            VectorField(Out, TEXT("target_world"), Body->GetActorLocation());
        }
        Out.SetStringField(TEXT("target_role"), Route.TargetRole);
        Out.SetBoolField(TEXT("movement_requested"), Route.MoveStarted >= 0);
        Out.SetBoolField(TEXT("movement_stopped"), Route.bStopped);
        Out.SetBoolField(TEXT("jump_airborne"), Route.bAirborne);
        Out.SetBoolField(TEXT("jump_landed"), Route.bLanded);
        Out.SetNumberField(TEXT("jump_requested_time"), Route.JumpedAt);
        Out.SetNumberField(TEXT("jump_landed_time"), Route.LandedAt);
        Out.SetNumberField(TEXT("movement_peak_cm_s"), Route.MaxTestSpeed);
        VectorField(Out, TEXT("target_anchor"), Route.Anchor);
        if (DesiredPhase != Route.Phase && DesiredPhase < PhaseCount) {
            if (bExercisePush) {
                auto* State = World.GetGameStateChecked<AMythicGameState>();
                if (DesiredPhase == 1 || DesiredPhase == 3) {
                    State->AuthoritySetSessionRule(SESSION_RULE_FRIENDLYFIRE, !State->GetSessionRuleBool(SESSION_RULE_FRIENDLYFIRE), nullptr);
                } else if (DesiredPhase == 2) {
                    State->AdvanceWorldTier();
                }
            }
            FArray Results;
            for (int32 Index = 0; Index < Players.Num(); ++Index) {
                const bool bNear = Index == 0 ? (DesiredPhase == 0 || DesiredPhase == 3) : DesiredPhase == 1;
                FVector CurrentEye;
                FRotator CurrentView;
                Players[Index]->GetPlayerViewPoint(CurrentEye, CurrentView);
                const double Heading = FixedAnchor.IsSet() ? 0. : CurrentView.Yaw;
                const FVector Facing = FRotator(0, Heading + (Index == 0 ? -12.f : 12.f), 0).Vector();
                FVector Focus = Route.Anchor;
                FVector CameraOffset = -Facing * (bNear ? 650. : FarDistance);
                if (DesiredPhase == 4) {
                    CameraOffset = -Facing * 650.;
                    if (Index == 1 && !DestinationRegion.IsEmpty()) Focus = DestinationFocus;
                    if (bCheckResidentReturn && Index == 0) {
                        if (const auto* Body = Route.GetTargetBody()) {
                            Focus = Body->GetActorLocation();
                            CameraOffset = -Facing * 140.;
                        }
                    }
                }
                FObject Result = MakeShared<FJsonObject>();
                Result->SetStringField(TEXT("distance"), bNear ? TEXT("near") : TEXT("far"));
                Result->SetNumberField(TEXT("player"), Players[Index]->PlayerState->GetPlayerId());
                Result->SetBoolField(TEXT("teleported"), MoveViewer(*Players[Index], Focus, CameraOffset, *Result));
                Append(Results, Result);
            }
            Out.SetArrayField(TEXT("route_change"), Results);
        }
        if (bCheckResidentReturn && DesiredPhase == 4 && InteractionApproachAttempts < 3) {
            auto* Body = Route.GetTargetBody();
            auto* Viewer = Players[0];
            if (Body && !UMythicInteractionComponent::IsWithinInteractionRange(*Viewer->GetPawn(), *Body)) {
                ++InteractionApproachAttempts;
                const FVector Side = (Viewer->GetPawn()->GetActorLocation() - Body->GetActorLocation()).GetSafeNormal2D();
                FObject Approach = MakeShared<FJsonObject>();
                Approach->SetBoolField(TEXT("teleported"), MoveViewer(*Viewer, Body->GetActorLocation(), Side * 140., *Approach));
                Out.SetObjectField(TEXT("interaction_approach"), Approach);
            }
        }
        Route.Phase = DesiredPhase;
        Out.SetNumberField(TEXT("phase"), DesiredPhase);
    }

    void WriteSample(const FObject& Out) {
        FString Line;
        const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
        FJsonSerializer::Serialize(Out, Writer);
        Line += LINE_TERMINATOR;
        PendingCensus += Line;
        FlushCensus();
        if (!PendingCensus.IsEmpty()) {
            UE_LOG(LogTemp, Warning, TEXT("Population QA will retry writing %s"), *File);
            if (PendingCensus.Len() > 4 * 1024 * 1024) PendingCensus = MoveTemp(Line);
        }
    }

    bool PlaceObservers(const FMythicMassViewers& Viewers) {
        TArray<APlayerController*, TInlineAllocator<4>> Players;
        double Diameter = 0.;
        for (const auto& Viewer : Viewers.All()) {
            if (!Viewer.bTracksBody) continue;
            auto* PC = Viewer.Controller.Get();
            const auto* Player = Cast<AMythicCharacter>(Viewer.Pawn.Get());
            FVector Pending;
            if (!Player || !PC || Viewer.bLoading || Player->GetPendingSpawnGroundingAnchor(Pending)) return false;
            Players.Add(PC);
            Diameter = FMath::Max(Diameter, 2. * Player->GetCapsuleComponent()->GetScaledCapsuleRadius());
        }
        if (!FixedAnchor.IsSet()) return true;
        for (int32 Index = 0; Index < Players.Num(); ++Index) {
            const double Angle = UE_TWO_PI * Index / Players.Num();
            const FVector Offset = FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.) * (Players.Num() * Diameter);
            FJsonObject Evidence;
            if (!MoveViewer(*Players[Index], FixedAnchor.GetValue(), Offset, Evidence)) return false;
        }
        return true;
    }

    void SampleAgents(UWorld& World) {
        const auto& Viewers = FMythicMassViewers::Read(World);
        auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
        auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
        auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
        const auto* Grid = Living && Living->IsSystemActive() ? Living->GetTerritoryGrid() : nullptr;
        if (!Viewers.NumPlayers() || Viewers.NumPlayers() < RequiredViewers || !Mass || !Grid || !Nav) return;

        const double Now = FPlatformTime::Seconds();
        if (BothJoined < 0.) {
            if (!PlaceObservers(Viewers)) return;
            BothJoined = Now;
        }
        if (Now - BothJoined < Warmup) return;

        auto& Manager = Mass->GetMutableEntityManager();
        const auto& Policy = UMythicPopulationSettings::Get();
        const auto& Placement = UMythicIdentitySettings::Get();
        const auto Counts = FMythicPopulationSample::Read(Manager, &LastPositions);
        const int32 Needed = RequestedAgents - Counts.ActiveWithoutBody;
        if (Needed > 0) {
            TArray<FMythicHumanoidPedData> Batch;
            const int32 Count = FMath::Min(Policy.Spawner.MaxSpawnsPerTick, Needed);
            Batch.Reserve(Count);
            for (int32 i = 0; i < Count; ++i) {
                const auto& Viewer = Viewers.All()[ProbeSeed % Viewers.All().Num()];
                ++ProbeSeed;
                if (!Viewer.bTracksBody || Viewer.bLoading) continue;
                const FVector Point = Viewer.Location + MythicPlacement::ScatterOffset(ProbeSeed, Policy.MaxDistance);
                FNavLocation Floor;
                if (!Nav->ProjectPointToNavigation(Point, Floor, Placement.NavProjectionExtent)) continue;
                FMythicPedSpawnRequest Request;
                Request.Cell = Grid->WorldToCell(Floor.Location);
                Request.Location = Floor.Location;
                Request.Seed = ProbeSeed;
                MythicPedFactory::FRoleBatch Options;
                FMythicHumanoidPedData Ped;
                if (MythicPedFactory::Resolve(*Living, Request, Options)
                    && MythicPedFactory::PrepareSpawn(*Living, Request, Options, Ped)) Batch.Add(MoveTemp(Ped));
            }
            AddedAgents += MythicPedFactory::CreateHumanoidEntities(Manager, Batch).Num();
        }
        FObject Out = MakeShared<FJsonObject>();
        Out->SetNumberField(TEXT("time"), Now);
        Out->SetNumberField(TEXT("workers"), FTaskGraphInterface::Get().GetNumWorkerThreads());
        Out->SetNumberField(TEXT("players"), Viewers.NumPlayers());
        Out->SetNumberField(TEXT("records"), Counts.Records);
        Out->SetNumberField(TEXT("added"), AddedAgents);
        Out->SetNumberField(TEXT("agents"), Counts.Agents);
        if (FixedAnchor.IsSet()) {
            VectorField(*Out, TEXT("anchor"), FixedAnchor.GetValue());
            double Furthest = 0.;
            for (const auto& Viewer : Viewers.All()) {
                if (Viewer.bTracksBody) Furthest = FMath::Max(Furthest, FVector::Dist2D(Viewer.Location, FixedAnchor.GetValue()));
            }
            Out->SetNumberField(TEXT("max_viewer_distance_m"), Furthest / 100.);
        }
        Out->SetNumberField(TEXT("active_without_body"), Counts.ActiveWithoutBody);
        Out->SetNumberField(TEXT("moving_without_body"), Counts.MovingWithoutBody);
        Out->SetNumberField(TEXT("distance_m"), Counts.DistanceMeters);
        Out->SetNumberField(TEXT("bodies"), Counts.Bodies);
        Out->SetNumberField(TEXT("obstacles"), Counts.Obstacles);
        Out->SetNumberField(TEXT("pending"), Counts.Pending);
        Out->SetNumberField(TEXT("queued"), Counts.Queued);
        Out->SetNumberField(TEXT("resting"), Counts.Resting);
        WriteSample(Out);
    }

    bool Sample(float) {
        const double WallTime = FPlatformTime::Seconds();
        const bool bCensus = WallTime >= NextCensus;
        if (bCensus) {
            NextCensus = WallTime + SampleInterval;
        }
        if (bCensus && IFileManager::Get().FileExists(*FPaths::ChangeExtension(File, TEXT("stop")))) {
            FPlatformMisc::RequestExit(false, TEXT("Mythic population QA complete"));
            return false;
        }
        if (Route.Phase == PhaseCount) {
            if (bCensus) FlushCensus();
            return true;
        }
        UWorld* World = nullptr;
        for (const FWorldContext& Context : GEngine->GetWorldContexts()) {
            UWorld* Candidate = Context.World();
            if (Context.WorldType == EWorldType::Game && Candidate && Candidate->HasBegunPlay()
                    && Candidate->GetNetMode() != NM_Standalone
                    && Candidate->GetMapName().Contains(TEXT("IslandMap_WP"))) {
                World = Candidate;
                break;
            }
        }
        if (!World || !World->GetGameInstance() || !World->GetGameState()) {
            return true;
        }
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicPopulationQA_Sample);
        const ENetMode Mode = World->GetNetMode();
        const bool bServer = Mode == NM_DedicatedServer || Mode == NM_ListenServer;
        const auto* Clock = World->GetSubsystem<UMythicClockSubsystem>();
        if (RequestedAgents > 0 && bServer) {
            if (bCensus) SampleAgents(*World);
            return true;
        }
        const double SampleServerTime = World->GetGameState()->GetServerWorldTimeSeconds();
        const double SampleClock = Clock ? Clock->GetWorldTime() : 0.0;
        if (Clock) {
            // The local network harness runs every process on one host. Process start times differ, but
            // the monotonic counter is shared, so the verifier can compare real frames without an RPC.
            ClockReadings.Add({WallTime, SampleClock});
        }
        if (!bClockOnly && WallTime >= NextActionSample) {
            const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
            const double ActionStep =
                ClockSettings ? ClockSettings->CadenceInterval(ClockSettings->ScheduleTransitionCadenceId) : 0.0;
            NextActionSample = WallTime + ActionStep;
            if (bServer) {
                ExerciseMovement(*World);
            } else {
                SampleNativeGestures(*World, File);
            }
        }
        if (!bCensus) return true;
        FObject Out = MakeShared<FJsonObject>();
        Out->SetNumberField(TEXT("server_time"), SampleServerTime);
        if (const auto* GameState = Cast<AMythicGameState>(World->GetGameState())) {
            Out->SetNumberField(TEXT("server_time_sample_age_s"), GameState->GetServerTimeSampleAgeSeconds());
            Out->SetNumberField(TEXT("tier"), GameState->HighestWorldTier);
            Out->SetBoolField(TEXT("friendly_fire"), GameState->GetSessionRuleBool(SESSION_RULE_FRIENDLYFIRE));
            Out->SetNumberField(TEXT("rules_revision"), GameState->GetSessionRulesRevision());
        }
        if (const auto* State = AMythicLivingWorldReplicator::ForWorld(World)) {
            Out->SetNumberField(TEXT("faction_rows"), State->GetAllFactionProxies().Num());
            Out->SetNumberField(TEXT("territory_rows"), State->GetAllTerritoryProxies().Num());
            Out->SetNumberField(TEXT("settlement_rows"), State->GetAllSettlementProxies().Num());
            Out->SetNumberField(TEXT("encounter_rows"), State->GetAllEncounterProxies().Num());
        }
        if (const auto* Driver = World->GetNetDriver()) {
            Out->SetStringField(TEXT("net_driver"), Driver->GetClass()->GetPathName());
            Out->SetBoolField(TEXT("iris"), Driver->IsUsingIrisReplication());
            const auto* IrisPush = IConsoleManager::Get().FindConsoleVariable(TEXT("net.Iris.PushModelMode"));
            Out->SetBoolField(TEXT("iris_push"), IrisPush && IrisPush->GetInt() > 0);
            if (bServer) Out->SetNumberField(TEXT("net_hz"), Driver->GetNetServerMaxTickRate());
        }
        if (Clock) {
            FArray Frames;
            Frames.Reserve(ClockReadings.Num() * 2);
            for (const auto& Reading : ClockReadings) {
                Frames.Add(MakeShared<FJsonValueNumber>(Reading.Captured));
                Frames.Add(MakeShared<FJsonValueNumber>(Reading.Seconds));
            }
            Out->SetArrayField(TEXT("clock_frames"), MoveTemp(Frames));
            ClockReadings.Reset();
            Out->SetNumberField(TEXT("clock_seconds"), SampleClock);
            Out->SetNumberField(TEXT("game_hour"), Clock->GetGameHour());
            Out->SetNumberField(TEXT("season"), static_cast<int32>(Clock->GetSeason()));
            Out->SetNumberField(TEXT("day_phase"), static_cast<int32>(Clock->GetDayPhase()));
            Out->SetBoolField(TEXT("clock_paused"), Clock->IsPaused());
        }
        Out->SetNumberField(TEXT("process_seconds"), FPlatformTime::Seconds() - GStartTime);
        Out->SetNumberField(TEXT("engine_frame"), GFrameCounter);
        Out->SetBoolField(TEXT("dedicated"), Mode == NM_DedicatedServer);
        Out->SetBoolField(TEXT("authority"), bServer);
        Out->SetNumberField(TEXT("task_workers"), FTaskGraphInterface::Get().GetNumWorkerThreads());
        Out->SetNumberField(TEXT("platform_workers"), FPlatformMisc::NumberOfWorkerThreadsToSpawn());
        Out->SetBoolField(TEXT("server_target"), UE_SERVER != 0);
#if WITH_PUSH_MODEL
        if (bServer) {
            auto& Console = IConsoleManager::Get();
            const auto* Properties = Console.FindConsoleVariable(TEXT("net.PushModelValidateProperties"));
            const auto* Skips = Console.FindConsoleVariable(TEXT("net.PushModelValidateSkipUpdate"));
            Out->SetBoolField(TEXT("push_validating"), Properties && Skips && Properties->GetBool() && Skips->GetBool());
        }
        Out->SetBoolField(TEXT("push_model"), IS_PUSH_MODEL_ENABLED());
#else
        Out->SetBoolField(TEXT("push_model"), false);
#endif
        if (const auto* WeatherView = World->GetSubsystem<UMythicWeatherViewSubsystem>()) {
            const auto& Weather = WeatherView->GetProjection();
            Out->SetNumberField(TEXT("weather_asset"), Weather.Current);
            Out->SetNumberField(TEXT("weather_seed"), Weather.CurrentSeed);
            Out->SetNumberField(TEXT("weather_next"), Weather.Next);
            Out->SetNumberField(TEXT("weather_blend_start"), Weather.BlendStartedAt);
        }
        auto* LivingWorld = bServer ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
        auto* Registry = LivingWorld ? LivingWorld->GetPersistentNPCRegistry() : nullptr;
        TArray<APlayerController*> Players;
        for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It) {
            APlayerController* PC = It->Get();
            if (PC && PC->GetPawn() && PC->PlayerState && (bServer || PC->IsLocalPlayerController())) {
                Players.Add(PC);
            }
        }
        // The same two remote observers follow the route on either host. Keep the listen player's own camera in the census.
        Players.Sort([](const APlayerController& A, const APlayerController& B) {
            if (A.IsLocalPlayerController() != B.IsLocalPlayerController()) return B.IsLocalPlayerController();
            return A.PlayerState->GetPlayerId() < B.PlayerState->GetPlayerId();
        });
        if (Registry && LivingWorld) {
            int32 RemotePlayers = Players.Num();
            while (RemotePlayers && Players[RemotePlayers - 1]->IsLocalPlayerController()) --RemotePlayers;
            Advance(*World, *Registry, *Out, MakeArrayView(Players).Left(RemotePlayers));
            if (!bClockOnly) {
                bSawTraveler |= MassPopulation(*Out, *World, *LivingWorld, *Registry, Route.Target);
            }
        }
        FArray Cameras;
        for (const auto* PC : Players) {
            FObject Row = MakeShared<FJsonObject>();
            Row->SetNumberField(TEXT("player"), PC->PlayerState->GetPlayerId());
            Row->SetBoolField(TEXT("local"), PC->IsLocalPlayerController());
            if (bServer && Route.Target.IsValid()) {
                if (const AMythicNPCCharacter* Subject = Route.GetTargetBody()) {
                    const auto Public = Subject->GetEntityPresentationComponent_Implementation()->GetPresentationInstance();
                    const auto* View = PC->FindComponentByClass<UMythicMassHumanoidView>();
                    Row->SetBoolField(TEXT("target_acknowledged"), View && View->IsConfirmed(Public));
                    Row->SetBoolField(TEXT("target_relevant"), Subject->IsNetRelevantFor(PC, PC->GetViewTarget(), PC->GetPawn()->GetActorLocation()));
                }
            }
            VectorField(*Row, TEXT("pawn"), PC->GetPawn()->GetActorLocation());
            FVector Eye;
            FRotator Direction;
            PC->GetPlayerViewPoint(Eye, Direction);
            VectorField(*Row, TEXT("eye"), Eye);
            VectorField(*Row, TEXT("forward"), Direction.Vector());
            if (LivingWorld && LivingWorld->GetTerritoryGrid() && LivingWorld->GetSettlementRegistry()) {
                const FMythicCellCoord Cell = LivingWorld->GetTerritoryGrid()->WorldToCell(Eye);
                const auto* Settlement = LivingWorld->GetSettlementRegistry()->GetSettlementAtCell(Cell);
                Row->SetStringField(TEXT("cell"), Cell.ToString());
                Row->SetStringField(TEXT("region"), Settlement ? Settlement->DisplayName.ToString() : TEXT("OutsideSettlement"));
            }
            Append(Cameras, Row);
        }
        Out->SetArrayField(TEXT("cameras"), Cameras);
        if (!bClockOnly) {
            FArray Bodies;
            TArray<AMythicNPCCharacter*> NPCs;
            int32 Parked = 0;
            for (TActorIterator<AMythicNPCCharacter> It(World); It; ++It) {
                if (It->IsA<AMythicCreatureCharacter>()) {
                    continue;
                }
                const auto* Presentation = It->GetEntityPresentationComponent_Implementation();
                if (Presentation && Presentation->GetPublicIdentitySnapshot().IsActive()) {
                    NPCs.Add(*It);
                } else if (It->IsHidden() && !It->GetActorEnableCollision() && !It->GetController()) {
                    ++Parked;
                }
            }
            if (!Players.IsEmpty()) {
                const FVector Eye = Players[0]->GetPawn()->GetActorLocation();
                NPCs.Sort([Eye](const AMythicNPCCharacter& A, const AMythicNPCCharacter& B) {
                    return FVector::DistSquared(A.GetActorLocation(), Eye) < FVector::DistSquared(B.GetActorLocation(), Eye);
                });
            }
            for (int32 I = 0; I < NPCs.Num(); ++I) {
                auto* Presentation = NPCs[I]->GetEntityPresentationComponent_Implementation();
                const FString PublicInstance = Presentation->GetPresentationInstance().ToDebugString();
                const bool bTarget = bServer ? Route.Target.IsValid() && Presentation->GetAuthorityEntityId() == Route.Target
                                             : PublicInstance == FocusInstance;
                if (bServer && bTarget) Route.Subject = NPCs[I];
                if (bServer && Route.Target.IsValid() && Presentation->GetAuthorityEntityId() == Route.Target
                        && PublicInstance != FocusInstance) {
                    FocusInstance = PublicInstance;
                    FFileHelper::SaveStringToFile(FocusInstance, *FPaths::Combine(FPaths::GetPath(File), TEXT("public-subject.txt")),
                        FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                }
                auto Row = Body(*NPCs[I], *Presentation, Registry, !bServer && (I < MaxContactBodies || PublicInstance == FocusInstance));
                if (bTarget && bCheckResidentReturn && !Players.IsEmpty()) {
                    auto* Viewer = Players[0];
                    FMythicInteractionData Interaction;
                    Row->SetBoolField(TEXT("interaction_provider"), IMythicInteractable::Execute_GetInteractionData(NPCs[I], Viewer, Interaction));
                    Row->SetBoolField(TEXT("interaction_offered"), Interaction.PrimaryAction.IsAvailable() || Interaction.SecondaryAction.IsAvailable());
                    Row->SetBoolField(TEXT("interaction_in_range"), UMythicInteractionComponent::IsWithinInteractionRange(*Viewer->GetPawn(), *NPCs[I]));
                    Row->SetNumberField(TEXT("interaction_distance_cm"), FVector::Dist(Viewer->GetPawn()->GetActorLocation(), NPCs[I]->GetActorLocation()));
                    if (bServer) {
                        TMap<FString, int32> Inventory;
                        for (const auto* InventoryComponent : NPCs[I]->GetInventoryView()) {
                            for (const auto& Slot : InventoryComponent->GetAllSlots()) {
                                if (const auto* Item = Slot.SlottedItemInstance.Get()) {
                                    Inventory.FindOrAdd(GetPathNameSafe(Item->GetItemDefinition())) += Item->GetStacks();
                                }
                            }
                        }
                        Row->SetObjectField(TEXT("authority_inventory"), Counts(Inventory));
                    }
                }
                Append(Bodies, Row);
            }
            Out->SetArrayField(TEXT("bodies"), Bodies);
            Out->SetNumberField(TEXT("parked"), Parked);
            if (!bServer && Players.Num() == 1) {
                FFileHelper::LoadFileToString(FocusInstance, *FPaths::Combine(FPaths::GetPath(File), TEXT("public-subject.txt")));
                SampleHumanoidView(*Out, *World, *Players[0], FocusInstance, bCatalogSampled);
            }
            if (bServer) {
                FArray Spawners;
                for (TActorIterator<AMythicDesignerSpawner> It(World); It; ++It) {
                    FObject Row = MakeShared<FJsonObject>();
                    Row->SetStringField(TEXT("actor"), It->GetName());
                    Row->SetNumberField(TEXT("live"), It->GetLiveCount());
                    Row->SetNumberField(TEXT("spawned"), It->GetSpawnsEver());
                    Append(Spawners, Row);
                }
                Out->SetArrayField(TEXT("designer_spawners"), Spawners);
            }
        }
        TArray<UClass *> AuthorityClasses;
        GetDerivedClasses(UMythicAuthorityWorldSubsystem::StaticClass(), AuthorityClasses, true);
        int32 AuthoritySubsystemCount = 0;
        FArray AuthorityLeaks;
        for (UClass *Class : AuthorityClasses) {
            if (!Class || Class->HasAnyClassFlags(CLASS_Abstract)) {
                continue;
            }
            if (World->GetSubsystemBase(Class) != nullptr) {
                ++AuthoritySubsystemCount;
                if (!bServer) {
                    AuthorityLeaks.Add(MakeShared<FJsonValueString>(Class->GetName()));
                }
            }
        }
        Out->SetNumberField(TEXT("authority_subsystem_count"), AuthoritySubsystemCount);
        if (!bServer) {
            Out->SetArrayField(TEXT("authority_subsystem_leaks"), AuthorityLeaks);
        }
        WriteSample(Out);
        return true;
    }
};

static TWeakPtr<FProbe> ResidentReturnProbe;

void RecordResidentPlacement(UWorld& World, const FMassEntityHandle& Entity, const FMythicIdentityFragment& Identity,
        const FMythicPlacementParams& Params, const FVector& Center, const AMythicNPCCharacter* Body, EMythicSpawnPlacementResult Result) {
    const auto Probe = ResidentReturnProbe.Pin();
    if (!Probe || Probe->Route.Target != Identity.GetEntityId()) return;
    auto* Interest = World.GetSubsystem<UMythicMassHumanoidInterestSubsystem>();
    if (!Interest) return;
    FObject Event = MakeShared<FJsonObject>();
    Event->SetNumberField(TEXT("server_time"), World.GetTimeSeconds());
    Event->SetStringField(TEXT("instance"), Probe->FocusInstance);
    Event->SetBoolField(TEXT("prepared"), Body != nullptr);
    Event->SetNumberField(TEXT("placement"), static_cast<int32>(Result));
    VectorField(*Event, TEXT("checked_center"), Center);
    FTransform Resting;
    if (Interest->GetRestingPlacement(Entity, Identity.GetEntityId(), Identity.Cell, Resting)) {
        VectorField(*Event, TEXT("resting_capsule"), Resting.GetLocation());
    }
    FArray Observers;
    for (auto It = World.GetPlayerControllerIterator(); It; ++It) {
        auto* Viewer = It->Get();
        if (!Viewer || !Viewer->GetPawn() || !Viewer->PlayerState) continue;
        FObject Evidence = MakeShared<FJsonObject>();
        Evidence->SetNumberField(TEXT("player"), Viewer->PlayerState->GetPlayerId());
        const auto* View = Viewer->FindComponentByClass<UMythicMassHumanoidView>();
        if (View) {
            const auto* Row = View->GetVisible().FindByPredicate([&](const auto& S) {
                return S.Instance.ToDebugString() == Probe->FocusInstance;
            });
            Evidence->SetBoolField(TEXT("has_row"), Row != nullptr);
            Evidence->SetBoolField(TEXT("lease"), Row && View->IsConfirmed(Row->Instance));
            if (Row) VectorField(*Evidence, TEXT("owner_mesh"), Row->Location);
        }
        const bool bVerified = Interest->IsRestingRepresentationConfirmed(Entity, Identity.GetEntityId(), Identity.Cell, Center, *Viewer, Body);
        Evidence->SetBoolField(TEXT("rendered_proof"), bVerified);
        if (Body) Evidence->SetBoolField(TEXT("prepared_relevant"), Body->IsNetRelevantFor(Viewer, Viewer->GetViewTarget(), Viewer->GetPawn()->GetActorLocation()));
        Evidence->SetNumberField(TEXT("distance_cm"), FVector::Dist(Center, Viewer->GetPawn()->GetActorLocation()));
        const auto Observation = MythicPlacement::GetObservation(*Viewer, Center, Params.CapsuleRadius, Params.CapsuleHalfHeight,
            Body, [bVerified](const APlayerController&) { return bVerified; });
        const TCHAR* Reason = TEXT("clear");
        if (Observation == MythicPlacement::EObservation::Clearance) Reason = TEXT("physical_clearance");
        if (Observation == MythicPlacement::EObservation::Loading) Reason = TEXT("world_loading");
        if (Observation == MythicPlacement::EObservation::Visible) Reason = TEXT("line_of_sight");
        Evidence->SetStringField(TEXT("observer_blocker"), Reason);
        Append(Observers, Evidence);
    }
    Event->SetArrayField(TEXT("viewers"), Observers);
    FString Line;
    auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
    if (FJsonSerializer::Serialize(Event, Writer)) {
        FFileHelper::SaveStringToFile(Line + LINE_TERMINATOR, *FPaths::ChangeExtension(Probe->File, TEXT("admission.jsonl")),
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append | FILEWRITE_AllowRead);
    }
}

static FDelayedAutoRegisterHelper RegisterProbe(EDelayedRegisterRunPhase::EndOfEngineInit, [] {
    if (IsRunningCommandlet() || GIsEditor || !FParse::Param(FCommandLine::Get(), TEXT("MythicPopulationQA"))) {
        return;
    }
    TSharedRef<FProbe> Probe = MakeShared<FProbe>();
    Probe->File = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("PopulationQA.jsonl"));
    FParse::Value(FCommandLine::Get(), TEXT("MythicPopulationQAAgents="), Probe->RequestedAgents);
    FParse::Value(FCommandLine::Get(), TEXT("MythicPopulationQAViewers="), Probe->RequiredViewers);
    FParse::Value(FCommandLine::Get(), TEXT("MythicPopulationQAOutput="), Probe->File);
    FParse::Value(FCommandLine::Get(), TEXT("MythicPopulationQAPhase="), Probe->Interval);
    FParse::Value(FCommandLine::Get(), TEXT("MythicPopulationQAWarmup="), Probe->Warmup);
    Probe->bVisitTravelerTerritory = FParse::Param(FCommandLine::Get(), TEXT("MythicPopulationQATraveler"));
    Probe->bCheckResidentReturn = FParse::Param(FCommandLine::Get(), TEXT("MythicPopulationQAResidentReturn"));
    Probe->bExercisePush = FParse::Param(FCommandLine::Get(), TEXT("MythicPopulationQAPush"));
    Probe->bClockOnly = FParse::Param(FCommandLine::Get(), TEXT("MythicPopulationQAClockOnly"));
    if (Probe->bCheckResidentReturn) ResidentReturnProbe = Probe;
    FParse::Value(FCommandLine::Get(), TEXT("MythicPopulationQAFar="), Probe->FarDistance);
    FString AnchorText;
    if (FParse::Value(FCommandLine::Get(), TEXT("MythicPopulationQAAnchor="), AnchorText, false)) {
        TArray<FString> Coordinates;
        AnchorText.ParseIntoArray(Coordinates, TEXT(","), false);
        FVector Anchor;
        if (Coordinates.Num() != 3 || !LexTryParseString(Anchor.X, *Coordinates[0]) || !LexTryParseString(Anchor.Y, *Coordinates[1])
                || !LexTryParseString(Anchor.Z, *Coordinates[2]) || Anchor.ContainsNaN()) {
            UE_LOG(LogTemp, Error, TEXT("Population QA anchor requires three finite world coordinates: X,Y,Z"));
            return;
        }
        Probe->FixedAnchor = Anchor;
    }
    Probe->Interval = FMath::Clamp(Probe->Interval, 10., 120.);
    Probe->Warmup = FMath::Clamp(Probe->Warmup, 15., 300.);
    Probe->FarDistance = FMath::Clamp(Probe->FarDistance, 2000., 30000.);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Probe](float Delta) {
        return Probe->Sample(Delta);
    }), 0.0f);
});
}
#endif
