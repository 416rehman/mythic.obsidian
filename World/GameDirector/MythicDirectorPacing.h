
#pragma once

#include "CoreMinimal.h"
#include "MythicDirectorPacing.generated.h"

UENUM(BlueprintType)
enum class EMythicDirectorPhase : uint8 {
    BuildUp,
    Peak,
    SustainPeak,
    Relax,
    Rest
};

USTRUCT(BlueprintType)
struct FMythicDirectorInputs {
    GENERATED_BODY()

    /** Party damage taken over the recent window, normalized to party max-health (0 = untouched; ~1 = a full party-worth of HP lost). */
    UPROPERTY(BlueprintReadWrite, Category = "Director")
    float RecentDamageTakenNorm = 0.0f;

    /** Co-op "downs" (incapacitations) counted within the recent window. */
    UPROPERTY(BlueprintReadWrite, Category = "Director")
    int32 DownsInWindow = 0;

    /** Party kills per second over the recent window (combat throughput / how fast enemies are being cleared). */
    UPROPERTY(BlueprintReadWrite, Category = "Director")
    float KillsPerSec = 0.0f;

    /** Seconds since the party last took damage / was downed (the "is anything happening?" idle detector). */
    UPROPERTY(BlueprintReadWrite, Category = "Director")
    float TimeSinceLastThreat = 0.0f;

    /** Mean normalized party health [0,1] (1 = full party health). */
    UPROPERTY(BlueprintReadWrite, Category = "Director")
    float AvgPartyHealthPct = 1.0f;
};

USTRUCT(BlueprintType)
struct FMythicDirectorConfig {
    GENERATED_BODY()

    /** Nonnegative damage weight in the intensity average. Raise to react more to recent injuries or lower to favour kills and downs. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Intensity", meta = (ClampMin = "0.0"))
    float DamageWeight = 0.f;

    /** Nonnegative kill weight in the intensity average. Raise to react more to kills or lower to favour damage and downs. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Intensity", meta = (ClampMin = "0.0"))
    float KillsWeight = 0.f;

    /** Nonnegative downed-player weight in the intensity average. Raise for stronger reactions to downs or lower to favour other signals. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Intensity", meta = (ClampMin = "0.0"))
    float DownsWeight = 0.f;

    /** Kills per second for a full kill signal, at least 0.01. Raise to require more kills for peak pressure or lower to reach it sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Intensity", meta = (ClampMin = "0.01"))
    float KillsPerSecReference = 0.f;

    /** Players downed in one window for full pressure, at least one. Raise for slower growth or lower for a faster response. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Intensity", meta = (ClampMin = "1"))
    int32 DownsReference = 0;

    /** Intensity fraction from zero to one that starts a peak. Raise to require heavier combat or lower for earlier peaks. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Thresholds", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float HighIntensityThreshold = 0.f;

    /** Calm intensity fraction from zero to one, below the high threshold. Raise to ease pressure sooner or lower to require a quieter fight. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Thresholds", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float LowIntensityThreshold = 0.f;

    /** Average party health fraction from zero to one that calls for relief. Raise for earlier relief or lower to sustain danger longer. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Thresholds", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float LowHealthPct = 0.f;

    /** Average health fraction from zero to one needed to leave rest. Raise for a longer recovery or lower to resume encounters sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Thresholds", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float RecoveredHealthPct = 0.f;

    /** Downs per sample window that end a sustained peak, at least one. Raise for later relief or lower to react earlier. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Thresholds", meta = (ClampMin = "1"))
    int32 DownsForcingRelax = 0;

    /** Seconds without a threat before pressure can ease, zero or more. Raise to sustain peaks or lower for earlier relief. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Thresholds", meta = (ClampMin = "0.0"))
    float ThreatIdleForRelax = 0.f;

    /** Nonnegative encounter multiplier during relief and rest. Raise for busier recovery or lower for fewer encounters. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Multiplier", meta = (ClampMin = "0.0"))
    float MinSpawnIntensityMultiplier = 0.f;

    /** Encounter multiplier at peak, at least the resting multiplier. Raise for more encounters or lower for quieter peaks. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Multiplier", meta = (ClampMin = "0.0"))
    float MaxSpawnIntensityMultiplier = 0.f;

    /** Nonnegative multiplier gain per second. Raise for a faster ramp to the peak or lower for a gentler change. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Multiplier", meta = (ClampMin = "0.0"))
    float MultiplierRisePerSec = 0.f;

    /** Nonnegative multiplier reduction per second. Raise for faster relief or lower for a longer taper. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Multiplier", meta = (ClampMin = "0.0"))
    float MultiplierFallPerSec = 0.f;

    /** Seconds before a quiet build reaches peak intensity, zero or more. Raise for more preparation or lower for quicker encounters. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Dwell", meta = (ClampMin = "0.0"))
    float BuildUpDuration = 0.f;

    /** Seconds guaranteed at peak intensity, zero or more. Raise for longer peaks or lower to allow earlier relief. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Dwell", meta = (ClampMin = "0.0"))
    float MinPeakDuration = 0.f;

    /** Maximum seconds at a sustained peak, zero or more. Raise for longer fights or lower to force relief sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Dwell", meta = (ClampMin = "0.0"))
    float SustainPeakMax = 0.f;

    /** Seconds spent easing pressure before rest, zero or more. Raise to prolong the transition or lower to begin rest sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Dwell", meta = (ClampMin = "0.0"))
    float RelaxDuration = 0.f;

    /** Minimum rest in seconds before a recovered party can face pressure again, zero or more. Raise for longer breaks or lower for more frequent peaks. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Director|Dwell", meta = (ClampMin = "0.0"))
    float RestDuration = 0.f;
};

USTRUCT(BlueprintType)
struct FMythicDirectorState {
    GENERATED_BODY()

    /** Current pacing phase. */
    UPROPERTY(BlueprintReadOnly, Category = "Director")
    EMythicDirectorPhase Phase = EMythicDirectorPhase::BuildUp;

    /** The multiplier consumers (EncounterDirector spawn probability, PopulationSpawner budget, …) read. Always within [Min,Max]. */
    UPROPERTY(BlueprintReadOnly, Category = "Director")
    float SpawnIntensityMultiplier = 1.0f;

    /** Seconds spent in the current phase (reset to 0 on every phase change). */
    UPROPERTY(BlueprintReadOnly, Category = "Director")
    float TimeInPhase = 0.0f;
};

struct FMythicDirectorPacing {
    static float ComputeIntensity(const FMythicDirectorInputs& In, const FMythicDirectorConfig& Cfg) {
        const float WSum = FMath::Max(KINDA_SMALL_NUMBER, Cfg.DamageWeight + Cfg.KillsWeight + Cfg.DownsWeight);
        const float DamageTerm = FMath::Clamp(In.RecentDamageTakenNorm, 0.0f, 1.0f);
        const float KillsTerm  = FMath::Clamp(In.KillsPerSec / FMath::Max(0.01f, Cfg.KillsPerSecReference), 0.0f, 1.0f);
        const float DownsTerm  = FMath::Clamp(static_cast<float>(In.DownsInWindow) / FMath::Max(1.0f, static_cast<float>(Cfg.DownsReference)), 0.0f, 1.0f);
        const float Blended = (Cfg.DamageWeight * DamageTerm + Cfg.KillsWeight * KillsTerm + Cfg.DownsWeight * DownsTerm) / WSum;
        return FMath::Clamp(Blended, 0.0f, 1.0f);
    }

    static float PhaseTargetMultiplier(EMythicDirectorPhase Phase, const FMythicDirectorConfig& Cfg) {
        switch (Phase) {
            case EMythicDirectorPhase::BuildUp:
            case EMythicDirectorPhase::Peak:
            case EMythicDirectorPhase::SustainPeak:
                return Cfg.MaxSpawnIntensityMultiplier;
            case EMythicDirectorPhase::Relax:
            case EMythicDirectorPhase::Rest:
            default:
                return Cfg.MinSpawnIntensityMultiplier;
        }
    }

    static FMythicDirectorState Step(const FMythicDirectorInputs& In, const FMythicDirectorConfig& Cfg,
                                     const FMythicDirectorState& Prev, float DeltaSeconds) {
        const float Dt = FMath::Max(0.0f, DeltaSeconds);

        const float Intensity = ComputeIntensity(In, Cfg);
        const bool bExhausted  = (In.AvgPartyHealthPct <= Cfg.LowHealthPct) || (In.DownsInWindow >= Cfg.DownsForcingRelax);
        const bool bCombatHot  = Intensity >= Cfg.HighIntensityThreshold;
        const bool bCombatCalm = (Intensity <= Cfg.LowIntensityThreshold) || (In.TimeSinceLastThreat >= Cfg.ThreatIdleForRelax);
        const bool bRecovered  = In.AvgPartyHealthPct >= Cfg.RecoveredHealthPct;

        FMythicDirectorState Next = Prev;
        Next.TimeInPhase = Prev.TimeInPhase + Dt;

        auto EnterPhase = [&Next](EMythicDirectorPhase NewPhase) {
            Next.Phase = NewPhase;
            Next.TimeInPhase = 0.0f;
        };

        switch (Prev.Phase) {
            case EMythicDirectorPhase::BuildUp:
                if (bCombatHot || Next.TimeInPhase >= Cfg.BuildUpDuration) {
                    EnterPhase(EMythicDirectorPhase::Peak);
                }
                break;
            case EMythicDirectorPhase::Peak:
                if (Next.TimeInPhase >= Cfg.MinPeakDuration) {
                    EnterPhase(EMythicDirectorPhase::SustainPeak);
                }
                break;
            case EMythicDirectorPhase::SustainPeak:
                if (bExhausted || bCombatCalm || Next.TimeInPhase >= Cfg.SustainPeakMax) {
                    EnterPhase(EMythicDirectorPhase::Relax);
                }
                break;
            case EMythicDirectorPhase::Relax:
                if (Next.TimeInPhase >= Cfg.RelaxDuration) {
                    EnterPhase(EMythicDirectorPhase::Rest);
                }
                break;
            case EMythicDirectorPhase::Rest:
                if (Next.TimeInPhase >= Cfg.RestDuration && bRecovered) {
                    EnterPhase(EMythicDirectorPhase::BuildUp);
                }
                break;
            default:
                break;
        }

        const float MinM = FMath::Min(Cfg.MinSpawnIntensityMultiplier, Cfg.MaxSpawnIntensityMultiplier);
        const float MaxM = FMath::Max(Cfg.MinSpawnIntensityMultiplier, Cfg.MaxSpawnIntensityMultiplier);
        const float Target = FMath::Clamp(PhaseTargetMultiplier(Next.Phase, Cfg), MinM, MaxM);
        float M = Prev.SpawnIntensityMultiplier;
        if (M < Target) {
            M = FMath::Min(Target, M + FMath::Max(0.0f, Cfg.MultiplierRisePerSec) * Dt);
        } else if (M > Target) {
            M = FMath::Max(Target, M - FMath::Max(0.0f, Cfg.MultiplierFallPerSec) * Dt);
        }
        Next.SpawnIntensityMultiplier = FMath::Clamp(M, MinM, MaxM);

        return Next;
    }

    static FMythicDirectorState MakeInitialState(const FMythicDirectorConfig& Cfg) {
        const float MinM = FMath::Min(Cfg.MinSpawnIntensityMultiplier, Cfg.MaxSpawnIntensityMultiplier);
        const float MaxM = FMath::Max(Cfg.MinSpawnIntensityMultiplier, Cfg.MaxSpawnIntensityMultiplier);
        FMythicDirectorState S;
        S.Phase = EMythicDirectorPhase::BuildUp;
        S.SpawnIntensityMultiplier = FMath::Clamp(1.0f, MinM, MaxM);
        S.TimeInPhase = 0.0f;
        return S;
    }
};
