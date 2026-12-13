#pragma once

#include "CoreMinimal.h"
#include "Misc/TVariant.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/EnvironmentController/EnvironmentTypes.h"
#include "MythicClockSubsystem.generated.h"

class UMythicClockSettings;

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

    FHourChanged OnHourChanged;
    FPhaseChanged OnDayPhaseChanged;
    FSeasonChanged OnSeasonChanged;
    FCalendarChanged OnCalendarChanged;

    uint64 ScheduleAt(double WorldTime, FSimpleDelegate Callback);
    uint64 RegisterCadence(FName Id, uint32 Seed, FSimpleDelegate Callback);
    /** Return the steps accepted by the authority worker. Unaccepted deadlines retain their original order. */
    DECLARE_DELEGATE_RetVal_OneParam(int32, FCountedSteps, int32);
    uint64 RegisterCadence(FName Id, double FirstDue, FCountedSteps Callback);
    void Cancel(uint64 Handle);

private:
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
