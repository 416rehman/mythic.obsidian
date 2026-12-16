#include "Tests/Combat/MythicHordeProbe.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "AbilitySystemComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameFramework/PlayerController.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Mass/MythicMassWildlife.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntitySubsystem.h"
#include "MassCommonFragments.h"
#include "MassMovementFragments.h"
#include "Mythic.h"
#include "Player/MythicCharacter.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpse.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

#if !UE_SERVER
#include "Blueprint/WidgetTree.h"
#include "Engine/GameEngine.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "PrimaryGameLayout.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "Rendering/SlateRenderer.h"
#include "RenderingThread.h"
#include "Slate/SceneViewport.h"
#include "Slate/SlateViewportProvider.h"
#include "UI/Inventory/MythicCorpseLootWidget.h"

struct FMythicHordeProbe::FRecording {
    struct FFrame {
        FRHIGPUTextureReadback Pixels{TEXT("MythicHordeQA")};
        double At = 0.;
    };

    // Leave room for two frames in flight while the GPU fills the next one.
    FFrame Frames[3];
    int32 Head = 0;
    int32 Pending = 0;
    int32 Skipped = 0;
    FIntPoint Size;
    const SWindow* Target = nullptr;
    TUniquePtr<FArchive> Output;
    FDelegateHandle Callback;

    void Drain(FRHICommandListImmediate& Commands, bool bFinishing) {
        while (Pending) {
            auto& Frame = Frames[Head];
            if (!Frame.Pixels.IsReady()) {
                if (!bFinishing) break;
                Frame.Pixels.Wait(Commands, Frame.Pixels.GetLastCopyGPUMask());
            }
            int32 Pitch = 0;
            auto* Colors = static_cast<FColor*>(Frame.Pixels.Lock(Pitch));
            if (Colors) {
                *Output << Frame.At;
                const int32 Rows = Pitch == Size.X ? 1 : Size.Y;
                const int32 Bytes = Size.X * Size.Y * sizeof(FColor) / Rows;
                for (int32 Y = 0; Y < Rows; ++Y) Output->Serialize(Colors + Y * Pitch, Bytes);
                Frame.Pixels.Unlock();
            } else ++Skipped;
            Head = (Head + 1) % UE_ARRAY_COUNT(Frames);
            --Pending;
        }
    }

    void Capture(SWindow& Window, ISlateViewportProvider& Viewport) {
        if (&Window != Target) return;
        const double At = FPlatformTime::Seconds();
        FRHITexture* Texture = Viewport.GetBackBufferResource();
        if (!Texture || Texture->GetSizeXY() != Size || Texture->GetFormat() != PF_B8G8R8A8) {
            if (!Skipped) UE_LOG(Myth, Error, TEXT("MythicHordeQA requires a fixed-size BGRA8 viewport"));
            ++Skipped;
            return;
        }
        auto& Commands = FRHICommandListImmediate::Get();
        Drain(Commands, false);
        if (Pending == UE_ARRAY_COUNT(Frames)) {
            ++Skipped;
            return;
        }
        auto& Frame = Frames[(Head + Pending) % UE_ARRAY_COUNT(Frames)];
        ++Pending;
        Frame.At = At;
        Commands.Transition(FRHITransitionInfo(Texture, ERHIAccess::Unknown, ERHIAccess::CopySrc));
        Frame.Pixels.EnqueueCopy(Commands, Texture);
        Commands.Transition(FRHITransitionInfo(Texture, ERHIAccess::CopySrc, ERHIAccess::Present));
    }
};

void FMythicHordeProbe::Record(const FString& StopFile) {
    if (Recording || !PeakEngaged) return;
    auto* Engine = Cast<UGameEngine>(GEngine);
    if (!Engine || !Engine->SceneViewport || !Engine->GameViewportWindow.IsValid()) return;
    Recording = MakeShared<FRecording>();
    Recording->Output.Reset(IFileManager::Get().CreateFileWriter(*(StopFile + TEXT(".bgra")), FILEWRITE_NoReplaceExisting));
    if (!Recording->Output) {
        UE_LOG(Myth, Error, TEXT("MythicHordeQA unable to create a new recording"));
        return;
    }
    const FIntPoint Size = Engine->SceneViewport->GetSizeXY();
    Recording->Size = Size;
    Recording->Target = Engine->GameViewportWindow.Pin().Get();
    Recording->Callback = FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddSP(
        Recording.ToSharedRef(), &FRecording::Capture);
    UE_LOG(Myth, Display, TEXT("MythicHordeQA recording width=%d height=%d"), Size.X, Size.Y);
}

void FMythicHordeProbe::StopRecording() {
    if (!Recording || !Recording->Output) return;
    FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().Remove(Recording->Callback);
    ENQUEUE_RENDER_COMMAND(FinishHordeRecording)([Session = Recording](FRHICommandListImmediate& Commands) {
        Session->Drain(Commands, true);
    });
    FlushRenderingCommands();
    UE_LOG(Myth, Display, TEXT("MythicHordeQA recording skipped=%d"), Recording->Skipped);
    if (!Recording->Output->Close()) UE_LOG(Myth, Error, TEXT("MythicHordeQA incomplete recording"));
    Recording.Reset();
}
#endif

bool FMythicHordeProbe::Place(UWorld& World, UMythicLivingWorldSubsystem& Living,
                             TConstArrayView<APlayerController*> Players, TArray<FVector>& Sites) {
    const auto* Profile = Living.FindKind(Kind);
    if (!Profile) return false;
    FMythicPlacementParams Shape;
    Profile->Body.SetDimensions(Shape);
    const auto& Rules = UMythicIdentitySettings::Get();
    const double Spacing = Shape.CapsuleRadius * 2. + Rules.GroundClearance;
    const double Height = Shape.CapsuleHalfHeight + Rules.GroundClearance;
    const float Leash = MythicEncounter::GetTuning().Utility.PursuitLeash;
    const auto Project = [&](const FMythicPlacementParams& Capsule, const FVector& Probe, FVector& Point) {
        auto Params = MythicPlacement::MakeFixedAnchorParams(Capsule, Probe);
        Params.bRequireConcealment = Params.bRespectSpawnProtection = false;
        Params.NavExtent.Z = Rules.NavProjectionExtent.Z;
        FTransform Pose;
        if (!MythicPlacement::FindValidSpawn(&World, Params, Pose)) return false;
        Point = Pose.GetLocation();
        return true;
    };
    FRandomStream Random(Seed);
    TArray<FVector> Centers;
    const double Separation = Leash * 2.;
    for (auto* Controller : Players) {
        auto* Player = CastChecked<AMythicCharacter>(Controller->GetPawn());
        const auto& State = *Controller->GetPlayerState<AMythicPlayerState>();
        auto& Group = Groups.AddDefaulted_GetRef();
        Group.Player = Player;
        Group.Target = State.GetPersistentEntityId();
        Group.PlayerId = State.GetPlayerId();
        const int32 Base = Sites.Num();
        const int32 Goal = Base + PerPlayer;
        const auto* Capsule = Player->GetCapsuleComponent();
        FMythicPlacementParams PlayerShape;
        Capsule->GetScaledCapsuleSize(PlayerShape.CapsuleRadius, PlayerShape.CapsuleHalfHeight);
        const double Inner = PlayerShape.CapsuleRadius + Spacing;
        const FVector Origin = Player->GetActorLocation();
        // A player start behind cover may have too little visible ground. Test nearby footing before spawning anyone.
        for (int32 Attempt = 0; Attempt <= Rules.SpawnRetryBudget; ++Attempt) {
            Sites.SetNum(Base, EAllowShrinking::No);
            FVector Center = Origin;
            const bool bSeparateCenter = bSeparate && !Centers.IsEmpty();
            const bool bMove = Attempt || bSeparateCenter;
            if (bMove) {
                FVector Probe;
                if (bSeparateCenter) {
                    const double Angle = UE_DOUBLE_TWO_PI * (Centers.Num() + Random.GetFraction()) / Players.Num();
                    Probe = Centers[0] + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.) * (Separation + Leash * Random.GetFraction());
                } else {
                    Probe = Origin + MythicPlacement::ScatterOffset(Random.GetUnsignedInt(), Leash);
                }
                if (!Project(PlayerShape, Probe, Center) || Sites.ContainsByPredicate([&](const FVector& Other) {
                    return FVector::DistSquaredXY(Other, Center) < FMath::Square(Inner);
                })) continue;
            }
            int32 Blocked = 0, NoSight = 0, Overlap = 0;
            if (bSeparate && Centers.ContainsByPredicate([&](const FVector& Other) {
                return FVector::DistSquaredXY(Other, Center) < FMath::Square(Separation);
            })) continue;
            for (double Radius = Inner; Sites.Num() < Goal && Radius < Leash; Radius += Spacing) {
                const int32 Count = FMath::FloorToInt(UE_DOUBLE_PI / FMath::Asin(Spacing / (2. * Radius)));
                const double Phase = Random.GetFraction() * UE_DOUBLE_TWO_PI;
                for (int32 i = 0; i < Count && Sites.Num() < Goal; ++i) {
                    const double Angle = Phase + i * UE_DOUBLE_TWO_PI / Count;
                    const FVector Probe = Center + Radius * FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.);
                    FVector Point;
                    if (!Project(Shape, Probe, Point)) {
                        ++Blocked;
                        continue;
                    }
                    const FVector Ground = Point - FVector::UpVector * Height;
                    // Placement lifts the capsule off the ground. A smaller individual can start below that sightline.
                    const FVector Low = Ground + FVector::UpVector * Shape.CapsuleRadius;
                    const FVector High = Ground + FVector::UpVector * (2. * Shape.CapsuleHalfHeight - Shape.CapsuleRadius);
                    if (!FMythicCombatQueryResolver::HasLineOfSight(World, Low, Center, nullptr, Player)
                        || !FMythicCombatQueryResolver::HasLineOfSight(World, High, Center, nullptr, Player)) {
                        ++NoSight;
                        continue;
                    }
                    if (!Sites.ContainsByPredicate([&](const FVector& Other) {
                        return FVector::DistSquaredXY(Other, Ground) < FMath::Square(2.f * Shape.CapsuleRadius);
                    })) Sites.Add(Ground);
                    else ++Overlap;
                }
            }
            UE_LOG(Myth, Display, TEXT("MythicHordeQA player=%d attempt=%d sites=%d blocked=%d no_sight=%d overlap=%d"),
                Group.PlayerId, Attempt, Sites.Num() - Base, Blocked, NoSight, Overlap);
            if (Sites.Num() != Goal) continue;
            if (bMove && !Player->TeleportTo(Center, Player->GetActorRotation())) return false;
            const FVector Actual = Player->GetActorLocation();
            double Nearest = TNumericLimits<double>::Max();
            for (const auto& Other : Centers) Nearest = FMath::Min(Nearest, FVector::DistXY(Actual, Other));
            if (bSeparate && Nearest < Separation) return false;
            UE_LOG(Myth, Display, TEXT("MythicHordeQA center player=%d nearest=%d required=%d"),
                Group.PlayerId, Centers.IsEmpty() ? 0 : FMath::RoundToInt32(Nearest), bSeparate ? FMath::RoundToInt32(Separation) : 0);
            Centers.Add(Actual);
            break;
        }
        if (Sites.Num() != Goal) return false;
    }
    return true;
}

bool FMythicHordeProbe::Spawn(UWorld& World, TConstArrayView<APlayerController*> Players) {
    auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Living || !Mass || !Living->GetTerritoryGrid()) return false;
    Game = &World;
    TArray<FVector> Sites;
    Sites.Reserve(Players.Num() * PerPlayer);
    if (!Place(World, *Living, Players, Sites)) return false;
    if (bCounter && !Equip(*Players[0])) {
        UE_LOG(Myth, Error, TEXT("MythicHordeQA could not equip a weapon"));
        return false;
    }
    TArray<FMythicCreaturePedData> Peds;
    Peds.Reserve(Sites.Num());
    FRandomStream Random(Seed);
    for (const auto& Site : Sites) {
        FMythicPedSpawnRequest Request;
        Request.Location = Site;
        Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Site);
        Request.Seed = Random.GetUnsignedInt() & MAX_int32;
        Request.Species = Kind;
        if (!MythicPedFactory::PrepareSpawn(*Living, Request, Peds.AddDefaulted_GetRef())) {
            UE_LOG(Myth, Error, TEXT("MythicHordeQA could not prepare site %d at %s"), Peds.Num(), *Site.ToString());
            return false;
        }
    }
    auto& Manager = Mass->GetMutableEntityManager();
    const auto Entities = MythicPedFactory::CreateCreatureEntities(Manager, Peds, EMythicPedProjection::Debug);
    if (Entities.Num() != Sites.Num()) {
        UE_LOG(Myth, Error, TEXT("MythicHordeQA created %d agents for %d sites"), Entities.Num(), Sites.Num());
        return false;
    }
    TArray<MythicPedFactory::FAgentSite> Batch;
    Batch.Reserve(Entities.Num());
    for (int32 i = 0; i < Entities.Num(); ++i) {
        Groups[i / PerPlayer].Attackers.Add(Entities[i]);
        Batch.Add({Entities[i], Sites[i]});
    }
    MythicPedFactory::ActivateAgents(Manager, *Living, Batch);
    UE_LOG(Myth, Display, TEXT("MythicHordeQA spawned=%d players=%d seed=%d kind=%s warmup_refills=%d"),
        Batch.Num(), Groups.Num(), Seed, *Kind.ToString(), WarmupHeals);
    Sample(false);
    return true;
}

namespace {
bool SustainParticipant(UMythicLifeComponent& Life, int32& Heals, float Threshold = 0.5f) {
    if (Life.IsDead() || Life.IsDowned()) return false;
    if (Life.GetHealthNormalized() < Threshold) {
        Life.ServerSetHealthFraction(1.f);
        ++Heals;
    }
    return true;
}
}

void FMythicHordeProbe::WarmUp(const AMythicCharacter& Player) {
    if (auto* Life = UMythicLifeComponent::FindHealthComponent(&Player)) SustainParticipant(*Life, WarmupHeals);
}

bool FMythicHordeProbe::FGroup::KeepAlive() {
    auto* Life = Player.IsValid() ? UMythicLifeComponent::FindHealthComponent(Player.Get()) : nullptr;
    return Life && SustainParticipant(*Life, Heals);
}

void FMythicHordeProbe::RefillInjured() {
    // A hit lease may expire before the next benchmark sample.
    if (Injured.IsEmpty()) return;
    const auto* Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(Game.Get());
    for (const auto Entity : Injured) {
        auto* Body = Living ? Living->FindHusk(Entity) : nullptr;
        if (!Body) continue;
        for (auto& Group : Groups) {
            if (!Group.Attackers.Contains(Entity)) continue;
            SustainParticipant(Body->Health(), Group.AttackerHeals, 1.f);
            break;
        }
    }
    Injured.Reset();
}

bool FMythicHordeProbe::Sample(bool bMeasuring) {
    if (!Game.IsValid()) return false;
    auto& World = *Game.Get();
    auto& Living = *World.GetSubsystem<UMythicLivingWorldSubsystem>();
    auto& Manager = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto& Slots = World.GetSubsystem<UMythicCognitiveBrainSubsystem>()->GetEngagements();
    const auto& Pool = UMythicPopulationSettings::Get().EmbodimentPool;
    const double Now = UMythicClockSubsystem::Now(World);
    const auto* Cadence = GetDefault<UMythicClockSettings>()->HuskCadence();
    if (!Cadence) return false;
    const bool bOrder = Now >= OrderAt;
    if (bOrder) OrderAt = Now + MythicEncounter::GetTuning().Utility.OrderMemorySeconds / 2.;
    bool bReady = true;
    for (auto& Group : Groups) {
        auto* Pawn = Group.Player.Get();
        const bool bAlive = Group.KeepAlive();
        int32 Engaged = 0, Moving = 0, Leases = 0, FullBodies = 0, Held = 0, Striking = 0;
        int32 Close = 0, Waiting = 0, Missing = 0, Dead = 0;
        int32 Demand = 0, Served = 0, Overdue = 0;
        for (const auto Entity : Group.Attackers) {
            if (!Manager.IsEntityActive(Entity)) {
                ++Missing;
                continue;
            }
            if (Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) {
                ++Dead;
                continue;
            }
            auto* Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Entity);
            const auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
            if (Living.FindEmbodiedActor(Entity)) ++FullBodies;
            if (!Fight || !Agent) continue;
            if (bOrder) Fight->Remember(Group.Target, Now, true);
            if (Agent->bEngaged && Fight->Opponent == Group.Target) ++Engaged;
            if (!Manager.GetFragmentDataChecked<FMassVelocityFragment>(Entity).Value.IsNearlyZero()) ++Moving;
            const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
            const bool bReserved = Slots.Holds(Identity.GetEntityId(), Group.Target);
            if (bReserved) ++Held;
            const auto& Location = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation();
            if (Pawn && FVector::DistSquaredXY(Location, Pawn->GetActorLocation()) <= FMath::Square(Fight->Reach)) ++Close;
            const auto* Body = Living.FindHusk(Entity);
            // A lease can linger after an attack. Only a current reservation is waiting for a turn.
            const bool bRequested = bReserved && Living.HasHuskDemand(Entity);
            if (bRequested) ++Demand;
            if (bRequested && !Body) {
                const double Deadline = Group.PendingUntil.FindOrAdd(Entity, Now + Cadence->IntervalSeconds);
                if (Now >= Deadline) ++Overdue;
            } else {
                Group.PendingUntil.Remove(Entity);
            }
            if (Body) {
                if (bRequested) ++Served;
                ++Leases;
                if (Body->HasStrikeSlot(Pawn)) ++Striking;
            } else if (bReserved) {
                ++Waiting;
            }
        }
        const auto* Presentation = Pawn ? Pawn->FindComponentByClass<UMythicEntityPresentationComponent>() : nullptr;
        const auto& Limits = UMythicDecisionSettings::Get().SlotsFor(Presentation
            ? Presentation->GetPublicIdentitySnapshot().PublicIdentityDefinitionId : FPrimaryAssetId(), true);
        const int32 Cap = Limits.Melee + Limits.Flank + Limits.Ranged;
        const auto Counts = Slots.Occupied(Group.Target);
        const bool bWithin = Counts.Melee <= Limits.Melee && Counts.Flank <= Limits.Flank && Counts.Ranged <= Limits.Ranged;
        bReady &= Engaged == PerPlayer && bAlive && FullBodies == 0;
        UE_LOG(Myth, Display, TEXT("MythicHordeQA sample=%d player=%d alive=%d engaged=%d moving=%d pawns=%d ")
            TEXT("leases=%d budget=%d held=%d cap=%d strikes=%d pool=%d limit=%d restores=%d ")
            TEXT("roles=%d waiting=%d close=%d demand=%d served=%d overdue=%d restored_npcs=%d missing=%d dead=%d"),
            bMeasuring, Group.PlayerId, bAlive, Engaged, Moving, FullBodies, Leases, Pool.HusksPerPlayer, Held, Cap,
            Striking, Living.NumHusks(), Pool.HuskLimit(World.GetNetMode()), Group.Heals, bWithin, Waiting, Close, Demand,
            Served, Overdue, Group.AttackerHeals, Missing, Dead);
    }
    return bReady;
}

void FMythicHordeProbe::Observe(UWorld& World) {
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto* Wildlife = World.GetSubsystem<UMythicMassWildlifeSubsystem>();
    const auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Views || !Wildlife || !Mass) return;
    const auto& Manager = Mass->GetEntityManager();
    Poses = Views->AppliedPoseCount;
    int32 Engaged = 0, Moving = 0, Drawn = 0, Slots = 0;
    for (const auto& Pair : Views->GetViews()) {
        const auto& Frame = Pair.Value.Frame;
        if (Frame.Motion.bEngaged) {
            ++Engaged;
            if (Frame.Motion.Speed) ++Moving;
            if (Frame.Motion.bHasSlot) ++Slots;
        }
        const auto& Events = Frame.Events;
        if (Events.HasKind(EMythicMassRowEventKind::Swing)) Swings.Add(Frame.Instance);
        if (Swings.Contains(Frame.Instance)
            && (Events.HasKind(EMythicMassRowEventKind::Flinch) || Events.HasKind(EMythicMassRowEventKind::Stagger))) {
            Reactions.Add(Frame.Instance);
        }
        if (Reactions.Contains(Frame.Instance) && Events.HasKind(EMythicMassRowEventKind::Death)) Deaths.Add(Frame.Instance);

        const auto* Visible = Wildlife->Visible.Find(Frame.Instance);
        if (!Visible || !Manager.IsEntityActive(*Visible)) continue;
        const auto* Visual = Manager.GetFragmentDataPtr<FMythicMassAnimalVisual>(*Visible);
        if (!Visual || !Visual->bNativeVisible || Visual->Agent != Pair.Key) continue;
        if (Frame.Motion.bEngaged) ++Drawn;
        if (!Visual->bWasRowEventBaseOverride) continue;
        for (const auto& Event : Events.Events) {
            if (Event.Sequence != Visual->ActiveBaseEventSequence) continue;
            if (Event.Kind == EMythicMassRowEventKind::Swing) PlayedSwings.Add(Frame.Instance);
            if (PlayedSwings.Contains(Frame.Instance)
                && (Event.Kind == EMythicMassRowEventKind::Flinch || Event.Kind == EMythicMassRowEventKind::Stagger)) {
                PlayedHits.Add(Frame.Instance);
            }
        }
    }
    PeakEngaged = FMath::Max(PeakEngaged, Engaged);
    PeakMoving = FMath::Max(PeakMoving, Moving);
    PeakSlots = FMath::Max(PeakSlots, Slots);
    PeakInstances = FMath::Max(PeakInstances, Drawn);
#if !UE_SERVER
    if (!bCounter || Deaths.IsEmpty() || LootButtons || !World.IsNetMode(NM_Client)) return;
    auto* Player = World.GetFirstPlayerController();
    APawn* Pawn = Player ? Player->GetPawn() : nullptr;
    if (!Pawn) return;
    if (OpenedCorpse.IsValid()) {
        auto* Layout = UPrimaryGameLayout::GetPrimaryGameLayout(Player);
        auto* Layer = Layout ? Layout->GetLayerWidget(FGameplayTag::RequestGameplayTag(TEXT("UI.Layer.Menu"))) : nullptr;
        auto* Panel = Layer ? Cast<UMythicCorpseLootWidget>(Layer->GetActiveWidget()) : nullptr;
        if (Panel && Panel->IsActivated() && Panel->IsShowing(OpenedCorpse.Get()) && Panel->WidgetTree) {
            Panel->WidgetTree->ForEachWidget([this](UWidget* Widget) {
                if (Widget->IsA<UMythicCorpseLootButton>()) ++LootButtons;
            });
        }
        return;
    }
    for (TActorIterator<AMythicCorpse> It(&World); It; ++It) {
        FMythicInteractionData Interaction;
        const auto Instance = It->GetSourceInstance();
        if (!Deaths.Contains(Instance) || !PlayedHits.Contains(Instance) || !Views->HasCorpse(Instance) || !It->IsSkinnable()
            || !It->GetInteractionData_Implementation(Pawn, Interaction)) continue;
        OpenedCorpse = *It;
        It->OnPrimaryInteract_Implementation(Pawn);
        break;
    }
#endif
}

void FMythicHordeProbe::Report() const {
    UE_LOG(Myth, Display, TEXT("MythicHordeQA views=%d moving=%d instances=%d swung=%d reacted=%d died=%d interacted=%d "
        "playing=%d flinched=%d loot_buttons=%d slots=%d poses=%llu"), PeakEngaged, PeakMoving, PeakInstances, Swings.Num(), Reactions.Num(),
        Deaths.Num(), OpenedCorpse.IsValid(), PlayedSwings.Num(), PlayedHits.Num(), LootButtons, PeakSlots, Poses);
}

bool FMythicHordeProbe::Equip(APlayerController& Player) {
    auto* GameInstance = Player.GetGameInstance();
    auto* Factory = GameInstance->GetSubsystem<UMythicItemFactorySubsystem>();
    auto* Catalog = GameInstance->GetSubsystem<UItemizationSubsystem>();
    auto* Inventory = Player.GetPlayerState<AMythicPlayerState>()->GetEquipmentInventory();
    if (!Factory || !Catalog || !Inventory) return false;
    TArray<UItemDefinition*> Weapons;
    for (auto* Item : Catalog->GetItemDefinitions()) {
        if (Item && Item->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON)
            && UAttackFragment::FindPrimaryOnDefinition(Item)) Weapons.Add(Item);
    }
    Weapons.Sort([](const UItemDefinition& A, const UItemDefinition& B) { return A.GetFName().LexicalLess(B.GetFName()); });
    for (auto* Definition : Weapons) {
        FMythicCreateItemRequest Request;
        Request.ItemDefinition = Definition;
        Request.OwningActor = &Player;
        Request.ServerSeed = Seed;
        const auto Result = Factory->CreateItemReady(Request);
        if (!Result.IsSuccess()) continue;
        for (int32 Index = 0; Index < Inventory->GetNumSlots(); ++Index) {
            const auto& Slot = Inventory->GetAllSlots()[Index];
            if (!Slot.AppliesEquipmentEffects() || Slot.SlottedItemInstance) continue;
            if (!Inventory->CanSlotAcceptItem(Index, Result.Item) || !Inventory->SetItemInSlot(Index, Result.Item)) continue;
            const auto* Fragment = UAttackFragment::FindPrimaryOnItem(Result.Item);
            if (!Fragment) return false;
            AttackCycle = Fragment->GetRuntimeNominalAttackCycleDuration();
            Attack = Fragment->AttackRuntimeServerOnlyData.AbilityHandle;
            UE_LOG(Myth, Display, TEXT("MythicHordeQA equipped=%s granted=%d"), *Definition->GetName(), Attack.IsValid());
            return Attack.IsValid() && AttackCycle > 0.f;
        }
    }
    return false;
}

void FMythicHordeProbe::OnCounter(const FGameplayEventData* Event) {
    const auto* Target = Event ? Cast<AMythicNpcHusk>(Event->Target.Get()) : nullptr;
    const auto* Context = Target ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
    if (!Context || Context->DamageOrigin != GAS_HIT_DIRECTWEAPON || !Context->ResolvedDamage.bAccepted
        || Context->ResolvedDamage.bDodged || Event->EventMagnitude <= 0.f || !Groups[0].Attackers.Contains(Target->GetMassSource())) return;
    const int32 Hits = ++Contacts.FindOrAdd(Target->GetEntityId());
    UE_LOG(Myth, Display, TEXT("MythicHordeQA counter contacts=%d damage=%.3f health=%.3f"),
        Hits, Event->EventMagnitude, Target->Health().GetHealth());
}

bool FMythicHordeProbe::Finish(double Now) {
    if (!bCounter || !Game.IsValid() || Groups.IsEmpty()) return true;
    auto& Group = Groups[0];
    if (!Group.KeepAlive()) return true;
    auto* Player = Group.Player.Get();
    auto* PC = Cast<AMythicPlayerController>(Player->GetController());
    auto* ASC = Player->GetAbilitySystemComponent();
    if (!PC || !ASC) return true;
    if (LootVisibleUntil) return Now >= LootVisibleUntil;
    if (!FinishBy) {
        const auto& Events = UMythicPopulationSettings::Get().SpeciesRowEvents;
        FinishBy = Now + GetDefault<UMythicCombatSettings>()->HitsToKillTarget.Max * FMath::Max(AttackCycle, Events.EventRetentionSeconds);
    }
    if (Now >= FinishBy) {
        UE_LOG(Myth, Display, TEXT("MythicHordeQA counter expired targets=%d"), Contacts.Num());
        return true;
    }
    for (TActorIterator<AMythicCorpse> It(Game.Get()); It; ++It) {
        if (!It->Server_IsOpener(PC)) continue;
        const int32 Hits = Contacts.FindRef(It->GetSourceEntityId());
        const auto* Inventory = It->GetContainerInventory();
        int32 Items = 0;
        if (Inventory) {
            for (const auto& Slot : Inventory->GetAllSlots()) {
                if (Slot.SlottedItemInstance) ++Items;
            }
        }
        UE_LOG(Myth, Display, TEXT("MythicHordeQA loot contacts=%d opened=1 harvested=%d items=%d"),
            Hits, It->IsSkinned(), Items);
        // Give the owning client time to receive the inventory and show it in the recording.
        LootVisibleUntil = Now + UMythicPopulationSettings::Get().SpeciesRowEvents.EventRetentionSeconds;
        return false;
    }
    if (Now >= NextContact) {
        const auto* Granted = ASC->FindAbilitySpecFromHandle(Attack);
        if (Granted && !Granted->IsActive()) {
            ASC->TryActivateAbility(Attack);
            NextContact = Now + AttackCycle;
        }
    }
    return false;
}
#endif
