#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineBaseTypes.h"
#include "World/EnvironmentController/EnvironmentTypes.h"
#include "MythicClockSettings.generated.h"

USTRUCT()
struct FMythicCadence {
    GENERATED_BODY()

    /** Unique job name. Use the same name for every registration sharing a schedule and budget. */
    UPROPERTY(EditAnywhere, Category = "Schedule")
    FName Id;

    /** Seconds between runs, above zero. Grounding uses real seconds and gameplay uses world seconds. Raise it to run the job less often or lower it for faster responses. */
    UPROPERTY(EditAnywhere, Category = "Schedule", meta = (Units = "s", ClampMin = "0"))
    double IntervalSeconds = 0.0;

    /** Runs per frame (microseconds for admission) on a solo or listen server, at least one. Raise for shorter queues or lower to reserve time for rendering. */
    UPROPERTY(EditAnywhere, Category = "Schedule", meta = (ClampMin = "1"))
    int32 HostBudget = 1;

    /** Runs per frame (microseconds for admission) on a dedicated server, at least one. Raise to drain a busy queue sooner or lower to limit simulation spikes. */
    UPROPERTY(EditAnywhere, Category = "Schedule", meta = (ClampMin = "1"))
    int32 ServerBudget = 1;

    /** Runs per frame (microseconds for admission) on a remote client, at least one. Raise for quicker presentation or lower to smooth out frames. */
    UPROPERTY(EditAnywhere, Category = "Schedule", meta = (ClampMin = "1"))
    int32 ClientBudget = 1;

    int32 BudgetFor(ENetMode Mode) const {
        return Mode == NM_Client ? ClientBudget : Mode == NM_DedicatedServer ? ServerBudget : HostBudget;
    }
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Clock"))
class MYTHIC_API UMythicClockSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static constexpr int32 SeasonCount = static_cast<int32>(ESeason::Winter) + 1;

    virtual FName GetCategoryName() const override { return FName("Game"); }

    /** World seconds per full calendar day, above zero. Raise it for longer journeys between sunsets or lower it to speed up schedules, seasons and the sky. */
    UPROPERTY(Config, EditAnywhere, Category = "Calendar", meta = (Units = "s", ClampMin = "1"))
    double DayLengthSeconds;

    /** Nonnegative calendar offset at world second zero. Advance it for a later starting hour or season, or reduce it to start closer to the first spring midnight. */
    UPROPERTY(Config, EditAnywhere, Category = "Calendar")
    FTimespan CalendarStart;

    /** Calendar days per season, from 1 to 28. Raise it for longer seasonal weather and encounter windows or lower it to turn the year faster. */
    UPROPERTY(Config, EditAnywhere, Category = "Calendar", meta = (ClampMin = "1", ClampMax = "28"))
    int32 DaysPerSeason;

    /** Calendar days per lunar cycle, at least one. Raise it to keep similar moonlight for more nights or lower it for faster changes in sky and HUD. */
    UPROPERTY(Config, EditAnywhere, Category = "Calendar", meta = (ClampMin = "1"))
    int32 MoonCycleDays;

    /** Minimum and maximum sky absorption scale, nonnegative. Raise for a stronger daily tint, lower for a clearer sky. Only affects rendered atmosphere. */
    UPROPERTY(Config, EditAnywhere, Category = "Sky", meta = (ClampMin = "0"))
    FVector2D SkyAbsorptionRange;

    /** Moon pitch in degrees, from -90 at the zenith to 0 at the horizon. Raise for longer shadows or lower for more overhead moonlight. */
    UPROPERTY(Config, EditAnywhere, Category = "Sky", meta = (ClampMin = "-90", ClampMax = "0", Units = "deg"))
    float MoonPitch;

    /** First morning hour, from midnight up to Day Hour. Raise it to extend night visibility penalties or lower it for earlier daylight on the HUD and in AI. */
    UPROPERTY(Config, EditAnywhere, Category = "Day phases", meta = (ClampMin = "0", ClampMax = "23"))
    int32 DawnHour;

    /** First afternoon hour, after Dawn Hour and before Dusk Hour. Raise it to keep morning encounters and hazards active longer or lower it for an earlier afternoon. */
    UPROPERTY(Config, EditAnywhere, Category = "Day phases", meta = (ClampMin = "0", ClampMax = "23"))
    int32 DayHour;

    /** First evening hour, after Day Hour and before Night Hour. Raise it to delay dusk hazards and lighting changes or lower it for an earlier evening. */
    UPROPERTY(Config, EditAnywhere, Category = "Day phases", meta = (ClampMin = "0", ClampMax = "23"))
    int32 DuskHour;

    /** First night hour, after Dusk Hour and before midnight. Raise it to keep daylight sight and encounters longer or lower it for earlier darkness. */
    UPROPERTY(Config, EditAnywhere, Category = "Day phases", meta = (ClampMin = "0", ClampMax = "23"))
    int32 NightHour;

    /** Seconds of deeds used for faction relations, above zero. Raise to remember older fights and trades or lower for quicker diplomacy changes. */
    UPROPERTY(Config, EditAnywhere, Category = "Memory", meta = (Units = "s", ClampMin = "0"))
    double DiplomacyWindowSeconds;

    /** Seconds of significant events used for ideology drift, above zero. Raise for a longer memory or lower to favour recent deeds. */
    UPROPERTY(Config, EditAnywhere, Category = "Memory", meta = (Units = "s", ClampMin = "0"))
    double IdeologyWindowSeconds;

    /** Seconds of local events available to NPC beliefs, above zero. Raise to retain older reports or lower to forget them sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Memory", meta = (Units = "s", ClampMin = "0"))
    double BeliefWindowSeconds;

    /** World seconds everyone must remain asleep before a skip, zero or more. Raise for more time to get up or lower for faster shared nights. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule", meta = (Units = "s", ClampMin = "0"))
    double SleepSettleSeconds;

    /** Client clock error in seconds that starts a reset. Zero disables resets. Raise to tolerate jitter or lower to follow changes sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Network", meta = (Units = "s", ClampMin = "0"))
    double ServerTimeSnapThresholdSeconds;

    /** Number of recent server time samples kept for filtering on clients, from 1 to 32. Raise to reject longer jitter bursts or lower for faster adaptation. */
    UPROPERTY(Config, EditAnywhere, Category = "Network", meta = (ClampMin = "1", ClampMax = "32"))
    int32 ServerTimeFilterWindowSize;

    /** Maximum one-way lag correction applied to replicated server time samples on clients, nonnegative. Raise on higher-latency networks or lower to cap latency extrapolation. */
    UPROPERTY(Config, EditAnywhere, Category = "Network", meta = (Units = "s", ClampMin = "0"))
    double ServerTimeMaxLagCompensationSeconds;

    /** Client frames that must agree before a clock reset, from 1 to 16. Raise to resist burst delays or lower to follow changes sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Network", meta = (ClampMin = "1", ClampMax = "16"))
    int32 ServerTimeSnapConfirmSamples = 3;

    /** Name of the cadence used for weather transitions. Select a faster schedule for finer updates or a slower schedule to reduce simulation work. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName WeatherCadenceId;

    /** Selects the fixed World Simulation step. A shorter interval runs more steps per world day. The host and
     *  server budgets cap both catch-up steps per frame and outstanding worker steps. Clients only present results. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName SimulationCadenceId;

    /** Streaming and floor checks for joining players. The interval uses real seconds and budgets count players per pass. Lower the interval or raise the budgets to shorten queues. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName GroundingCadenceId;

    /** Schedules NPC scoring in world seconds. Lower intervals update ranks sooner. Higher authority budgets allow more microseconds of admission work per frame. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName AdmissionCadenceId;

    /** Time in world seconds between NPC combat decisions. Shorter intervals react sooner and score targets more often. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName NpcCombatCadenceId;

    /** Cadence row naming the minimum rearm interval and per-frame budget for farm plots, hives and pens. Lower the interval for finer production updates or raise it to reduce farm scheduling work. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName FarmingCadenceId;

    /** Cadence row scheduling authority avenger retaliation checks in world seconds. Lower for faster retaliation or raise to space out avenger evaluations. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName AvengerPursuitCadenceId;

    /** Cadence row scheduling authority bounty hunter evaluations in world seconds. Lower for more responsive bounty dispatch or raise to throttle pursuit checks. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName BountyPursuitCadenceId;

    /** Cadence row scheduling authority vendetta evaluations in world seconds. Lower for quicker vendetta progression or raise to lower evaluation overhead. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName VendettaPursuitCadenceId;

    /** Cadence row scheduling authority apex hunt evaluations in world seconds. Lower to refresh hunt offers sooner or raise to check less frequently. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName ApexHuntCadenceId;

    /** Cadence row scheduling authority regional pressure updates in world seconds. Lower for faster pressure response or raise to reduce periodic checks. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName RegionalPressureCadenceId;

    /** Cadence row scheduling authority camp event checks in world seconds. Lower for more frequent camp checks or raise to reduce camp evaluations. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName CampEventsCadenceId;

    /** Cadence row scheduling authority encounter director evaluations in world seconds. Lower for tighter encounter pacing or raise to lighten server ticks. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName EncounterEvaluationCadenceId;

    /** Cadence row scheduling authority crime queue drains in world seconds. Lower to apply notoriety sooner or raise to batch more crimes per drain. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName CrimeDrainCadenceId;

    /** Cadence row scheduling authority emergent quest expiration and cleanup in world seconds. Lower to retire stale quests faster or raise to run cleanup less often. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName EmergentQuestCleanupCadenceId;

    /** Cadence row scheduling authority designer spawner condition checks in world seconds. Lower for quicker spawn reactions or raise to reduce spawner evaluations. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName DesignerSpawnerCadenceId;

    /** Cadence row scheduling camaraderie and region danger player feedback sampling in world seconds. Lower for snappier HUD updates or raise to reduce server sampling. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName PlayerFeedbackCadenceId;

    /** Cadence row gating the Mass NPC schedule transition processor in world seconds. Lower for finer schedule transitions or raise to save Mass CPU time. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName ScheduleTransitionCadenceId;

    /** Clock cadence for habitat pressure and group alarm. A shorter interval in seconds lets packs respond sooner and increases Mass work. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName NpcEcologyCadenceId;

    /** Cadence row gating the Mass population spawner processor in world seconds. Lower for faster NPC backfill or raise to reduce spawn evaluations. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName PopulationSpawnerCadenceId;

    /** Cadence row gating the Mass territory patrol spawner processor in world seconds. Lower for quicker patrol replenishment or raise to reduce patrol checks. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName TerritoryPatrolSpawnerCadenceId;

    /** Cadence row gating the Mass traveler route processor minimum step interval in world seconds. Lower for finer traveler movement or raise to batch longer steps. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName TravelerRouteCadenceId;

    /** World clock cadence for habitat scans. Shorter intervals find new homes sooner. Longer intervals spread out population work. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName HabitatCadenceId;

    /** Cadence row gating the Mass group spawner processor in world seconds. Lower for quicker group spawns or raise to reduce spawn evaluations. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName GroupSpawnerCadenceId;

    /** Cadence row gating the Mass traveler spawner processor in world seconds. Lower for faster traveler generation or raise to space out traveler spawns. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName TravelerSpawnerCadenceId;

    /** Cadence row polling active co-op revive channels in world seconds and authority budget per frame. Lower for finer progress updates or raise to reduce channel checks. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName ReviveChannelCadenceId;

    /** Cadence row that looks for players who walk into a secret, a landmark or a quest location. Lower it to catch fast riders in small areas, or raise it to reduce server checks. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName AreaCadenceId;

    /** Cadence row that closes the gaps which NPCs leave in memory when they go away or change. Lower it to keep crowds packed tightly, or raise it to save time on servers and players' machines. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName StorageCadenceId;

    /** Cadence row that lets people pass on news to somebody they know in the same place, near players or not. Its budget is how many people speak per step. Lower the interval or raise the budget to carry news through a town sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName NewsCadenceId;

    /** Cadence row that lets the people of towns settle, have children, age, starve, move away and answer a conquest, near players or not. Its budget is how many people this happens to per step. Lower the interval or raise the budget to fill or empty towns sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule")
    FName TownLifeCadenceId;

    /** Recurring work. Each row sets the interval in world seconds and per-frame allowances by network role. */
    UPROPERTY(Config, EditAnywhere, Category = "Schedule", meta = (TitleProperty = "Id"))
    TArray<FMythicCadence> Cadences;

    /** Curve points in fractions of one day. X is elapsed server time and Y is world time. Increase Y for faster simulation up to that point. Both axes must rise from zero to one. */
    UPROPERTY(Config, EditAnywhere, Category = "Calendar")
    TArray<FVector2D> RateCurve;

    int32 FindCadence(FName Id) const {
        return Cadences.IndexOfByPredicate([Id](const FMythicCadence &Row) { return Row.Id == Id; });
    }

    const FMythicCadence *GetCadence(FName Id) const {
        const int32 Index = FindCadence(Id);
        return Cadences.IsValidIndex(Index) ? &Cadences[Index] : nullptr;
    }

    double CadenceInterval(FName Id) const {
        const auto *Row = GetCadence(Id);
        return Row ? Row->IntervalSeconds : 0.0;
    }

    const FMythicCadence *AdmissionCadence() const { return GetCadence(AdmissionCadenceId); }
    const FMythicCadence *NpcCombatCadence() const { return GetCadence(NpcCombatCadenceId); }
    const FMythicCadence *SimulationCadence() const { return GetCadence(SimulationCadenceId); }
    double NpcEcologyInterval() const { return CadenceInterval(NpcEcologyCadenceId); }

    double SimulationInterval() const {
        const auto *Row = SimulationCadence();
        return Row ? Row->IntervalSeconds : 0.;
    }

    bool HasValidRateCurve() const {
        if (RateCurve.Num() < 2 || RateCurve[0] != FVector2D::ZeroVector || RateCurve.Last() != FVector2D::UnitVector) {
            return false;
        }
        for (int32 Index = 1; Index < RateCurve.Num(); ++Index) {
            if (!(RateCurve[Index].X > RateCurve[Index - 1].X && RateCurve[Index].Y > RateCurve[Index - 1].Y)) {
                return false;
            }
        }
        return true;
    }

    double ConvertSeconds(double Seconds, bool bToServer) const {
        // A straight curve is the common case and preserves the full precision of Unreal's clock.
        if (RateCurve.Num() <= 2 || Seconds <= 0.0 || DayLengthSeconds <= 0.0) {
            return Seconds;
        }
        const double Elapsed = FMath::Fmod(Seconds, DayLengthSeconds);
        const double Fraction = Elapsed / DayLengthSeconds;
        const int32 From = bToServer ? 1 : 0;
        const int32 To = 1 - From;
        for (int32 Index = 1; Index < RateCurve.Num(); ++Index) {
            const FVector2D &End = RateCurve[Index];
            if (Fraction <= End[From]) {
                const FVector2D &Start = RateCurve[Index - 1];
                const double Alpha = (Fraction - Start[From]) / (End[From] - Start[From]);
                return Seconds - Elapsed + FMath::Lerp(Start[To], End[To], Alpha) * DayLengthSeconds;
            }
        }
        return Seconds;
    }

    FTimespan GetTimespan(double WorldTime) const {
        if (!FMath::IsFinite(WorldTime) || WorldTime <= 0.0 || !(DayLengthSeconds > 0.0)) {
            return CalendarStart;
        }
        const double Days = WorldTime / DayLengthSeconds;
        if (Days >= (FTimespan::MaxValue() - CalendarStart).GetTotalDays()) {
            return FTimespan::MaxValue();
        }
        return CalendarStart + FTimespan::FromDays(Days);
    }

    float GetGameHour(double WorldTime) const {
        const int64 Ticks = GetTimespan(WorldTime).GetTicks() % ETimespan::TicksPerDay;
        return static_cast<float>(static_cast<double>(Ticks) / ETimespan::TicksPerHour);
    }

    float GetDayFactor(double WorldTime) const {
        const double Day = GetTimespan(WorldTime).GetTicks() % ETimespan::TicksPerDay / static_cast<double>(ETimespan::TicksPerDay);
        return static_cast<float>((1.0 - FMath::Cos(UE_TWO_PI * Day)) * 0.5);
    }

    EDayTime GetDayPhase(float Hour) const {
        if (Hour < DawnHour || Hour >= NightHour) {
            return Night;
        }
        return Hour < DayHour ? Morning : Hour < DuskHour ? Afternoon : Evening;
    }

    FTimespan GetSeasonLength() const {
        return FTimespan::FromDays(FMath::Max(1, DaysPerSeason));
    }

    static ESeason SeasonAt(double ElapsedSeconds, double SeasonSeconds) {
        return static_cast<ESeason>(FMath::FloorToInt64(ElapsedSeconds / SeasonSeconds) % SeasonCount);
    }

    ESeason GetSeason(FTimespan Calendar) const {
        return SeasonAt(Calendar.GetTotalSeconds(), GetSeasonLength().GetTotalSeconds());
    }

    float GetMoonPhase(FTimespan Calendar) const {
        return static_cast<float>(FMath::Frac(Calendar.GetTotalDays() / FMath::Max(1, MoonCycleDays)));
    }

    // The date API uses one month per season. Limit the day to a valid date even in February.
    FDateTime GetDateTime(FTimespan Calendar) const {
        const int32 Length = FMath::Max(1, DaysPerSeason);
        const int32 Year = FMath::Min(1 + Calendar.GetDays() / Length / SeasonCount, FDateTime::MaxValue().GetYear());
        const int32 Month = 1 + static_cast<int32>(GetSeason(Calendar));
        const int32 Day = FMath::Min(1 + Calendar.GetDays() % Length, FDateTime::DaysInMonth(Year, Month));
        return FDateTime(Year, Month, Day, Calendar.GetHours(), Calendar.GetMinutes(), Calendar.GetSeconds());
    }
};
