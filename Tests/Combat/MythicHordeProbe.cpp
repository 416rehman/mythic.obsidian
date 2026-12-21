#include "Tests/Combat/MythicHordeProbe.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "AbilitySystemComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GAS/Abilities/MythicWeaponAttackAbility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameFramework/PlayerController.h"
#include "Input/MythicTags_Input.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Mass/MythicNpcPresentation.h"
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
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpse.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

#if !UE_SERVER
#include "Blueprint/WidgetTree.h"
#include "PrimaryGameLayout.h"
#include "Tests/MythicTestControls.h"
#include "UI/Inventory/MythicCorpseLootWidget.h"
#endif

bool FMythicHordeProbe::Place(UWorld& World, UMythicLivingWorldSubsystem& Living,
                             TConstArrayView<APlayerController*> Players, TArray<FVector>& Sites) {
    const auto* Profile = Living.FindKind(Kind);
    if (!Profile) return false;
    EventRetentionSeconds = UMythicPopulationSettings::Get().LayersFor(Profile->Rig()).EventRetentionSeconds;
    FMythicPlacementParams Shape;
    Profile->Body.SetDimensions(Shape);
    const auto& Rules = UMythicIdentitySettings::Get();
    const double Spacing = Shape.CapsuleRadius * 2. + Rules.GroundClearance;
    const double Height = Shape.CapsuleHalfHeight + Rules.GroundClearance;
    const float Range = Profile->Body.LoseSight;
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
    const double Separation = Range * 2.;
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
                    Probe = Centers[0] + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.) * (Separation + Range * Random.GetFraction());
                } else {
                    Probe = Origin + MythicPlacement::ScatterOffset(Random.GetUnsignedInt(), Range);
                }
                if (!Project(PlayerShape, Probe, Center) || Sites.ContainsByPredicate([&](const FVector& Other) {
                    return FVector::DistSquaredXY(Other, Center) < FMath::Square(Inner);
                })) continue;
            }
            int32 Blocked = 0, NoSight = 0, Overlap = 0;
            if (bSeparate && Centers.ContainsByPredicate([&](const FVector& Other) {
                return FVector::DistSquaredXY(Other, Center) < FMath::Square(Separation);
            })) continue;
            for (double Radius = Inner; Sites.Num() < Goal && Radius < Range; Radius += Spacing) {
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
    if (Players.IsEmpty() || PerPlayer > MAX_int32 / Players.Num()) return false;
    if (!Place(World, *Living, Players, Sites)) return false;
    if (bCounter && !ResolveCounter()) {
        UE_LOG(Myth, Error, TEXT("MythicHordeQA starting equipment did not grant a primary attack"));
        return false;
    }
    TArray<FMythicNpcSpawn> NpcRows;
    NpcRows.Reserve(Sites.Num());
    FRandomStream Random(Seed);
    for (const auto& Site : Sites) {
        FMythicNpcSpawnRequest Request;
        Request.Location = Site;
        Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Site);
        Request.Seed = Random.GetUnsignedInt() & MAX_int32;
        Request.Kind = Kind;
        if (!MythicNpcSpawner::PrepareSpawn(*Living, Request, NpcRows.AddDefaulted_GetRef())) {
            UE_LOG(Myth, Error, TEXT("MythicHordeQA could not prepare site %d at %s"), NpcRows.Num(), *Site.ToString());
            return false;
        }
    }
    auto& Manager = Mass->GetMutableEntityManager();
    const auto Entities = MythicNpcSpawner::CreateNpcs(Manager, NpcRows, EMythicNpcParts::Debug);
    if (Entities.Num() != Sites.Num()) {
        UE_LOG(Myth, Error, TEXT("MythicHordeQA created %d agents for %d sites"), Entities.Num(), Sites.Num());
        return false;
    }
    TArray<MythicNpcSpawner::FAgentSite> Batch;
    Batch.Reserve(Entities.Num());
    for (int32 i = 0; i < Entities.Num(); ++i) {
        Groups[i / PerPlayer].Attackers.Add(Entities[i]);
        Batch.Add({Entities[i], Sites[i]});
    }
    MythicNpcSpawner::ActivateAgents(Manager, *Living, Batch);
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    if (!Views) return false;
    for (const auto& Group : Groups) {
        for (const auto Entity : Group.Attackers) {
            const auto* View = Views->Find(Entity);
            if (!View || !View->Frame.Instance.IsValid()) return false;
            UE_LOG(Myth, Display, TEXT("MythicHordeQA assigned=%d subject=%s"), Group.PlayerId, *View->Frame.Instance.ToDebugString());
        }
    }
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

void FMythicHordeProbe::RenewOrders(double Now) {
    if (Now < OrderAt) return;
    OrderAt = Now + MythicEncounter::GetTuning().Utility.OrderMemorySeconds / 2.;
    auto& Manager = Game->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    for (const auto& Group : Groups) {
        for (const auto Entity : Group.Attackers) {
            if (!Manager.IsEntityActive(Entity) || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) continue;
            if (auto* Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Entity)) {
                Fight->Order(Group.Target, Now);
            }
        }
    }
}

bool FMythicHordeProbe::Sample(bool bMeasuring) {
    if (!Game.IsValid()) return false;
    auto& World = *Game.Get();
    auto& Living = *World.GetSubsystem<UMythicLivingWorldSubsystem>();
    auto& Manager = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto& Slots = World.GetSubsystem<UMythicCognitiveBrainSubsystem>()->GetEngagements();
    const auto& Pool = UMythicPopulationSettings::Get().HuskPool;
    const double Now = UMythicClockSubsystem::Now(World);
    const auto* Cadence = GetDefault<UMythicClockSettings>()->NpcCombatCadence();
    if (!Cadence) return false;
    RenewOrders(Now);
    const int32 FullBodies = MythicTestIdentity::CountNpcPawns(World);
    bool bReady = true;
    for (auto& Group : Groups) {
        auto* Pawn = Group.Player.Get();
        const bool bAlive = Group.KeepAlive();
        auto* Presentation = Pawn ? Pawn->FindComponentByClass<UMythicEntityPresentationComponent>() : nullptr;
        const FMythicStrikeTarget Opponent(Presentation
            ? FMythicEntityInstanceHandle(Presentation->GetPresentationInstance(), Presentation) : FMythicEntityInstanceHandle());
        int32 MassStrikes = 0;
        int32 Engaged = 0, Moving = 0, Leases = 0, Held = 0, Striking = 0;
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
            if (!Fight || !Agent) continue;
            if (Agent->bEngaged && Fight->Opponent == Group.Target) ++Engaged;
            if (!Manager.GetFragmentDataChecked<FMassVelocityFragment>(Entity).Value.IsNearlyZero()) ++Moving;
            const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
            const bool bReserved = Slots.Holds(Identity.GetEntityId(), Group.Target);
            if (bReserved) ++Held;
            const auto& Location = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation();
            if (Pawn && FVector::DistSquaredXY(Location, Pawn->GetActorLocation()) <= FMath::Square(Fight->Reach)) ++Close;
            const bool bMass = Living.MassCombat().IsStriking(Entity, Identity.GetEntityId(), Opponent);
            if (bMass) ++MassStrikes;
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
            } else if (bReserved && !bMass) {
                ++Waiting;
            }
        }
        const auto& Limits = UMythicDecisionSettings::Get().SlotsFor(Presentation
            ? Presentation->GetPublicIdentitySnapshot().PublicIdentityDefinitionId : FPrimaryAssetId(), true);
        const int32 Cap = Limits.Melee + Limits.Flank + Limits.Ranged;
        const auto Counts = Slots.Occupied(Group.Target);
        const bool bWithin = Counts.Melee <= Limits.Melee && Counts.Flank <= Limits.Flank && Counts.Ranged <= Limits.Ranged;
        bReady &= Engaged == PerPlayer && bAlive && FullBodies == 0;
        UE_LOG(Myth, Display, TEXT("MythicHordeQA sample=%d player=%d alive=%d engaged=%d moving=%d pawns=%d ")
            TEXT("leases=%d budget=%d held=%d cap=%d strikes=%d mass_strikes=%d pool=%d limit=%d restores=%d ")
            TEXT("roles=%d waiting=%d close=%d demand=%d served=%d overdue=%d restored_npcs=%d missing=%d dead=%d"),
            bMeasuring, Group.PlayerId, bAlive, Engaged, Moving, FullBodies, Leases, Pool.HusksPerPlayer, Held, Cap,
            Striking + MassStrikes, MassStrikes, Living.NumHusks(), Pool.HuskLimit(World.GetNetMode()), Group.Heals, bWithin, Waiting, Close, Demand,
            Served, Overdue, Group.AttackerHeals, Missing, Dead);
    }
    return bReady;
}

void FMythicHordeProbe::Observe(UWorld& World) {
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto* Presentation = World.GetSubsystem<UMythicNpcPresentationSubsystem>();
    const auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Views || !Presentation || !Mass) return;
    const auto& Manager = Mass->GetEntityManager();
    ++SampleIndex;
    Poses = Views->AppliedPoseCount;
#if !UE_SERVER
    const FMythicNpcView* Wounded = nullptr;
#endif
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

        const auto Visible = Presentation->FindVisual(Frame.Instance);
        if (!Manager.IsEntityActive(Visible)) continue;
        const auto* Visual = Manager.GetFragmentDataPtr<FMythicNpcVisual>(Visible);
        if (!Visual || !Visual->bNativeVisible || Visual->Agent != Pair.Key) continue;
#if !UE_SERVER
        if (bCounter && Frame.Vitality && PlayedHits.Contains(Frame.Instance)
            && (!Wounded || Frame.Vitality < Wounded->Frame.Vitality)) {
            Wounded = &Pair.Value;
        }
#endif
        if (Frame.Motion.bEngaged) {
            ++Drawn;
            auto& Spans = Draws.FindOrAdd(Frame.Instance);
            if (!Spans.IsEmpty() && Spans.Last().Last == SampleIndex - 1) {
                Spans.Last().Last = SampleIndex;
            } else {
                Spans.Add({SampleIndex, SampleIndex});
            }
        }
        const auto& Motion = Manager.GetFragmentDataChecked<FMythicMassPresentationMotion>(Visible);
        if (!Motion.ActiveBaseEventSequence) continue;
        for (const auto& Event : Events.Events) {
            if (Event.Sequence != Motion.ActiveBaseEventSequence) continue;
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
    if (!bCounter || LootButtons || !World.IsNetMode(NM_Client)) return;
    auto* Player = World.GetFirstPlayerController();
    auto* Pawn = Player ? Cast<AMythicCharacter>(Player->GetPawn()) : nullptr;
    if (!Pawn || !Player->PlayerCameraManager) return;

    auto Advance = [&](bool bMove) { MythicTestControls::SetForward(*Player, bAdvancing, bMove); };
    auto Approach = [&](const FVector& Target, double Clearance) {
        const FVector At = Pawn->GetActorLocation();
        MythicTestControls::AimAt(*Player, At, Target);
        const double Gap = FVector::Dist2D(At, Target) - Pawn->GetCapsuleComponent()->GetScaledCapsuleRadius() - Clearance;
        if (bAdvancing != (Gap > 0.)) {
            UE_LOG(Myth, Display, TEXT("MythicHordeQA pursuit moving=%d gap=%.1f speed=%.1f ignored=%d"),
                Gap > 0., Gap, Pawn->GetVelocity().Size2D(), Player->IsMoveInputIgnored());
        }
        Advance(Gap > 0.);
    };
    if (Deaths.IsEmpty()) {
        if (Wounded) {
            const auto Contact = Wounded->ContactAt(UMythicClockSubsystem::Now(World));
            Approach(Contact.Center, Contact.Radius);
        } else {
            Advance(false);
        }
        return;
    }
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
        if (!Deaths.Contains(Instance) || !PlayedHits.Contains(Instance) || !Views->HasCorpse(Instance) || !It->IsSkinnable()) continue;
        if (!IMythicInteractable::Execute_GetInteractionData(*It, Pawn, Interaction)) {
            Approach(It->GetActorLocation(), 0.);
            return;
        }
        Advance(false);
        OpenedCorpse = *It;
        UE_LOG(Myth, Display, TEXT("MythicHordeQA search distance=%.2f"), FVector::Distance(Pawn->GetActorLocation(), It->GetActorLocation()));
        IMythicInteractable::Execute_OnPrimaryInteract(*It, Pawn);
        return;
    }
    Advance(false);
#endif
}

void FMythicHordeProbe::Report() const {
    for (const auto& [Instance, Spans] : Draws) {
        for (const auto& Span : Spans) {
            UE_LOG(Myth, Display, TEXT("MythicHordeQA draw=%d last=%d subject=%s"),
                Span.First, Span.Last, *Instance.ToDebugString());
        }
    }
    UE_LOG(Myth, Display, TEXT("MythicHordeQA views=%d moving=%d instances=%d swung=%d reacted=%d died=%d interacted=%d "
        "playing=%d flinched=%d loot_buttons=%d slots=%d poses=%llu"), PeakEngaged, PeakMoving, PeakInstances, Swings.Num(), Reactions.Num(),
        Deaths.Num(), OpenedCorpse.IsValid(), PlayedSwings.Num(), PlayedHits.Num(), LootButtons, PeakSlots, Poses);
}

bool FMythicHordeProbe::ResolveCounter() {
    const auto* Player = Groups[0].Player.Get();
    const auto* ASC = Player ? Player->GetAbilitySystemComponent() : nullptr;
    if (!ASC) return false;
    for (const auto& Spec : ASC->GetActivatableAbilities()) {
        if (Spec.PendingRemove || !Spec.GetDynamicSpecSourceTags().HasTagExact(INPUT_ACTION_ATTACK)
            || !Cast<UMythicWeaponAttackAbility>(Spec.Ability)) continue;
        const auto* Fragment = Cast<UAttackFragment>(Spec.SourceObject.Get());
        if (!Fragment || Fragment->IsSecondaryAttack()
            || UMythicWeaponAttackAbility::ResolveAttackSourceDomain(Fragment) != EMythicAttackSourceDomain::Weapon) continue;
        Attack = Spec.Handle;
        AttackCycle = Fragment->GetRuntimeNominalAttackCycleDuration();
        UE_LOG(Myth, Display, TEXT("MythicHordeQA primary=%s cycle=%.3f"), *GetNameSafe(Spec.Ability.Get()), AttackCycle);
        return Attack.IsValid() && AttackCycle > 0.f;
    }
    return false;
}

void FMythicHordeProbe::OnCounter(const FGameplayEventData* Event) {
    const auto* Context = Event ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
    if (!Context || Context->DamageOrigin != GAS_HIT_DIRECTWEAPON || !Context->ResolvedDamage.bAccepted
        || Context->ResolvedDamage.bDodged || Event->EventMagnitude <= 0.f) return;
    const auto* Target = Cast<AMythicNpcHusk>(Event->Target.Get());
    const auto* Row = Context->MassParticipant;
    if (!Target && !Row) return;
    const auto Entity = Target ? Target->GetMassSource() : Row->Entity;
    if (!Groups[0].Attackers.Contains(Entity)) return;
    const int32 Hits = ++Contacts.FindOrAdd(Target ? Target->GetEntityId() : Context->MassTarget);
    const float Health = Target
        ? Target->Health().GetHealth() / FMath::Max(1.f, Target->Health().GetMaxHealth())
        : Row->HealthFraction;
    UE_LOG(Myth, Display, TEXT("MythicHordeQA counter contacts=%d damage=%.3f health_fraction=%.3f"),
        Hits, Event->EventMagnitude, Health);
}

bool FMythicHordeProbe::Finish(double Now) {
    if (!bCounter || !Attack.IsValid() || !Game.IsValid() || Groups.IsEmpty()) return true;
    auto& Group = Groups[0];
    if (!Group.KeepAlive()) return true;
    auto* Player = Group.Player.Get();
    auto* PC = Cast<AMythicPlayerController>(Player->GetController());
    auto* ASC = Player->GetAbilitySystemComponent();
    if (!PC || !ASC) return true;
    if (LootVisibleUntil) return Now >= LootVisibleUntil;
    // The counterattack outlasts the timed sample. Without its order the cohort can switch to bystanders.
    RenewOrders(UMythicClockSubsystem::Now(*Game.Get()));
    if (!FinishBy) {
        bSustainAttackers = false;
        FinishBy = Now + GetDefault<UMythicCombatSettings>()->HitsToKillTarget.Max * FMath::Max(AttackCycle, EventRetentionSeconds);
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
        LootVisibleUntil = Now + EventRetentionSeconds;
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
