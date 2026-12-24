#include "Tests/Combat/MythicHordeProbe.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameFramework/PlayerController.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Mass/MythicNpcPresentation.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntitySubsystem.h"
#include "MassCommonFragments.h"
#include "MassMovementFragments.h"
#include "Mythic.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpses.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

#if !UE_SERVER
#include "Tests/MythicTestControls.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "UI/Nameplate/MythicNameplateDirector.h"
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
bool SustainParticipant(UMythicLifeComponent& Life, int32& Heals) {
    if (Life.IsDead() || Life.IsDowned()) return false;
    if (Life.GetHealthNormalized() < .5f) {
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
    const double Now = UMythicClockSubsystem::Now(World);
    RenewOrders(Now);
    const int32 FullBodies = MythicTestIdentity::CountNpcPawns(World);
    bool bReady = true;
    for (auto& Group : Groups) {
        auto* Pawn = Group.Player.Get();
        const bool bAlive = Group.KeepAlive();
        auto* Presentation = Pawn ? Pawn->FindComponentByClass<UMythicEntityPresentationComponent>() : nullptr;
        const FMythicStrikeTarget Opponent(Presentation
            ? FMythicEntityInstanceHandle(Presentation->GetPresentationInstance(), Presentation) : FMythicEntityInstanceHandle());
        int32 Engaged = 0, Moving = 0, Held = 0, Striking = 0;
        int32 Close = 0, Waiting = 0, Missing = 0, Dead = 0;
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
            if (Living.MassCombat().IsStriking(Entity, Identity.GetEntityId(), Opponent)) {
                ++Striking;
            } else if (bReserved) {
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
            TEXT("held=%d cap=%d strikes=%d restores=%d roles=%d waiting=%d close=%d missing=%d dead=%d"),
            bMeasuring, Group.PlayerId, bAlive, Engaged, Moving, FullBodies, Held, Cap,
            Striking, Group.Heals, bWithin, Waiting, Close, Missing, Dead);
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
    if (const auto* Goods = Cast<AMythicPlayerController>(Player)->GetOpenContainer()) {
        bSearched = true;
        int32 Items = 0;
        for (const auto& Slot : Goods->GetAllSlots()) Items += Slot.SlottedItemInstance != nullptr;
        LootButtons = Items;
        return;
    }
    if (bSearched) return;
    if (bInteractHeld) {
        MythicTestControls::SendKey(*Player, EMythicControl::Interact, false);
        bInteractHeld = false;
        return;
    }
    const FMythicNpcView* Body = nullptr;
    double Closest = TNumericLimits<double>::Max();
    for (const auto& Pair : Views->GetViews()) {
        const auto& Frame = Pair.Value.Frame;
        if (!Frame.IsBody() || !Deaths.Contains(Frame.Instance) || !PlayedHits.Contains(Frame.Instance)) continue;
        const double Distance = FVector::DistSquared(Pawn->GetActorLocation(), Frame.Motion.Location);
        if (Distance >= Closest) continue;
        Closest = Distance;
        Body = &Pair.Value;
    }
    if (!Body) {
        Advance(false);
        return;
    }
    const auto* Director = Player->GetLocalPlayer()->GetSubsystem<UMythicNameplateDirector>();
    const auto* Rail = Director ? Director->GetDisplayedInteractionActionRail() : nullptr;
    const auto* Tap = Rail && Rail->Instance == Body->Frame.Instance ? Rail->FindInteractionAction(false) : nullptr;
    if (!Tap || !Tap->bAvailable) {
        Approach(Body->Frame.Motion.Location, Body->Frame.ContactRadius);
        return;
    }
    Advance(false);
    UE_LOG(Myth, Display, TEXT("MythicHordeQA search distance=%.2f"), FMath::Sqrt(Closest));
    MythicTestControls::SendKey(*Player, EMythicControl::Interact, true);
    bInteractHeld = true;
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
        Deaths.Num(), bSearched, PlayedSwings.Num(), PlayedHits.Num(), LootButtons, PeakSlots, Poses);
}

bool FMythicHordeProbe::ResolveCounter() {
    const auto* Player = Groups[0].Player.Get();
    const auto *PC = Player ? Cast<AMythicPlayerController>(Player->GetController()) : nullptr;
    const auto *Fragment = PC ? MythicWeaponAction::EquippedAttack(PC->GetEquipmentInventory(), false) : nullptr;
    if (!Fragment) return false;
    const auto *Item = Fragment->GetOwningItemInstance();
    Weapon = Item->GetItemInstanceGuid();
    AttackCycle = Fragment->GetRuntimeNominalAttackCycleDuration();
    UE_LOG(Myth, Display, TEXT("MythicHordeQA primary=%s cycle=%.3f"), *GetNameSafe(Item), AttackCycle);
    return Weapon.IsValid() && AttackCycle > 0.f;
}

void FMythicHordeProbe::OnCounter(const FGameplayEventData* Event) {
    const auto* Context = Event ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
    if (!Context || Context->DamageOrigin != GAS_HIT_DIRECTWEAPON || !Context->ResolvedDamage.bAccepted
        || Context->ResolvedDamage.bDodged || Event->EventMagnitude <= 0.f) return;
    const auto* Row = Context->MassParticipant;
    if (!Row || !Groups[0].Attackers.Contains(Row->Entity)) return;
    const int32 Hits = ++Contacts.FindOrAdd(Context->MassTarget);
    UE_LOG(Myth, Display, TEXT("MythicHordeQA counter contacts=%d damage=%.3f health_fraction=%.3f"),
        Hits, Event->EventMagnitude, Row->HealthFraction);
}

bool FMythicHordeProbe::Finish(double Now) {
    if (!bCounter || !Weapon.IsValid() || !Game.IsValid() || Groups.IsEmpty()) return true;
    auto& Group = Groups[0];
    if (!Group.KeepAlive()) return true;
    auto *Player = Cast<AMythicCharacter_Player>(Group.Player.Get());
    auto *PC = Player ? Cast<AMythicPlayerController>(Player->GetController()) : nullptr;
    if (!PC) return true;
    if (LootVisibleUntil) return Now >= LootVisibleUntil;
    // The counterattack outlasts the timed sample. Without its order the cohort can switch to bystanders.
    RenewOrders(UMythicClockSubsystem::Now(*Game.Get()));
    if (!FinishBy) {
        FinishBy = Now + GetDefault<UMythicCombatSettings>()->HitsToKillTarget.Max * FMath::Max(AttackCycle, EventRetentionSeconds);
    }
    if (Now >= FinishBy) {
        UE_LOG(Myth, Display, TEXT("MythicHordeQA counter expired targets=%d"), Contacts.Num());
        return true;
    }
    if (const auto* Goods = PC->GetOpenContainer()) {
        const auto* Bodies = UMythicCorpses::Find(Game.Get());
        const auto* Body = Bodies ? Bodies->Find(Goods->Subject) : nullptr;
        if (!Body) return false;
        int32 Items = 0;
        for (const auto& Slot : Goods->GetAllSlots()) Items += Slot.SlottedItemInstance != nullptr;
        UE_LOG(Myth, Display, TEXT("MythicHordeQA loot contacts=%d opened=1 harvested=%d items=%d"),
            Contacts.FindRef(Goods->Subject), Body->bSkinned, Items);
        // Give the owning client time to receive the inventory and show it in the recording.
        LootVisibleUntil = Now + EventRetentionSeconds;
        return false;
    }
    if (Player->CanStartSwing()) Player->TryWeaponSwing(Weapon, false, {});
    return false;
}
#endif
