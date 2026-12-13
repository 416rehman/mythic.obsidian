#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AI/Creatures/MythicCreatureCharacter.h"
#include "AbilitySystemComponent.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameModes/MythicCheatManager.h"
#include "GameplayEffectExtension.h"
#include "HAL/FileManager.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "Misc/CommandLine.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "Mythic.h"
#include "Player/MythicCharacter.h"
#include "Player/MythicPlayerState.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Tests/Combat/MythicCombatAttribution.h"
#include "Tests/Death/MythicStakeProbe.h"
#include "Tests/Itemization/MythicNpcPossessionProbe.h"
#include "Tests/Trading/MythicReserveInjectionProbe.h"
#include "UObject/ObjectKey.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace MythicCombatQA {

static bool bTraceArrivals = false;

void RecordLife(const UAbilitySystemComponent *ASC, const TCHAR *Event, const AActor *Source,
                const FGameplayEffectModCallbackData *Data, float HealthBefore, float HealthPaid,
                float ShieldPaid, bool bOutOfHealth, bool bDirect) {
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
    int32 Hits = 0;
    double HealthLost = 0;
    double ShieldAbsorbed = 0;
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
    bool bPossessions = false;
    bool bReserves = false;
    bool bStakes = false;
    FMythicStakeProbe Stakes;
    int32 ProbeCount() const { return int32(bPossessions) + int32(bReserves) + int32(bStakes); }
    bool IsCombat() const { return ProbeCount() == 0; }
    bool bReady = false;
    TSet<FString> Observed;
    TSet<FObjectKey> Arrivals;
    TMap<int32, FReceipts> Receipts;

    void OnDamage(const FGameplayEventData *Event, int32 PlayerId) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QAReceipt);
        const auto *Context = Event ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
        if (bComplete || !Context || Context->DamageOrigin != GAS_HIT_NATURALATTACK
            || !Context->ResolvedDamage.bAccepted || Context->ResolvedDamage.bDodged) {
            return;
        }
        // Ambient wildlife can strike the same player during the measurement.
        const auto *SourceASC = Event->ContextHandle.GetOriginalInstigatorAbilitySystemComponent();
        const auto *Source = SourceASC ? Cast<AMythicCreatureCharacter>(SourceASC->GetAvatarActor()) : nullptr;
        if (!Source) return;
        const auto *Mass = Source->GetWorld()->GetSubsystem<UMassEntitySubsystem>();
        const auto Entity = Source->GetMassSource();
        if (!Mass || !Mass->GetEntityManager().IsEntityValid(Entity)
            || !FMassEntityView(Mass->GetEntityManager(), Entity).HasTag<FMythicDebugPedTag>()) {
            return;
        }
        FReceipts &Result = Receipts.FindChecked(PlayerId);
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

    void Prepare(UWorld &World, double Now) {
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
                if (bPossessions || bStakes) {
                    if (!bReady) {
                        UE_LOG(Myth, Display, TEXT("MythicCombatQA ready player=%d"), State->GetPlayerId());
                        bReady = true;
                    }
                    if (bStakes) Stakes.Observe(*PC, StopFile);
                    else MythicNpcPossessionTests::Observe(*PC, Observed);
                    return;
                }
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
        Observer->EnableCheats();
        auto *Cheats = Cast<UMythicCheatManager>(Observer->CheatManager);
        if (!Cheats) {
            UE_LOG(Myth, Error, TEXT("MythicCombatQA requires a Development runtime with Mythic cheats enabled"));
            bComplete = true;
            return;
        }
        for (APlayerController *PC : Players) {
            auto *State = PC->GetPlayerState<AMythicPlayerState>();
            Receipts.Add(State->GetPlayerId());
            State->GetAbilitySystemComponent()->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED)
                .AddSP(AsShared(), &FWorkload::OnDamage, State->GetPlayerId());
        }
        Cheats->MythSpawnPed(Spawn);
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QABegin);
        FinishAt = FPlatformTime::Seconds() + Duration;
        UE_LOG(Myth, Display, TEXT("MythicCombatQA begin dedicated=%d player=%d ticks=%lld"),
               World.IsNetMode(NM_DedicatedServer), Observer->PlayerState->GetPlayerId(), FDateTime::UtcNow().GetTicks());
    }

    bool Poll(float) {
        if (IFileManager::Get().FileExists(*StopFile)) {
            FPlatformMisc::RequestExit(false, TEXT("Mythic combat benchmark complete"));
            return false;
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
        } else if (Now >= FinishAt) {
            TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QAEnd);
            bComplete = true;
            for (const auto &Entry : Receipts) {
                UE_LOG(Myth, Display, TEXT("MythicCombatQA player=%d hits=%d health=%.6f shield=%.6f"),
                       Entry.Key, Entry.Value.Hits, Entry.Value.HealthLost, Entry.Value.ShieldAbsorbed);
            }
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
    Workload->bPossessions = FParse::Param(Args, TEXT("MythicNpcPossessionsQA"));
    Workload->bReserves = FParse::Param(Args, TEXT("MythicReserveCarryQA"));
    Workload->bStakes = FParse::Param(Args, TEXT("MythicDeathStakesQA"));
    float PollSeconds = 0;
    FParse::Value(Args, TEXT("MythicCombatQAStop="), Workload->StopFile);
    FParse::Value(Args, TEXT("MythicCombatQAPoll="), PollSeconds);
    FParse::Value(Args, TEXT("MythicCombatQASpawn="), Workload->Spawn, false);
    Workload->Spawn.ReplaceInline(TEXT("+"), TEXT(" "));
    FParse::Value(Args, TEXT("MythicCombatQAPlayers="), Workload->ExpectedPlayers);
    FParse::Value(Args, TEXT("MythicCombatQAWarmup="), Workload->Warmup);
    FParse::Value(Args, TEXT("MythicCombatQADuration="), Workload->Duration);
    if (Workload->ProbeCount() > 1 || Workload->StopFile.IsEmpty() || !(PollSeconds > 0)
        || (Workload->ExpectedPlayers != 0 && (Workload->ExpectedPlayers < 0 || !(Workload->Duration > 0)
            || Workload->Warmup < 0 || (Workload->IsCombat() && Workload->Spawn.IsEmpty())))
        || (!Workload->Spawn.IsEmpty() && (!Workload->IsCombat() || Workload->ExpectedPlayers == 0))) {
        UE_LOG(Myth, Error, TEXT("Invalid MythicCombatQA launch options"));
        return;
    }
    // Only the authority of a noncombat probe records ambient danger. Keep timed combat runs untouched.
    bTraceArrivals = Workload->ExpectedPlayers > 0 && !Workload->IsCombat();
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Workload](float Delta) {
        return Workload->Poll(Delta);
    }), PollSeconds);
});
}
#endif
