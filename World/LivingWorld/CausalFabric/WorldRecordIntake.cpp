#include "World/LivingWorld/CausalFabric/CausalFabric.h"

#include "Containers/SpscQueue.h"
#include "Engine/World.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "World/Clock/MythicClockSubsystem.h"

struct FMythicWorldRecordIntake {
    TSharedPtr<const UMythicWorldRecordSettings::FRuleTable> Rules;
    float DefaultWitnessRadius = 0.0f;
    UWorld *World = nullptr;
    TArray<FMythicWorldEvent> Frame;
    TSpscQueue<TArray<FMythicWorldEvent>> Ready;
    TSpscQueue<TArray<FMythicWorldEvent>> Recycled;
    std::atomic<double> PublishedTime{0.0};
    double SimulationTime = 0.0;
};

void UMythicCausalFabric::ResetIntake() {
    UWorld *World = Intake ? Intake->World : nullptr;
    Intake = MakePimpl<FMythicWorldRecordIntake>();
    Intake->World = World;
    const auto *Settings = GetDefault<UMythicWorldRecordSettings>();
    Intake->Rules = Settings->GetRules();
    Intake->DefaultWitnessRadius = Settings->DefaultWitnessRadius;
}

void UMythicCausalFabric::BindWorld(UWorld *World) {
    check(IsInGameThread());
    if (Intake->World) {
        FWorldDelegates::OnWorldPostActorTick.RemoveAll(this);
        FlushIntake();
        CommitWrites();
    }
    Intake->World = World;
    if (World) {
        FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &ThisClass::PublishFrame);
        Intake->PublishedTime.store(UMythicClockSubsystem::Now(*World), std::memory_order_release);
    }
}

uint32 UMythicCausalFabric::Submit(FMythicWorldEvent &Event, float *OutWitnessRadius) {
    const bool bFrame = Intake->World && IsInGameThread();
    Event.WorldTime = bFrame ? UMythicClockSubsystem::Now(*Intake->World) : Intake->SimulationTime;
    const auto *Rule = Intake->Rules->Find(Event.EventTag);
    if (OutWitnessRadius) {
        *OutWitnessRadius = Rule ? Rule->WitnessRadius : Intake->DefaultWitnessRadius;
    }
    if (Rule) {
        if (!Rule->bRequiresRuling) {
            Event.MoralVector = Rule->Vector;
        }
        Event.Significance = Rule->Significance;
        Event.Retention = Rule->Retention;
    }
    if (Event.Retention == EMythicRecordRetention::Never || !FMath::IsFinite(Event.Significance)
        || Event.ActionCategory >= EMythicActionCategory::COUNT) {
        return 0;
    }
    if (bFrame) {
        Intake->Frame.Add(Event);
        return 0;
    }
    return AppendEvent(Event);
}

void UMythicCausalFabric::PublishFrame(UWorld *World, ELevelTick TickType, float DeltaSeconds) {
    if (World != Intake->World) {
        return;
    }
    CompactPublishedEvents();
    const auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    const bool bNewBatch = !Intake->Frame.IsEmpty();
    if (bNewBatch) {
        Intake->Ready.Enqueue(MoveTemp(Intake->Frame));
        Intake->Recycled.Dequeue(Intake->Frame);
    }
    Intake->PublishedTime.store(Clock->GetWorldTime(), std::memory_order_release);
    if (bNewBatch && Clock->IsPaused()) {
        OnPausedFrame.ExecuteIfBound();
    }
}

void UMythicCausalFabric::BeginSimulationTick(TOptional<double> Due) {
    Intake->SimulationTime = Due ? *Due : Intake->PublishedTime.load(std::memory_order_acquire);
    while (const TArray<FMythicWorldEvent> *Batch = Intake->Ready.Peek()) {
        if (Batch->Last().WorldTime > Intake->SimulationTime) {
            break;
        }
        auto Events = Intake->Ready.Dequeue();
        for (const FMythicWorldEvent &Event : *Events) {
            AppendEvent(Event);
        }
        Events->Reset();
        Intake->Recycled.Enqueue(MoveTemp(*Events));
    }
}

double UMythicCausalFabric::GetSimulationTime() const {
    return Intake->SimulationTime;
}

void UMythicCausalFabric::FlushIntake() {
    // Save and travel hold the writer while the last frame is still open.
    if (Intake->World) {
        PublishFrame(Intake->World, LEVELTICK_All, 0.0f);
        BeginSimulationTick();
    }
}
