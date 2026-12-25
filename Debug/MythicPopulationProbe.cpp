#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "World/EnvironmentController/MythicWeatherViewSubsystem.h"
#include "HAL/PlatformMisc.h"
#include "HAL/IConsoleManager.h"
#include "Mass/MythicPopulationAdmission.h"
#include "Settings/MythicPopulationSettings.h"
#include "Async/TaskGraphInterfaces.h"
#include "Tasks/Pipe.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Camera/PlayerCameraManager.h"
#include "Character/Appearance/MythicAppearanceTypes.h"
#include "Components/CapsuleComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameModes/MythicTags_Session.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/FileManager.h"
#include "Interaction/ContextActions/MythicEntityActionGrantComponent.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicNpcReplication.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Debug/MythicDebugPopulation.h"
#include "Player/MythicCharacter.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicIdentitySettings.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "Misc/CommandLine.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavigationSystem.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "UObject/UObjectHash.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "Mass/Processors/TerritoryPatrolSpawnerProcessor.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "WorldPartition/WorldPartitionStreamingSource.h"
#include "WorldPartition/WorldPartitionSubsystem.h"
#include "Debug/MythicPopulationProbeView.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"

namespace MythicPopulationProbe {
using FObject = TSharedRef<FJsonObject>;
using FArray = TArray<TSharedPtr<FJsonValue>>;
constexpr float SampleInterval = 2.f;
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
    const auto Body = MakeShared<FJsonObject>();
    const auto& Shape = State.Body;
    for (TFieldIterator<FFloatProperty> Slider(FMythicBodyShape::StaticStruct()); Slider; ++Slider) {
        Body->SetNumberField(Slider->GetName(), Slider->GetPropertyValue_InContainer(&Shape));
    }
    Out.SetObjectField(TEXT("body"), Body);
    Out.SetArrayField(TEXT("outfit"), Parts);
    Out.SetArrayField(TEXT("colors"), Colors);
}

bool MassPopulation(FJsonObject& Out, UWorld& World, const UMythicPersistentNPCRegistry& Registry,
                    const FMythicEntityId& Target) {
    UMassEntitySubsystem* Subsystem = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Subsystem) {
        return false;
    }
    FMassEntityManager& Manager = Subsystem->GetMutableEntityManager();
    FMassEntityQuery Query(Manager.AsShared());
    Query.AddTagRequirement<FMythicNPCTag>(EMassFragmentPresence::All);
    Query.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Query.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Query.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
    FMassExecutionContext Context(Manager);
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    TMap<FString, int32> Origins, Roles, Published;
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
            if (Views && Views->Find(Chunk.GetEntity(I))) {
                ++Active;
                ++Published.FindOrAdd(Origin);
            } else if (const auto* Resident = Registry.FindResident(Identity.GetEntityId())) {
                ++DormantResidents;
                CellMismatches += Resident->LastCell != Identity.Cell;
            }
            if (Target.IsValid() && Identity.GetEntityId() == Target) {
                VectorField(Out, TEXT("target_cell"), FVector(Identity.Cell.X, Identity.Cell.Y, 0));
                Out.SetNumberField(TEXT("target_scatter_step"), Identity.ScatterStep);
                Out.SetBoolField(TEXT("target_has_anchor"), Identity.bHasSpawnOverride);
                Out.SetNumberField(TEXT("target_tier"), static_cast<int32>(Significance[I].Tier));
                Out.SetStringField(TEXT("target_role"), Identity.GetRoleTag().ToString());
            }
        }
    });
    Out.SetObjectField(TEXT("mass_by_origin"), Counts(Origins));
    Out.SetObjectField(TEXT("mass_by_role"), Counts(Roles));
    Out.SetObjectField(TEXT("mass_by_tier"), Counts(SignificanceCounts));
    Out.SetObjectField(TEXT("mass_published_by_origin"), Counts(Published));
    Out.SetNumberField(TEXT("mass_published"), Active);
    Out.SetNumberField(TEXT("dormant_residents"), DormantResidents);
    Out.SetNumberField(TEXT("dormant_cell_mismatch"), CellMismatches);
    const auto Limits = FMythicAdmissionLimits::Resolve(World.GetNetMode(), FMythicMassViewers::Read(World));
    Out.SetNumberField(TEXT("promotion_budget"), Limits.Promotions);
    Out.SetNumberField(TEXT("demotion_budget"), Limits.Demotions);
    Out.SetNumberField(TEXT("cognitive_budget"), Limits.Minds);
    return Origins.FindRef(TEXT("TerritoryTraveler")) > 0;
}

struct FRoute {
    FMythicEntityId Target;
    FVector Anchor = FVector::ZeroVector;
    FString TargetRole;
    double Start = -1;
    int32 Phase = INDEX_NONE;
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

bool ExerciseCameraOcclusion(APlayerController& First, APlayerController& Second) {
    // Both cameras need to look past another player, even when a slope blocks one side.
    const APawn* Pawn = First.GetPawn();
    APawn* Partner = Second.GetPawn();
    const auto* Capsule = Pawn->FindComponentByClass<UCapsuleComponent>();
    if (!Capsule) return false;
    const FVector Origin = Pawn->GetActorLocation();
    const FVector Right = Pawn->GetActorRightVector();
    const FVector Forward = Pawn->GetActorForwardVector();
    for (const FVector& Axis : {Right, -Right, Forward, -Forward}) {
        if (!Partner->TeleportTo(Origin + Axis * Capsule->GetScaledCapsuleHalfHeight(), Axis.Rotation())) continue;
        const FVector Apart = (Partner->GetActorLocation() - Origin).GetSafeNormal2D();
        ResetViewer(First, (-Apart).Rotation());
        ResetViewer(Second, Apart.Rotation());
        return true;
    }
    return false;
}

struct FProbe final : IWorldPartitionStreamingSourceProvider {
    FString File;
    UE::Tasks::FPipe Writes{TEXT("MythicPopulationQA")};
    FString PendingCensus;
    TMap<FMassEntityHandle, FVector> LastPositions;
    int32 AddedAgents = 0;
    int32 RequestedAgents = 0;
    int32 RequiredViewers = 0;
    uint32 ProbeSeed = 0;
    bool bCatalogSampled = false;
    FString FocusInstance;
    FMythicEntityPresentationInstance JumpSubject;
    FArray JumpSamples;
    double ObserveJumpFrom = -1.;
    double ObserveJumpUntil = -1.;
    bool bCheckJump = false;
    bool bRequestedJump = false;
    double BothJoined = -1;
    double Interval = 24;
    double Warmup = 60;
    double FarDistance = 8000;
    TOptional<FVector> FixedAnchor;
    TOptional<FVector> SecondAnchor;
    FRoute Route;
    FVector DestinationFocus = FVector::ZeroVector;
    FString DestinationRegion;
    TWeakObjectPtr<UWorldPartitionSubsystem> Streaming;
    bool bVisitTravelerTerritory = false;
    bool bCheckResidentReturn = false;
    bool bExercisePush = false;
    bool bExercisedCamera = false;
    bool bClockOnly = false;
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
    struct FClockReading {
        double Captured;
        double Seconds;
    };
    TArray<FClockReading> ClockReadings;

    virtual bool GetStreamingSource(FWorldPartitionStreamingSource& Source) const override {
        if (!Streaming.IsValid()) return false;
        const FVector Focus = bCheckResidentReturn && Route.Phase == 2 ? Route.Anchor : DestinationFocus;
        Source = FWorldPartitionStreamingSource(TEXT("MythicPopulationQARegion"), Focus, FRotator::ZeroRotator,
            EStreamingSourceTargetState::Activated, false, EStreamingSourcePriority::Normal, false);
        return true;
    }

    void ReleaseDestination() {
        if (auto* Partition = Streaming.Get()) Partition->UnregisterStreamingSourceProvider(this);
        Streaming.Reset();
    }

    ~FProbe() {
        Writes.WaitUntilEmpty();
        ReleaseDestination();
    }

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
        double Longest = -1;
        for (const int32 Id : Settlements.GetActiveIds()) {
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

    const FMythicNpcFrame* ResolveSubject(UWorld& World, const UMythicPersistentNPCRegistry& Registry, const FVector& Origin) {
        const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
        const auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
        if (!Views || !Mass) return nullptr;
        const auto& Manager = Mass->GetEntityManager();
        const FMythicNpcFrame* Best = nullptr;
        FMythicEntityId BestId;
        double BestDistance = DBL_MAX;
        for (const auto& [Entity, View] : Views->GetViews()) {
            const auto& Frame = View.Frame;
            if (!Frame.IsCharacter() || !Frame.Vitality || !Manager.IsEntityActive(Entity)) continue;
            const auto* Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
            if (!Identity) continue;
            const auto& Id = Identity->GetEntityId();
            if (Route.Target.IsValid()) {
                if (Id == Route.Target) return &Frame;
                continue;
            }
            const auto* Resident = Registry.FindResident(Id);
            const auto* Record = Registry.FindIdentityRecord(Id);
            if (!Resident || !Record || Record->Provenance != EMythicEntityIdentityProvenance::SettlementPopulation) continue;
            const double Distance = FVector::DistSquared2D(Frame.Motion.Location, Origin);
            if (Distance >= BestDistance) continue;
            Best = &Frame;
            BestId = Id;
            BestDistance = Distance;
            Route.TargetRole = Resident->RoleTag.ToString();
        }
        if (Best) {
            Route.Target = BestId;
            Route.Anchor = FixedAnchor.Get(FVector(Best->Motion.Location));
        }
        return Best;
    }
    void Advance(UWorld& World, UMythicPersistentNPCRegistry& Registry, FJsonObject& Out,
                 TArrayView<APlayerController*> Players) {
        constexpr int32 Observers = 2;
        if (Players.Num() < Observers || Players[Observers - 1]->IsLocalPlayerController()) return;
        const double Now = World.GetTimeSeconds();
        if (BothJoined < 0) {
            BothJoined = Now;
        }
        if (Now - BothJoined < Warmup) {
            if (!bClockOnly && !bExercisedCamera && Now - BothJoined >= Warmup / 2) {
                bExercisedCamera = ExerciseCameraOcclusion(*Players[0], *Players[1]);
            }
            return;
        }
        const auto* Subject = ResolveSubject(World, Registry, FixedAnchor.Get(Players[0]->GetPawn()->GetActorLocation()));
        if (!Route.Target.IsValid()) return;
        auto* LivingWorld = World.GetSubsystem<UMythicLivingWorldSubsystem>();
        if (Route.Start < 0.) {
            if (!LivingWorld || !VisitTravelerTerritory(World, *LivingWorld, *Players[1], Out)) return;
            Route.Start = Now;
        }
        const int32 DesiredPhase = FMath::Min(FMath::FloorToInt((Now - Route.Start) / Interval), PhaseCount);
        if (LivingWorld && LivingWorld->GetSettlementRegistry() && LivingWorld->GetTerritoryGrid()) {
            const auto& Settlements = *LivingWorld->GetSettlementRegistry();
            const UMythicSettlementRegistry::FReadScope Read(Settlements);
            FArray Densities;
            for (const int32 Id : Settlements.GetActiveIds()) {
                if (const auto* Town = Settlements.GetSettlementData(Id)) {
                    Densities.Add(MakeShared<FJsonValueNumber>(Town->ResidentsPerHectare));
                }
            }
            if (Densities.Num() == Settlements.GetSettlementCount()) {
                Out.SetArrayField(TEXT("settlement_densities"), MoveTemp(Densities));
            }
            const auto Cell = LivingWorld->GetTerritoryGrid()->WorldToCell(Route.Anchor);
            const auto* Settlement = Settlements.GetSettlementAtCell(Cell);
            if (Settlement) {
                Out.SetStringField(TEXT("target_region"), Settlement->DisplayName.ToString());
            }
            if (DesiredPhase == (bCheckResidentReturn ? 1 : 3) && DestinationRegion.IsEmpty()) {
                PrepareDestination(World, Settlements, *LivingWorld->GetTerritoryGrid());
            }
        }
        if (!DestinationRegion.IsEmpty()) Out.SetStringField(TEXT("destination_region"), DestinationRegion);
        if (const auto* Partition = Streaming.Get()) Out.SetBoolField(TEXT("destination_loaded"), Partition->IsStreamingCompleted(this));
        if (DesiredPhase == PhaseCount) ReleaseDestination();
        Out.SetStringField(TEXT("target_id"), Route.Target.ToDebugString());
        Out.SetBoolField(TEXT("fixed_anchor"), FixedAnchor.IsSet());
        if (bCheckResidentReturn) Out.SetBoolField(TEXT("check_resident_return"), true);
        if (FixedAnchor.IsSet()) VectorField(Out, TEXT("route_observer_anchor"), FixedAnchor.GetValue());
        Out.SetStringField(TEXT("target_role"), Route.TargetRole);
        if (Subject) {
            VectorField(Out, TEXT("target_world"), Subject->Motion.Location);
            Out.SetNumberField(TEXT("target_speed"), Subject->Motion.Speed);
            Outfit(Out, Subject->Outfit);
            const auto Instance = Subject->Instance.ToDebugString();
            Out.SetStringField(TEXT("target_instance"), Instance);
            if (bCheckJump && DesiredPhase == 0) ObserveJump(Subject->Instance, Route.Start);
            if (Instance != FocusInstance) {
                FocusInstance = Instance;
                FFileHelper::SaveStringToFile(Instance, *FPaths::Combine(FPaths::GetPath(File), TEXT("public-subject.txt")),
                    FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            }
        }
        if (const auto* Resident = Registry.FindResident(Route.Target)) {
            TMap<FString, int32> Possessions;
            for (const auto& Slot : Resident->Possessions) Possessions.FindOrAdd(Slot.Definition.ToString()) += Slot.Quantity;
            Out.SetObjectField(TEXT("possessions"), Counts(Possessions));
            const auto& Snapshot = Resident->InventorySnapshot;
            Out.SetNumberField(TEXT("inventory_crc"), Snapshot.IsEmpty() ? 0 : FCrc::MemCrc32(Snapshot.GetData(), Snapshot.Num()));
        }
        const auto* Capsule = Players[0]->GetPawn()->FindComponentByClass<UCapsuleComponent>();
        const double ApproachDistance = Subject && Capsule ? Subject->ContactRadius + 2. * Capsule->GetScaledCapsuleRadius() : 0.;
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
            // An observer left at home, including the listen host, keeps the resident in simulation.
            const bool bLeaveSettlement = bCheckResidentReturn && DesiredPhase == 2;
            const int32 MovingViewers = bLeaveSettlement ? Players.Num() : Observers;
            for (int32 Index = 0; Index < MovingViewers; ++Index) {
                const bool bNear = Index == 0 ? (DesiredPhase == 0 || DesiredPhase == 3) : DesiredPhase == 1;
                FVector CurrentEye;
                FRotator CurrentView;
                Players[Index]->GetPlayerViewPoint(CurrentEye, CurrentView);
                const double Heading = FixedAnchor.IsSet() ? 0. : CurrentView.Yaw;
                const FVector Facing = FRotator(0, Heading + (Index == 0 ? -12.f : 12.f), 0).Vector();
                FVector Focus = Route.Anchor;
                FVector CameraOffset = -Facing * (bNear ? 650. : FarDistance);
                if (bLeaveSettlement) {
                    const double Spacing = Capsule ? Capsule->GetScaledCapsuleRadius() * 3. : 150.;
                    CameraOffset = DestinationFocus - Focus + FVector::RightVector * (Index * Spacing);
                } else if (DesiredPhase == 4) {
                    CameraOffset = -Facing * 650.;
                    if (Index == 1 && !DestinationRegion.IsEmpty()) Focus = DestinationFocus;
                    if (bCheckResidentReturn && Index == 0 && Subject && ApproachDistance > 0.) {
                        Focus = Subject->Motion.Location;
                        CameraOffset = -Facing * ApproachDistance;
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
        if (bCheckResidentReturn && DesiredPhase == 4 && Subject && ApproachDistance > 0. && DesiredPhase == Route.Phase) {
            auto* Viewer = Players[0];
            const FVector Offset = Viewer->GetPawn()->GetActorLocation() - Subject->Motion.Location;
            if (Offset.Size2D() > 2. * ApproachDistance) {
                FObject Approach = MakeShared<FJsonObject>();
                Approach->SetBoolField(TEXT("teleported"),
                    MoveViewer(*Viewer, Subject->Motion.Location, Offset.GetSafeNormal2D() * ApproachDistance, *Approach));
                Out.SetObjectField(TEXT("interaction_approach"), Approach);
            }
        }
        Route.Phase = DesiredPhase;
        Out.SetNumberField(TEXT("phase"), DesiredPhase);
    }

    void WriteSample(TSharedPtr<FJsonObject> Sample = nullptr, FEncodeView Encode = {}) {
        // Serialize immutable snapshots in order without stalling the animation we measure.
        Writes.Launch(UE_SOURCE_LOCATION, [this, Sample = MoveTemp(Sample), Encode = MoveTemp(Encode)]() mutable {
            if (Sample) {
                if (Encode) Encode(*Sample);
                FString Line;
                const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
                FJsonSerializer::Serialize(Sample.ToSharedRef(), Writer);
                PendingCensus += Line;
                PendingCensus += LINE_TERMINATOR;
            }
            if (PendingCensus.IsEmpty()) return;
            if (FFileHelper::SaveStringToFile(PendingCensus, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
                    &IFileManager::Get(), FILEWRITE_Append | FILEWRITE_AllowRead)) {
                PendingCensus.Reset();
            } else {
                UE_LOG(LogTemp, Warning, TEXT("Population QA will retry writing %s"), *File);
            }
        });
    }

    bool PlaceObservers(const FMythicMassViewers& Viewers) {
        TArray<APlayerController*, TInlineAllocator<4>> Players;
        double Diameter = 0.;
        for (const auto& Viewer : Viewers.All()) {
            if (!Viewer.bTracksBody) continue;
            auto* PC = Viewer.Controller.Get();
            const auto* Player = Cast<AMythicCharacter>(Viewer.Pawn.Get());
            if (!Player || !PC || Viewer.bLoading) return false;
            Players.Add(PC);
            Diameter = FMath::Max(Diameter, 2. * Player->GetCapsuleComponent()->GetScaledCapsuleRadius());
        }
        if (!FixedAnchor.IsSet()) return true;
        for (int32 Index = 0; Index < Players.Num(); ++Index) {
            const double Angle = UE_TWO_PI * Index / Players.Num();
            const FVector Offset = FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.) * (Players.Num() * Diameter);
            const FVector& Center = SecondAnchor && (Index & 1) ? SecondAnchor.GetValue() : FixedAnchor.GetValue();
            FJsonObject Evidence;
            if (!MoveViewer(*Players[Index], Center, Offset, Evidence)) return false;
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
        const int32 Needed = RequestedAgents - Counts.Obstacles;
        if (Needed > 0) {
            TArray<FMythicNpcSpawn> Batch;
            const int32 Count = FMath::Min(Policy.Spawner.MaxSpawnsPerTick, Needed);
            Batch.Reserve(Count);
            for (int32 i = 0; i < Count; ++i) {
                const auto& Viewer = Viewers.All()[ProbeSeed % Viewers.All().Num()];
                ++ProbeSeed;
                if (!Viewer.bTracksBody || Viewer.bLoading) continue;
                const FVector Point = Viewer.Location + MythicPlacement::ScatterOffset(ProbeSeed, Policy.MaxDistance);
                FNavLocation Floor;
                if (!Nav->ProjectPointToNavigation(Point, Floor, Placement.NavProjectionExtent)) continue;
                FMythicNpcSpawnRequest Request;
                Request.Cell = Grid->WorldToCell(Floor.Location);
                Request.Location = Floor.Location;
                Request.Seed = ProbeSeed;
                MythicNpcSpawner::FSpawnPlan Options;
                FMythicNpcSpawn NpcRow;
                if (MythicNpcSpawner::Resolve(*Living, Request, Options)
                    && MythicNpcSpawner::PrepareSpawn(*Living, Request, Options, NpcRow)) Batch.Add(MoveTemp(NpcRow));
            }
            AddedAgents += MythicNpcSpawner::CreateNpcs(Manager, Batch).Num();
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
            if (SecondAnchor) VectorField(*Out, TEXT("second_anchor"), SecondAnchor.GetValue());
            double Furthest = 0.;
            for (const auto& Viewer : Viewers.All()) {
                if (!Viewer.bTracksBody) continue;
                double Nearest = FVector::Dist2D(Viewer.Location, FixedAnchor.GetValue());
                if (SecondAnchor) Nearest = FMath::Min(Nearest, FVector::Dist2D(Viewer.Location, SecondAnchor.GetValue()));
                Furthest = FMath::Max(Furthest, Nearest);
            }
            Out->SetNumberField(TEXT("max_viewer_distance_m"), Furthest / 100.);
        }
        Out->SetNumberField(TEXT("moving"), Counts.Moving);
        Out->SetNumberField(TEXT("distance_m"), Counts.DistanceMeters);
        Out->SetNumberField(TEXT("npc_pawns"), Counts.NpcPawns);
        Out->SetNumberField(TEXT("obstacles"), Counts.Obstacles);
        Out->SetNumberField(TEXT("pending"), Counts.Pending);
        Out->SetNumberField(TEXT("queued"), Counts.Queued);
        Out->SetNumberField(TEXT("resting"), Counts.Resting);
        WriteSample(Out);
    }

    void ObserveJump(const FMythicEntityPresentationInstance& Instance, double Now) {
        if (ObserveJumpFrom >= 0.) return;
        JumpSubject = Instance;
        ObserveJumpFrom = Now;
        ObserveJumpUntil = Now + Interval;
    }

    void SampleJump(UWorld& World, double Now, bool bAuthority) {
        const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
        if (!Views) return;
        const auto Entity = Views->Resolve(JumpSubject);
        auto Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("time"), Now);
        Row->SetStringField(TEXT("instance"), JumpSubject.ToDebugString());
        if (const auto* Driver = World.GetNetDriver(); bAuthority && Driver) {
            FArray Connections;
            for (const UNetConnection* Connection : Driver->ClientConnections) {
                auto Sample = MakeShared<FJsonObject>();
                Sample->SetNumberField(TEXT("bytes"), Connection->OutTotalBytes);
                Sample->SetNumberField(TEXT("bytes_per_second"), Connection->CurrentNetSpeed);
                Sample->SetNumberField(TEXT("queued_bits"), Connection->QueuedBits);
                Sample->SetNumberField(TEXT("lost"), Connection->OutTotalPacketsLost);
                Append(Connections, Sample);
            }
            Row->SetArrayField(TEXT("connections"), MoveTemp(Connections));
        }
        if (const auto* View = Views->Find(Entity)) {
            const auto& Frame = View->Frame;
            Row->SetNumberField(TEXT("z"), Frame.Motion.Location.Z);
            const double PoseTime = UMythicClockSubsystem::Now(World);
            Row->SetNumberField(TEXT("pose_time"), PoseTime);
            Row->SetNumberField(TEXT("sample_z"), View->Sample(PoseTime).GetLocation().Z);
            if (const auto& Flight = Frame.Motion.Flight) {
                Row->SetNumberField(TEXT("path_takeoff"), Flight->Takeoff);
                Row->SetNumberField(TEXT("path_duration"), Flight->Duration);
                Row->SetNumberField(TEXT("path_start_z"), Flight->Start.Z);
                Row->SetNumberField(TEXT("path_end_z"), Flight->End.Z);
                Row->SetNumberField(TEXT("path_lift"), Flight->Lift);
            }
            for (const auto& Event : Frame.Events.Events) {
                if (Event.Kind == EMythicMassRowEventKind::Landing) Row->SetNumberField(TEXT("landed"), Event.ServerTime);
            }
            if (bAuthority) {
                auto& Manager = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
                if (auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity)) {
                    if (!bRequestedJump && Now >= ObserveJumpFrom + Interval * .5) {
                        bRequestedJump = Agent->RequestJump(false);
                        Row->SetBoolField(TEXT("requested"), bRequestedJump);
                    }
                    Row->SetBoolField(TEXT("airborne"), Agent->IsAirborne());
                }
            } else {
                Row->SetNumberField(TEXT("motion_sequence"), Frame.MotionSequence);
                SampleJumpTracks(*Row, World, JumpSubject, Frame.Rig);
            }
        }
        Append(JumpSamples, Row);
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
            if (bCensus) WriteSample();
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
        if (bCheckJump && ObserveJumpFrom >= 0. && SampleServerTime <= ObserveJumpUntil) {
            SampleJump(*World, SampleServerTime, bServer);
        }
        if (!bCensus) return true;
        FObject Out = MakeShared<FJsonObject>();
        FEncodeView Encode;
        if (!JumpSamples.IsEmpty()) {
            Out->SetArrayField(TEXT("jump_samples"), MoveTemp(JumpSamples));
            JumpSamples.Reset();
        }
        if (!bClockOnly) Out->SetNumberField(TEXT("npc_pawns"), FMythicPopulationSample::CountNpcPawns(*World));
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
            Advance(*World, *Registry, *Out, MakeArrayView(Players));
            if (!bClockOnly) {
                bSawTraveler |= MassPopulation(*Out, *World, *Registry, Route.Target);
            }
        }
        FArray Cameras;
        for (const auto* PC : Players) {
            FObject Row = MakeShared<FJsonObject>();
            Row->SetNumberField(TEXT("player"), PC->PlayerState->GetPlayerId());
            Row->SetBoolField(TEXT("local"), PC->IsLocalPlayerController());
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
            if (!bServer && Players.Num() == 1) {
                FFileHelper::LoadFileToString(FocusInstance, *FPaths::Combine(FPaths::GetPath(File), TEXT("public-subject.txt")));
                Encode = SampleNpcView(*Out, *World, FocusInstance, bCatalogSampled);
                if (const auto* State = Players[0]->GetPlayerState<AMythicPlayerState>()) {
                    const auto* Grants = State->GetEntityActionGrantComponent();
                    const auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
                    FArray Offers;
                    if (Views && Grants && !FocusInstance.IsEmpty()) {
                        for (const auto& Instance : Views->GetInstances()) {
                            if (Instance.ToDebugString() != FocusInstance) continue;
                            if (bCheckJump) ObserveJump(Instance, SampleServerTime);
                            for (const auto& Grant : Grants->GetActionGrantsForSubject(Instance)) {
                                if (Grant.State == EMythicContextActionGrantState::Available) {
                                    Offers.Add(MakeShared<FJsonValueString>(Grant.ActionTag.ToString()));
                                }
                            }
                            break;
                        }
                    }
                    Out->SetStringField(TEXT("target_instance"), FocusInstance);
                    Out->SetArrayField(TEXT("offers"), Offers);
                }
            }
            if (bServer) {
                FArray Spawners;
                if (const auto *DesignerSpawners = LivingWorld ? LivingWorld->GetDesignerSpawnerRegistry() : nullptr) {
                    for (const auto &Point : DesignerSpawners->GetPoints()) {
                        const auto *State = DesignerSpawners->Find(Point.Key);
                        FObject Row = MakeShared<FJsonObject>();
                        Row->SetStringField(TEXT("point"), Point.Key.ToDebugString());
                        Row->SetNumberField(TEXT("live"), State ? State->Alive.Num() : 0);
                        Row->SetNumberField(TEXT("spawned"), State ? State->SpawnsEver : 0);
                        Append(Spawners, Row);
                    }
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
        WriteSample(Out, MoveTemp(Encode));
        return true;
    }
};

// A packaged server opens its first map before EndOfEngineInit. Bind before the settlements register in BeginPlay.
static FDelayedAutoRegisterHelper RegisterProbe(EDelayedRegisterRunPhase::ObjectSystemReady, [] {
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
    Probe->bCheckJump = FParse::Param(FCommandLine::Get(), TEXT("MythicPopulationQAJump"));
    Probe->bCheckResidentReturn = FParse::Param(FCommandLine::Get(), TEXT("MythicPopulationQAResidentReturn"));
    Probe->bExercisePush = FParse::Param(FCommandLine::Get(), TEXT("MythicPopulationQAPush"));
    Probe->bClockOnly = FParse::Param(FCommandLine::Get(), TEXT("MythicPopulationQAClockOnly"));
    FParse::Value(FCommandLine::Get(), TEXT("MythicPopulationQAFar="), Probe->FarDistance);
    float Density;
    if (FParse::Value(FCommandLine::Get(), TEXT("MythicPopulationQAResidentsPerHectare="), Density)) {
        if (!FMath::IsFinite(Density) || Density < 0.f) {
            UE_LOG(LogTemp, Error, TEXT("Population QA needs a finite, nonnegative number of residents per hectare"));
            return;
        }
        // Exercise the map's normal registration and admission path without editing its saved settlements.
        FWorldDelegates::OnWorldInitializedActors.AddLambda([Density](const FActorsInitializedParams& Params) {
            if (!Params.World->IsGameWorld() || Params.World->GetNetMode() == NM_Client) return;
            for (TActorIterator<AMythicSettlement> Town(Params.World); Town; ++Town) Town->ResidentsPerHectare = Density;
        });
    }
    const auto ParseAnchor = [](const TCHAR* Key, TOptional<FVector>& Result) {
        FString AnchorText;
        if (!FParse::Value(FCommandLine::Get(), Key, AnchorText, false)) return true;
        TArray<FString> Coordinates;
        AnchorText.ParseIntoArray(Coordinates, TEXT(","), false);
        FVector Anchor;
        if (Coordinates.Num() != 3 || !LexTryParseString(Anchor.X, *Coordinates[0]) || !LexTryParseString(Anchor.Y, *Coordinates[1])
                || !LexTryParseString(Anchor.Z, *Coordinates[2]) || Anchor.ContainsNaN()) {
            UE_LOG(LogTemp, Error, TEXT("Population QA expects three finite world coordinates for %s"), Key);
            return false;
        }
        Result = Anchor;
        return true;
    };
    if (!ParseAnchor(TEXT("MythicPopulationQAAnchor="), Probe->FixedAnchor)
        || !ParseAnchor(TEXT("MythicPopulationQASecondAnchor="), Probe->SecondAnchor)) return;
    Probe->Interval = FMath::Clamp(Probe->Interval, 10., 120.);
    Probe->Warmup = FMath::Clamp(Probe->Warmup, 15., 300.);
    Probe->FarDistance = FMath::Clamp(Probe->FarDistance, 2000., 30000.);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Probe](float Delta) {
        return Probe->Sample(Delta);
    }), 0.0f);
});
}
#endif
