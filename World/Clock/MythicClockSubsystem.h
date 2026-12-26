#pragma once

#include "CoreMinimal.h"
#include "Misc/TVariant.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/EnvironmentController/EnvironmentTypes.h"
#include "MythicClockSubsystem.generated.h"

class AMythicPlayerState;
class APawn;
class APlayerState;
class UMythicClockSettings;
class FMythicSkillActions;
struct FGameplayTag;

USTRUCT()
struct FMythicClockAnchor {
    GENERATED_BODY()

    UPROPERTY()
    double Epoch = 0.0;

    UPROPERTY()
    bool bPaused = false;
};

UCLASS()
class MYTHIC_API UMythicClockSubsystem : public UWorldSubsystem {
    GENERATED_BODY()

public:
    DECLARE_MULTICAST_DELEGATE_TwoParams(FHourChanged, int32, int32);
    DECLARE_MULTICAST_DELEGATE_TwoParams(FPhaseChanged, EDayTime, EDayTime);
    DECLARE_MULTICAST_DELEGATE_TwoParams(FSeasonChanged, ESeason, ESeason);
    DECLARE_MULTICAST_DELEGATE_TwoParams(FCalendarChanged, FTimespan, FTimespan);

    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;

    /** Synchronized play time in seconds. Moving the calendar cannot reset a paid action. */
    static double ServerSeconds(const UWorld &World);
    static double Now(const UWorld &World);
    double GetWorldTime() const;
    FTimespan GetTimespan() const;
    float GetGameHour() const;
    float GetDayFactor() const;
    EDayTime GetDayPhase() const;
    ESeason GetSeason() const;

    bool IsPaused() const { return Anchor.bPaused; }
    void SetPaused(bool bPaused);
    void SetTimespan(FTimespan Calendar);
    void Restore(double WorldTime, bool bPaused = false);
    void ReceiveAnchor(const FMythicClockAnchor &Replicated);

    int32 NextLightHour() const;
    bool SleepUntil(AMythicPlayerState &Player, int32 WakeHour);
    void Wake(AMythicPlayerState &Player);
    void SleepRosterChanged();

    struct FSleepWindow {
        explicit FSleepWindow(double FirstWake) : Until(FirstWake) {}

        double Until;
        AMythicPlayerState *Interrupted = nullptr;
        FSimpleDelegate OnArrival;

        void InterruptAt(double Time, AMythicPlayerState &Player, FSimpleDelegate Arrive);
    };
    DECLARE_MULTICAST_DELEGATE_OneParam(FBeforeSleepSkip, FSleepWindow &);
    FBeforeSleepSkip OnBeforeSleepSkip;

    FHourChanged OnHourChanged;
    FPhaseChanged OnDayPhaseChanged;
    FSeasonChanged OnSeasonChanged;
    FCalendarChanged OnCalendarChanged;

    DECLARE_MULTICAST_DELEGATE_TwoParams(FGroundingDue, double, int32);
    FGroundingDue OnGroundingDue;

    TSharedRef<FMythicSkillActions> SkillActions();
    uint64 ScheduleAt(double WorldTime, FSimpleDelegate Callback);
    uint64 RegisterCadence(FName Id, TOptional<uint32> Seed, FSimpleDelegate Callback);
    /** Return the steps accepted by the authority worker. Unaccepted deadlines retain their original order. */
    DECLARE_DELEGATE_RetVal_OneParam(int32, FCountedSteps, int32);
    uint64 RegisterCadence(FName Id, double FirstDue, FCountedSteps Callback);
    void Cancel(uint64 Handle);
    static void CancelHandle(const UWorld *World, uint64 &Handle);
    static uint64 RegisterWorldCadence(const UWorld *World, FName CadenceId, TOptional<uint32> Seed, FSimpleDelegate Callback);
    /** True when something that last ran at LastRunTime runs again in this frame. */
    static bool IsCadenceDue(const UWorld &World, FName CadenceId, double LastRunTime);
    static bool TryStepCadence(const UWorld *World, FName CadenceId, double &InOutLastRunTime,
                               double *OutNow = nullptr, float *OutElapsed = nullptr, double MinInterval = 0.0);

private:
    TSharedPtr<FMythicSkillActions> SkillSchedule;
    double NextGroundingPass = 0.;
    using FCallback = TVariant<FSimpleDelegate, FCountedSteps>;
    struct FDeadline {
        double At;
        uint64 Handle;
        int32 Cadence;
        FCallback Callback;

        bool operator<(const FDeadline &Other) const {
            return At < Other.At || (At == Other.At && Handle < Other.Handle);
        }
    };

    struct FSleeper {
        TWeakObjectPtr<AMythicPlayerState> Player;
        double Until;
    };

    UFUNCTION()
    void OnSleeperPawnChanged(APlayerState *Player, APawn *NewPawn, APawn *OldPawn);

    void OnSleepBlocked(FGameplayTag Tag, int32 Count, TWeakObjectPtr<AMythicPlayerState> Player);
    void ClearSleep();
    void RemoveSleeper(int32 Index);
    void EvaluateSleep(bool bSettled);
    void SetAnchor(double WorldTime, bool bPaused);
    TArray<FSleeper> Sleepers;
    uint64 SleepDeadline = 0;

    void Advance(UWorld *World, ELevelTick TickType, float DeltaSeconds);
    void RunDue(double NowSeconds);
    void RebaseCadences(double Previous, double Current);

    const UMythicClockSettings *Settings = nullptr;
    FMythicClockAnchor Anchor;
    FTimespan LastCalendar;
    mutable double LastTime = 0.0;
    bool bUseRateCurve = false;
    uint64 LastHandle = 0;
    uint64 RunningCadence = 0;
    TArray<FDeadline> Deadlines;
    TArray<FDeadline> Deferred;
    TArray<int32> Remaining;
};
