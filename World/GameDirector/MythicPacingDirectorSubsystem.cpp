
#include "World/GameDirector/MythicPacingDirectorSubsystem.h"
#include "Settings/MythicDirectorSettings.h"
#include "Mythic.h"

#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicTags_GAS.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "GameplayEffectTypes.h"

#include "Engine/World.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "GameFramework/Pawn.h"

bool UMythicPacingDirectorSubsystem::ShouldCreateSubsystem(UObject* Outer) const {
    const UWorld* World = Cast<UWorld>(Outer);
    if (!World || !World->IsGameWorld()) {
        return false;
    }
    return World->GetNetMode() < NM_Client;
}

void UMythicPacingDirectorSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    Clock = Collection.InitializeDependency<UMythicClockSubsystem>();
    const auto &Director = UMythicDirectorSettings::Get();
    const auto *Sample = Director.PacingCadence();
    if (!ensureMsgf(Clock && Sample && FMath::IsFinite(Director.PacingWindowSeconds)
        && Director.PacingWindowSeconds >= Sample->IntervalSeconds && Sample->IntervalSeconds > 0.,
        TEXT("Mythic Director needs a positive Clock interval within the pacing window."))) return;

    State = FMythicDirectorPacing::MakeInitialState(Director.Pacing);
    LastSample = Clock->GetWorldTime();
    SampleHandle = Clock->RegisterCadence(Director.PacingCadenceId, TOptional<uint32>{},
        FSimpleDelegate::CreateUObject(this, &ThisClass::SampleAndStep));
    ensureMsgf(SampleHandle, TEXT("Clock rejected the Director pacing cadence."));
}

void UMythicPacingDirectorSubsystem::Deinitialize() {
    if (Clock && SampleHandle) Clock->Cancel(SampleHandle);
    SampleHandle = 0;
    ClearParty();
    Clock = nullptr;
    Super::Deinitialize();
}

const FMythicDirectorConfig &UMythicPacingDirectorSubsystem::GetConfig() const {
    return UMythicDirectorSettings::Get().Pacing;
}

void UMythicPacingDirectorSubsystem::SampleAndStep() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicDirector_Pacing);
    const double Now = Clock->GetWorldTime();
    if (Now < LastSample) {
        ClearParty();
        State = FMythicDirectorPacing::MakeInitialState(GetConfig());
    }
    const float Elapsed = static_cast<float>(FMath::Max(0., Now - LastSample));
    LastSample = Now;
    LastInputs = GatherInputs(Now, Elapsed);
    State = FMythicDirectorPacing::Step(LastInputs, GetConfig(), State, Elapsed);
}

FMythicDirectorInputs UMythicPacingDirectorSubsystem::GatherInputs(double Now, float DeltaSeconds) {
    FMythicDirectorInputs In;
    const float WindowSeconds = UMythicDirectorSettings::Get().PacingWindowSeconds;
    const double WindowStart = Now - WindowSeconds;
    DownTimestamps.RemoveAllSwap([WindowStart](double T) { return T < WindowStart; }, EAllowShrinking::No);
    KillTimestamps.RemoveAllSwap([WindowStart](double T) { return T < WindowStart; }, EAllowShrinking::No);

    float SumHealth = 0.f;
    float SampleDamageFrac = 0.f;
    bool bAnyDownedNow = false;
    int32 PartyCount = 0;
    if (const auto *Game = GetWorld()->GetGameState()) {
        Party.Reserve(Game->PlayerArray.Num());
        for (const APlayerState *Player : Game->PlayerArray) {
            if (!IsValid(Player) || Player->IsInactive() || Player->IsOnlyASpectator() || Player->IsABot()) continue;
            APawn *Pawn = Player->GetPawn();
            if (!IsValid(Pawn)) continue;
            auto *Life = UMythicLifeComponent::FindHealthComponent(Pawn);
            if (!IsValid(Life)) continue;
            auto *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Pawn);

            // The usual roster stays in order. Only a join, departure or respawn searches the remaining slots.
            int32 Index = PartyCount;
            while (Index < Party.Num() && Party[Index].Pawn.Get() != Pawn) ++Index;
            if (Index == Party.Num()) Party.AddDefaulted();
            if (Index != PartyCount) Party.Swap(Index, PartyCount);
            FMember &Member = Party[PartyCount++];
            const float Health = FMath::Clamp(Life->GetHealthNormalized(), 0.f, 1.f);
            if (Member.Pawn.Get() != Pawn || Member.Life.Get() != Life || Member.ASC.Get() != ASC) {
                Member.Unbind();
                Member.Pawn = Pawn;
                Member.Life = Life;
                Member.ASC = ASC;
                Member.PreviousHealth = Health;
                Member.Downed = Life->OnDownedNative.AddUObject(this, &ThisClass::HandlePlayerDowned);
                if (ASC) {
                    Member.Kill = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_KILL)
                        .AddUObject(this, &ThisClass::HandleKillEvent);
                }
            }

            SampleDamageFrac += FMath::Max(0.f, Member.PreviousHealth - Health);
            Member.PreviousHealth = Health;
            SumHealth += Health;
            bAnyDownedNow |= Life->IsDowned();
        }
    }
    for (int32 Index = PartyCount; Index < Party.Num(); ++Index) Party[Index].Unbind();
    Party.SetNum(PartyCount, EAllowShrinking::No);

    In.AvgPartyHealthPct = PartyCount > 0 ? (SumHealth / PartyCount) : 1.0f;

    const float FracThisSample = PartyCount > 0 ? (SampleDamageFrac / PartyCount) : 0.0f;
    const float Decay = FMath::Exp(-DeltaSeconds / WindowSeconds);
    DamageAccumNorm = DamageAccumNorm * Decay + FracThisSample;
    In.RecentDamageTakenNorm = DamageAccumNorm;

    if (FracThisSample > KINDA_SMALL_NUMBER || bAnyDownedNow) {
        LastThreatTime = Now;
    }
    In.TimeSinceLastThreat = LastThreatTime.IsSet()
        ? static_cast<float>(FMath::Max(0.0, Now - LastThreatTime.GetValue())) : TNumericLimits<float>::Max();

    In.DownsInWindow = DownTimestamps.Num();
    In.KillsPerSec = KillTimestamps.Num() / WindowSeconds;

    return In;
}

void UMythicPacingDirectorSubsystem::FMember::Unbind() {
    if (auto *Component = Life.Get()) Component->OnDownedNative.Remove(Downed);
    if (auto *AbilitySystem = ASC.Get()) {
        if (auto *Event = AbilitySystem->GenericGameplayEventCallbacks.Find(GAS_EVENT_KILL)) Event->Remove(Kill);
    }
    Downed.Reset();
    Kill.Reset();
}

void UMythicPacingDirectorSubsystem::ClearParty() {
    for (auto &Member : Party) Member.Unbind();
    Party.Reset();
    DownTimestamps.Reset();
    KillTimestamps.Reset();
    LastThreatTime.Reset();
    DamageAccumNorm = 0.f;
}

void UMythicPacingDirectorSubsystem::HandlePlayerDowned(AActor *) {
    const double Now = Clock->GetWorldTime();
    DownTimestamps.Add(Now);
    LastThreatTime = Now;
}

void UMythicPacingDirectorSubsystem::HandleKillEvent(const FGameplayEventData *) {
    KillTimestamps.Add(Clock->GetWorldTime());
}
