#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AI/NPCs/MythicNpcHusk.h"
#include "AbilitySystemComponent.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Debug/MythicDebugPopulation.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/AttributeSets/Shared/MythicLifeState.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameModes/MythicTags_Session.h"
#include "GameModes/MythicCheatManager.h"
#include "GameplayEffectExtension.h"
#include "HAL/FileManager.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "Mythic.h"
#include "Player/MythicCharacter.h"
#include "Player/MythicPlayerState.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Tests/Combat/MythicCombatAttribution.h"
#include "Tests/Combat/MythicViewportCapture.h"
#include "Tests/Combat/MythicHordeProbe.h"
#include "Tests/World/MythicRideProbe.h"
#include "Tests/Death/MythicStakeProbe.h"
#include "Tests/Itemization/MythicNpcPossessionProbe.h"
#include "Tests/Trading/MythicReserveInjectionProbe.h"
#include "UObject/ObjectKey.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace MythicCombatQA {

static bool bTraceArrivals = false;
static TWeakPtr<FMythicHordeProbe> ActiveHorde;

static bool IsTestAgent(const UWorld *World, FMassEntityHandle Entity, const FMythicEntityId &Id) {
    const auto *Mass = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
    if (!Mass || !Entity.IsSet() || !Mass->GetEntityManager().IsEntityActive(Entity)) return false;
    const FMassEntityView View(Mass->GetEntityManager(), Entity);
    const auto *Identity = View.GetFragmentDataPtr<FMythicIdentityFragment>();
    return Identity && Identity->GetEntityId() == Id && View.HasTag<FMythicDebugNpcTag>();
}

void RecordLife(const UAbilitySystemComponent *ASC, const TCHAR *Event, const AActor *Source,
                const FGameplayEffectModCallbackData *Data, float HealthBefore, float HealthPaid,
                float ShieldPaid, bool bOutOfHealth, bool bDirect) {
    if (auto Horde = ActiveHorde.Pin(); Horde && Data && ASC && HealthPaid > 0.f) {
        const auto *Victim = Cast<AMythicNpcHusk>(ASC->GetAvatarActor());
        if (!Victim || !IsTestAgent(Victim->GetWorld(), Victim->GetMassSource(), Victim->GetEntityId())) return;
        if (!bOutOfHealth) {
            Horde->NoteDamage(Victim->GetMassSource());
        } else {
            const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Data->EffectSpec.GetContext());
            const auto *Killer = Cast<AMythicNpcHusk>(Source);
            UE_LOG(Myth, Display, TEXT("MythicHordeQA lethal agent=%llu source=%s other=%llu effect=%s health_before=%f max=%f attempted=%f paid=%f"),
                uint64(Victim->GetMassSource().AsNumber()), *GetNameSafe(Source), Killer ? uint64(Killer->GetMassSource().AsNumber()) : 0,
                *GetNameSafe(Data->EffectSpec.Def.Get()), HealthBefore, Victim->Health().GetMaxHealth(),
                Context ? Context->ResolvedDamage.Attempted : 0.f, HealthPaid);
        }
    }
    if (!bTraceArrivals || !ASC || !ASC->IsOwnerActorAuthoritative()) return;
    const auto *State = Cast<AMythicPlayerState>(ASC->GetOwnerActor());
    const auto *Pawn = Cast<APawn>(ASC->GetAvatarActor());
    const auto *World = ASC->GetWorld();
    if (!State || !Pawn || !World || World->IsNetMode(NM_Client)) return;

    const auto *Life = ASC->GetSet<UMythicAttributeSet_Life>();
    const auto *Defense = ASC->GetSet<UMythicAttributeSet_Defense>();
    const auto *Needs = ASC->GetSet<UMythicAttributeSet_Survival>();
    const auto *Spec = Data ? &Data->EffectSpec : nullptr;
    const auto *Context = Spec ? FMythicGameplayEffectContext::ExtractEffectContext(Spec->GetContext()) : nullptr;
    const auto *Paid = Context ? &Context->ResolvedDamage : nullptr;
    const float Health = Life ? Life->GetHealth() : 0.f;
    const float Shield = Defense ? Defense->GetShield() : 0.f;
    const FVector Position = Pawn->GetActorLocation();
    UE_LOG(Myth, Display, TEXT("MythicCombatQA life player=%d pawn=%s event=%s owns=%d clock=%.6f game=%.6f ")
        TEXT("source=%s instigator=%s causer=%s effect=%s origin=%s status=%s periodic=%d direct=%d accepted=%d ")
        TEXT("attempted=%.6f health_before=%.6f health_paid=%.6f health=%.6f max_health=%.6f shield_paid=%.6f shield=%.6f ")
        TEXT("out_of_health=%d downed=%d dead=%d invincible=%d needs=%d food=%.6f water=%.6f warmth=%.6f wetness=%.6f ")
        TEXT("x=%.3f y=%.3f z=%.3f vz=%.3f"),
        State->GetPlayerId(), *Pawn->GetName(), Event,
        State->GetAbilitySystemComponent() == ASC && Pawn->GetPlayerState() == State,
        UMythicClockSubsystem::Now(*World), World->GetTimeSeconds(), *GetNameSafe(Source),
        *GetNameSafe(Spec ? Spec->GetContext().GetOriginalInstigator() : nullptr),
        *GetNameSafe(Spec ? Spec->GetContext().GetEffectCauser() : nullptr),
        *GetNameSafe(Spec ? Spec->Def.Get() : nullptr),
        Paid ? *Paid->Origin.ToString() : TEXT("None"), Paid ? *Paid->Status.ToString() : TEXT("None"),
        Paid && Paid->bPeriodic, bDirect, Paid && Paid->bAccepted, Paid ? Paid->Attempted : 0.f,
        Data ? HealthBefore : Health, HealthPaid, Health, Life ? Life->GetMaxHealth() : 0.f, ShieldPaid, Shield,
        bOutOfHealth, ASC->HasMatchingGameplayTag(GAS_STATE_DOWNED), ASC->HasMatchingGameplayTag(GAS_STATE_DEAD),
        ASC->HasMatchingGameplayTag(GAS_BUFF_INVINCIBLE), Needs != nullptr, Needs ? Needs->GetNourishment() : 0.f,
        Needs ? Needs->GetHydration() : 0.f, Needs ? Needs->GetWarmth() : 0.f, Needs ? Needs->GetWetness() : 0.f,
        Position.X, Position.Y, Position.Z, Pawn->GetVelocity().Z);
}

struct FReceipts {
    TSet<FMassEntityHandle> Sources;
    int32 HuskHits = 0;
    int32 MassHits = 0;
    int32 Hits = 0;
    double HealthLost = 0;
    double ShieldAbsorbed = 0;
};

struct FPlacementProbe {
    FMythicEntityId Subject;
    FVector Origin = FVector::ZeroVector;
    TOptional<FObjectKey> FirstBody;
    bool bCooperative = false;
    bool bRoseFromBoundary = false;

    void Configure(UWorld& World) {
        auto* State = World.GetGameState<AMythicGameState>();
        if (bCooperative || !State) return;
        State->AuthoritySetSessionRule(SESSION_RULE_PVP, 0.f, nullptr);
        State->AuthoritySetSessionRule(SESSION_RULE_SHAREDPARTY, 1.f, nullptr);
        bCooperative = true;
    }

    bool Observe(const AMythicPlayerState& State, const APawn& Pawn, const UAbilitySystemComponent& ASC) {
        if (!FirstBody) {
            FirstBody = FObjectKey(&Pawn);
            UE_LOG(Myth, Display, TEXT("MythicCombatQA ready player=%d"), State.GetPlayerId());
            return false;
        }
        if (*FirstBody == FObjectKey(&Pawn) || ASC.HasMatchingGameplayTag(GAS_STATE_DEAD)
            || ASC.GetNumericAttribute(UMythicAttributeSet_Life::GetHealthAttribute()) <= 0.f) return false;
        UE_LOG(Myth, Display, TEXT("MythicPlacementQA owner player=%d alive"), State.GetPlayerId());
        FirstBody = FObjectKey(&Pawn);
        if (bRoseFromBoundary) return true;
        bRoseFromBoundary = true;
        return false;
    }

    bool Poll(UWorld& World, APlayerController& Player) {
        auto& State = *Player.GetPlayerState<AMythicPlayerState>();
        auto& Body = *CastChecked<AMythicCharacter>(Player.GetPawn());
        auto& ASC = *State.GetAbilitySystemComponent();
        const float Health = ASC.GetNumericAttribute(UMythicAttributeSet_Life::GetHealthAttribute());
        if (!FirstBody) {
            if (Health <= 0.f || ASC.HasMatchingGameplayTag(GAS_BUFF_INVINCIBLE)) return false;
            FirstBody = FObjectKey(&Body);
            Origin = Body.GetActorLocation();
            if (!bRoseFromBoundary) {
                Subject = State.GetPersistentEntityId();
                UMythicDamageApplication::ApplyWorldBoundary(Body, Health);
            } else {
                const auto& Curve = GetDefault<UMythicCombatSettings>()->FallCurve;
                auto* Life = UMythicLifeComponent::FindHealthComponent(&Body);
                if (!Life || Curve.IsEmpty() || Life->GetMaxHealth() <= 0.f) return true;
                Life->ServerSetHealthFraction(1.f / Life->GetMaxHealth());
                UMythicDamageApplication::ApplyLanding(Body, Curve.Last().Speed);
                if (!Life->IsDowned()) return true;
            }
            return false;
        }
        if (*FirstBody == FObjectKey(&Body)) return false;
        const auto& Band = UMythicIdentitySettings::Get().PlayerPlacement.Rise;
        const double Distance = FVector::Dist2D(Origin, Body.GetActorLocation());
        const bool bPassed = !IsValid(FirstBody->ResolveObjectPtr())
            && State.GetPersistentEntityId() == Subject && Subject.IsValid()
            && Health > 0.f && !ASC.HasMatchingGameplayTag(GAS_STATE_DEAD) && !ASC.HasMatchingGameplayTag(GAS_STATE_DOWNED)
            && Distance >= Band.Minimum && Distance <= Band.Maximum;
        UE_LOG(Myth, Display, TEXT("MythicPlacementQA dedicated=%d player=%d distance=%.3f passed=%d"),
            World.IsNetMode(NM_DedicatedServer), State.GetPlayerId(), Distance, bPassed);
        if (!bPassed || bRoseFromBoundary) return true;
        bRoseFromBoundary = true;
        FirstBody.Reset();
        return false;
    }
};

struct FWorkload : TSharedFromThis<FWorkload> {
    FString StopFile;
    FString Spawn;
    int32 ExpectedPlayers = 0;
    double Warmup = 0;
    double Duration = 0;
    double ReadyAt = 0;
    double FinishAt = 0;
    bool bComplete = false;
    bool bEnding = false;
#if !UE_SERVER
    TOptional<FMythicViewportCapture> Capture;
#endif
    TOptional<FMythicRideProbe> Ride;
    float PollSeconds = 0.f;
    double EngageBy = 0.;
    TSharedPtr<FMythicHordeProbe> Horde;
    TWeakObjectPtr<UWorld> ObserverWorld;
    bool bPossessions = false;
    bool bReserves = false;
    bool bStakes = false;
    TOptional<FPlacementProbe> Placement;
    FMythicStakeProbe Stakes;
    int32 ProbeCount() const { return int32(bPossessions) + int32(bReserves) + int32(bStakes) + int32(Placement.IsSet()) + int32(Ride.IsSet()); }
    bool IsCombat() const { return ProbeCount() == 0; }
    bool bReady = false;
    TSet<FString> Observed;
    TSet<FObjectKey> Arrivals;
    TMap<int32, FReceipts> Receipts;

    TWeakObjectPtr<UWorld> CensusWorld;
    int32 NpcPawns = 0;

    void CountPawn(AActor *Actor) {
        if (FMythicPopulationSample::IsNpcPawn(*Actor)) {
            ++NpcPawns;
            UE_LOG(Myth, Display, TEXT("MythicCombatQA unexpected pawn=%s"), *GetNameSafe(Actor));
        }
    }

    void OnDamage(const FGameplayEventData *Event, int32 PlayerId) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QAReceipt);
        const auto *Context = Event ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
        if (bComplete || bEnding || !Context || !Context->ResolvedDamage.bAccepted || Context->ResolvedDamage.bDodged
            || (Context->DamageOrigin != GAS_HIT_NATURALATTACK && Context->DamageOrigin != GAS_HIT_DIRECTWEAPON)
            || Context->ResolvedDamage.HealthLost + Context->ResolvedDamage.ShieldAbsorbed <= 0.f) return;

        // Ambient wildlife can strike the same player during the measurement.
        FReceipts &Result = Receipts.FindChecked(PlayerId);
        if (const auto *Source = Context->MassSource) {
            const auto *From = Context->MassParticipant;
            if (!From || Context->MassTarget != Source->Id || !IsTestAgent(CensusWorld.Get(), From->Entity, Source->Id)) return;
            Result.Sources.Add(From->Entity);
            ++Result.MassHits;
        } else {
            const auto *ASC = Event->ContextHandle.GetOriginalInstigatorAbilitySystemComponent();
            const auto *Body = ASC ? Cast<AMythicNpcHusk>(ASC->GetAvatarActor()) : nullptr;
            if (!Body || !IsTestAgent(CensusWorld.Get(), Body->GetMassSource(), Body->GetEntityId())) return;
            Result.Sources.Add(Body->GetMassSource());
            ++Result.HuskHits;
        }
        ++Result.Hits;
        Result.HealthLost += Context->ResolvedDamage.HealthLost;
        Result.ShieldAbsorbed += Context->ResolvedDamage.ShieldAbsorbed;
    }

    void OnReplicatedHealth(const FOnAttributeChangeData &Change, int32 PlayerId) {
        if (Change.NewValue < Change.OldValue) {
            UE_LOG(Myth, Display, TEXT("MythicCombatQA remote player=%d loss=%.6f ticks=%lld"),
                   PlayerId, Change.OldValue - Change.NewValue, FDateTime::UtcNow().GetTicks());
        }
    }

    void SampleRide() { Ride->Sample(); }

    void Prepare(UWorld &World, double Now) {
        if (IsCombat() && CensusWorld.Get() != &World) {
            CensusWorld = &World;
            // A final snapshot misses any pawn returned or destroyed during the fight.
            for (TActorIterator<APawn> It(&World); It; ++It) CountPawn(*It);
            World.AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateSP(AsShared(), &FWorkload::CountPawn));
        }
        if (Ride && Ride->Started()) {
            if (World.IsNetMode(NM_Client)) {
                Ride->Observe(World, Duration, Now);
#if !UE_SERVER
                if (Capture && Ride->RecordingReady()) Capture->Record(StopFile);
#endif
            } else if (Ride->Poll(World, Duration, Now)) {
                FinishAt = Now + Duration;
            }
            return;
        }
        if (Placement && !World.IsNetMode(NM_Client)) Placement->Configure(World);
        TArray<APlayerController *> Players;
        APlayerController *Observer = nullptr;
        for (auto It = World.GetPlayerControllerIterator(); It; ++It) {
            APlayerController *PC = It->Get();
            auto *State = PC ? PC->GetPlayerState<AMythicPlayerState>() : nullptr;
            auto *ASC = State ? State->GetAbilitySystemComponent() : nullptr;
            const auto *Pawn = ASC ? Cast<AMythicCharacter>(PC->GetPawn()) : nullptr;
            FVector PendingAnchor;
            if (!Pawn || ASC->GetAvatarActor() != Pawn || Pawn->GetPendingSpawnGroundingAnchor(PendingAnchor)) {
                continue;
            }
            if (World.IsNetMode(NM_Client)) {
                if (Ride) {
                    UE_LOG(Myth, Display, TEXT("MythicCombatQA ready player=%d"), State->GetPlayerId());
                    Ride->Watch(*PC);
                    return;
                }
                if (Placement) {
                    bComplete = Placement->Observe(*State, *Pawn, *ASC);
                    return;
                }
                if (bPossessions || bStakes) {
                    if (!bReady) {
                        UE_LOG(Myth, Display, TEXT("MythicCombatQA ready player=%d"), State->GetPlayerId());
                        bReady = true;
                    }
                    if (bStakes) Stakes.Observe(*PC, StopFile);
                    else MythicNpcPossessionTests::Observe(*PC, Observed);
                    return;
                }
                if (Horde) ObserverWorld = &World;
                ASC->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Life::GetHealthAttribute())
                    .AddSP(AsShared(), &FWorkload::OnReplicatedHealth, State->GetPlayerId());
                UE_LOG(Myth, Display, TEXT("MythicCombatQA ready player=%d"), State->GetPlayerId());
                bComplete = true;
                return;
            }
            if (bTraceArrivals) {
                bool bSeen = false;
                Arrivals.Add(FObjectKey(Pawn), &bSeen);
                if (!bSeen) RecordLife(ASC, TEXT("ready"), nullptr);
            }
            if (Horde && !EngageBy) Horde->WarmUp(*Pawn);
            Players.Add(PC);
            if (!PC->IsLocalPlayerController() && (!Observer || State->GetPlayerId() < Observer->PlayerState->GetPlayerId())) {
                Observer = PC;
            }
        }
        const auto *LivingWorld = World.GetSubsystem<UMythicLivingWorldSubsystem>();
        if (bStakes && Stakes.Started()) {
            if (Stakes.Poll(World, Players, StopFile)) FinishAt = Now + Duration;
            return;
        }
        if (!Observer || Players.Num() != ExpectedPlayers || !LivingWorld || !LivingWorld->IsSystemActive()) {
            ReadyAt = 0;
            return;
        }
        if (ReadyAt == 0) {
            ReadyAt = Now + Warmup;
        }
        if (Now < ReadyAt) {
            return;
        }
        if (Ride) {
            Ride->Begin(World, *Observer);
            return;
        }
        if (Placement) {
            if (Placement->Poll(World, *Observer)) FinishAt = Now + Duration;
            else if (!Placement->FirstBody) ReadyAt = Now + Warmup;
            return;
        }
        if (bPossessions) {
            if (!MythicNpcPossessionTests::Ready(World)) return;
            const bool bPassed = MythicNpcPossessionTests::RunAuthority(World, *Observer);
            UE_LOG(Myth, Display, TEXT("MythicPossessionQA authority dedicated=%d player=%d passed=%d"),
                World.IsNetMode(NM_DedicatedServer), Observer->PlayerState->GetPlayerId(), bPassed);
            FinishAt = FPlatformTime::Seconds() + Duration;
            return;
        }
        if (bStakes) {
            if (!MythicNpcPossessionTests::Ready(World)) return;
            if (Stakes.Poll(World, Players, StopFile)) FinishAt = Now + Duration;
            return;
        }
        if (bReserves) {
            const double Start = FPlatformTime::Seconds();
            const bool bPassed = FMythicReserveInjectionProbe::Run(World);
            UE_LOG(Myth, Display, TEXT("MythicReserveQA authority dedicated=%d players=%d passed=%d elapsed_ms=%.3f"),
                   World.IsNetMode(NM_DedicatedServer), Players.Num(), bPassed, (FPlatformTime::Seconds() - Start) * 1000.);
            FinishAt = FPlatformTime::Seconds() + Duration;
            return;
        }
        if (Horde) {
            if (!EngageBy) {
                if (!Horde->Spawn(World, Players)) {
                    UE_LOG(Myth, Error, TEXT("MythicHordeQA unable to place the full cohort"));
                    FinishAt = Now;
                    return;
                }
                EngageBy = Now + MythicEncounter::GetTuning().Utility.OrderMemorySeconds;
                return;
            }
            if (!Horde->Sample(false)) {
                if (Now < EngageBy) return;
                UE_LOG(Myth, Error, TEXT("MythicHordeQA missing opponents after the order window"));
                FinishAt = Now;
                return;
            }
        }
        for (APlayerController *PC : Players) {
            auto *State = PC->GetPlayerState<AMythicPlayerState>();
            Receipts.Add(State->GetPlayerId());
            State->GetAbilitySystemComponent()->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED)
                .AddSP(AsShared(), &FWorkload::OnDamage, State->GetPlayerId());
            if (Horde && Horde->bCounter) {
                State->GetAbilitySystemComponent()->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_DELIVERED)
                    .AddSPLambda(this, [this](const FGameplayEventData* Event) { Horde->OnCounter(Event); });
            }
        }
        if (!Horde) {
            Observer->EnableCheats();
            auto *Cheats = Cast<UMythicCheatManager>(Observer->CheatManager);
            if (!Cheats) {
                UE_LOG(Myth, Error, TEXT("MythicCombatQA requires a Development runtime with Mythic cheats enabled"));
                FinishAt = Now;
                return;
            }
            Cheats->MythSpawnNpc(Spawn);
        }
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QABegin);
        FinishAt = FPlatformTime::Seconds() + Duration;
        UE_LOG(Myth, Display, TEXT("MythicCombatQA begin dedicated=%d player=%d ticks=%lld"),
               World.IsNetMode(NM_DedicatedServer), Observer->PlayerState->GetPlayerId(), FDateTime::UtcNow().GetTicks());
    }

    bool Poll(float) {
        if (IFileManager::Get().FileExists(*StopFile)) {
#if !UE_SERVER
            if (Capture) Capture->StopRecording();
#endif
            if (CensusWorld.IsValid()) UE_LOG(Myth, Display, TEXT("MythicCombatQA npc_pawns=%d"), NpcPawns);
            if (ObserverWorld.IsValid()) Horde->Report();
            FPlatformMisc::RequestExit(false, TEXT("Mythic combat benchmark complete"));
            return false;
        }
        if (ObserverWorld.IsValid()) {
            Horde->Observe(*ObserverWorld.Get());
#if !UE_SERVER
            if (Capture && Horde->IsEngaged()) Capture->Record(StopFile);
#endif
        }
        if (bComplete) {
            return true;
        }
        const double Now = FPlatformTime::Seconds();
        if (FinishAt == 0) {
            for (const FWorldContext &Context : GEngine->GetWorldContexts()) {
                UWorld *World = Context.World();
                if (Context.WorldType == EWorldType::Game && World && World->HasBegunPlay() && World->GetGameInstance()
                    && !World->IsNetMode(NM_Standalone) && World->IsNetMode(NM_Client) == (ExpectedPlayers == 0)) {
                    Prepare(*World, Now);
                    break;
                }
            }
        } else if (!bEnding && Now < FinishAt) {
            if (Horde) Horde->Sample(true);
        } else if (!bEnding) {
            TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QAEnd);
            UE_LOG(Myth, Display, TEXT("MythicCombatQA sample_end ticks=%lld"), FDateTime::UtcNow().GetTicks());
            bEnding = true;
            for (const auto &Entry : Receipts) {
                UE_LOG(Myth, Display, TEXT("MythicCombatQA player=%d hits=%d health=%.6f shield=%.6f husk=%d distinct=%d mass=%d"),
                       Entry.Key, Entry.Value.Hits, Entry.Value.HealthLost, Entry.Value.ShieldAbsorbed,
                       Entry.Value.HuskHits, Entry.Value.Sources.Num(), Entry.Value.MassHits);
            }
        }
        if (bEnding && (!Horde || Horde->Finish(Now))) {
            bComplete = true;
            UE_LOG(Myth, Display, TEXT("MythicCombatQA end ticks=%lld"), FDateTime::UtcNow().GetTicks());
        }
        return true;
    }
};

static FDelayedAutoRegisterHelper Register(EDelayedRegisterRunPhase::EndOfEngineInit, [] {
    const TCHAR *Args = FCommandLine::Get();
    if (IsRunningCommandlet() || GIsEditor || !FParse::Param(Args, TEXT("MythicCombatQA"))) {
        return;
    }
    auto Workload = MakeShared<FWorkload>();
    if (FParse::Param(Args, TEXT("MythicPlacementQA"))) Workload->Placement.Emplace();
    Workload->bPossessions = FParse::Param(Args, TEXT("MythicNpcPossessionsQA"));
    Workload->bReserves = FParse::Param(Args, TEXT("MythicReserveCarryQA"));
    Workload->bStakes = FParse::Param(Args, TEXT("MythicDeathStakesQA"));
    FParse::Value(Args, TEXT("MythicCombatQAStop="), Workload->StopFile);
    FParse::Value(Args, TEXT("MythicCombatQAPoll="), Workload->PollSeconds);
    FParse::Value(Args, TEXT("MythicCombatQASpawn="), Workload->Spawn, false);
    Workload->Spawn.ReplaceInline(TEXT("+"), TEXT(" "));
    FParse::Value(Args, TEXT("MythicCombatQAPlayers="), Workload->ExpectedPlayers);
    FParse::Value(Args, TEXT("MythicCombatQAWarmup="), Workload->Warmup);
    FParse::Value(Args, TEXT("MythicCombatQADuration="), Workload->Duration);
    if (FParse::Param(Args, TEXT("MythicRideQA"))) {
        Workload->Ride.Emplace(FParse::Param(Args, TEXT("MythicRideQADriver")), Workload->StopFile);
    }
#if !UE_SERVER
    if (!Workload->ExpectedPlayers && FParse::Param(Args, TEXT("MythicCaptureQA"))) Workload->Capture.Emplace();
#endif
    int32 Count = 0;
    if (FParse::Value(Args, TEXT("MythicHordeQACount="), Count)) {
        FString Kind;
        FParse::Value(Args, TEXT("MythicHordeQAKind="), Kind);
        Workload->Horde = MakeShared<FMythicHordeProbe>();
        auto& Horde = *Workload->Horde;
        Horde.Kind = FGameplayTag::RequestGameplayTag(FName(*Kind), false);
        Horde.PerPlayer = Count;
        Horde.bSeparate = FParse::Param(Args, TEXT("MythicHordeQASeparate"));
        Horde.bCounter = FParse::Param(Args, TEXT("MythicHordeQACounter"));
        Horde.bSustainAttackers = FParse::Param(Args, TEXT("MythicHordeQASustain"));
        if (!Horde.Kind.IsValid() || !Workload->IsCombat() || !Workload->Spawn.IsEmpty()
            || Count <= 0
            || !FParse::Value(Args, TEXT("MythicHordeQASeed="), Horde.Seed)) {
            UE_LOG(Myth, Error, TEXT("Invalid MythicHordeQA launch options"));
            return;
        }
    }
    if (Workload->ProbeCount() > 1 || Workload->StopFile.IsEmpty() || !(Workload->PollSeconds > 0)
        || (Workload->ExpectedPlayers != 0 && (Workload->ExpectedPlayers < 0 || !(Workload->Duration > 0)
            || Workload->Warmup < 0 || (Workload->IsCombat() && !Workload->Horde && Workload->Spawn.IsEmpty())))
        || (!Workload->Spawn.IsEmpty() && (!Workload->IsCombat() || Workload->ExpectedPlayers == 0))) {
        UE_LOG(Myth, Error, TEXT("Invalid MythicCombatQA launch options"));
        return;
    }
    if (Workload->Ride && !Workload->ExpectedPlayers) {
        FCoreDelegates::OnEndFrame.AddSP(Workload, &FWorkload::SampleRide);
    }
    if (Workload->ExpectedPlayers > 0 && Workload->Horde) {
        ActiveHorde = Workload->Horde;
        if (Workload->Horde->bSustainAttackers) {
            FCoreDelegates::OnEndFrame.AddSP(Workload->Horde.ToSharedRef(), &FMythicHordeProbe::RefillInjured);
        }
    }
    bTraceArrivals = Workload->ExpectedPlayers > 0 && !Workload->IsCombat();
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Workload](float Delta) {
        return Workload->Poll(Delta);
    }), Workload->PollSeconds);
});
}
#endif
