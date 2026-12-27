#include "World/LivingWorld/CausalFabric/CausalFabric.h"

#include <climits>
#include "Containers/Deque.h"
#include "Containers/SpscQueue.h"
#include "Engine/World.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "World/Clock/MythicClockSubsystem.h"

struct FMythicWorldRecordIntake {
    struct FReceiptPage {
        uint32 Roots[sizeof(uint64) * CHAR_BIT] = {};
    };
    struct FStamp {
        int32 EventIndex;
        FMythicWitnessClaim Claim;
    };
    TSharedPtr<FReceiptPage, ESPMode::ThreadSafe> Page;
    uint32 Next = 0;

    struct FFrame {
        TArray<FStamp> Stamps;
        TArray<FMythicWorldEvent> Events;
        TArray<FMythicPopulationCommand> Commands;
        double Time = 0.0;
    };

    TSharedPtr<const UMythicWorldRecordSettings::FRuleTable> Rules;
    float DefaultWitnessRadius = 0.0f;
    UWorld *World = nullptr;
    FFrame Frame;
    TSpscQueue<FFrame> Ready;
    TSpscQueue<FFrame> Recycled;
    TArray<FFrame> Spare;
    TMap<FMythicEntityId, int32> Nominations;
    TDeque<FFrame> Pending;
    int32 Completed = 0;
    int32 Offset = 0;
    std::atomic<bool> NeedsDrain{false};
    std::atomic<double> PublishedTime{0.0};
    double SimulationTime = 0.0;

    void Reclaim() {
        while (auto Used = Recycled.Dequeue()) {
            for (const auto &Command : Used->Commands) {
                if (Command.Kind == FMythicPopulationCommand::EKind::Nomination && --Nominations.FindChecked(Command.EntityId) == 0) {
                    Nominations.Remove(Command.EntityId);
                }
            }
            Used->Commands.Reset();
            Spare.Add(MoveTemp(*Used));
        }
    }

    bool Publish(double Time) {
        Reclaim();
        const bool bNewBatch = !Frame.Events.IsEmpty() || !Frame.Commands.IsEmpty();
        if (bNewBatch) {
            Time = FMath::Max(Time, Frame.Time);
            Ready.Enqueue(MoveTemp(Frame));
            if (!Spare.IsEmpty()) {
                Frame = Spare.Pop(EAllowShrinking::No);
            }
        }
        PublishedTime.store(Time, std::memory_order_release);
        return bNewBatch;
    }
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

void UMythicCausalFabric::PrepareEvent(FMythicWorldEvent &Event, float *OutWitnessRadius, float SignificanceScale) const {
    const bool bFrame = IsInGameThread() && Intake->World;
    Event.WorldTime = bFrame ? UMythicClockSubsystem::Now(*Intake->World) : Intake->SimulationTime;
    const auto *Rule = Intake->Rules->Find(Event.EventTag);
    if (OutWitnessRadius) {
        *OutWitnessRadius = Rule ? Rule->WitnessRadius : Intake->DefaultWitnessRadius;
    }
    if (Rule) {
        if (!Rule->bRequiresRuling) {
            Event.MoralVector = Rule->Vector;
        }
        Event.Significance = FMath::Clamp(Rule->Significance * SignificanceScale, 0.f, 1.f);
        Event.Retention = Rule->Retention;
    }
}

UWorld *UMythicCausalFabric::GetBoundWorld() const {
    return Intake ? Intake->World : nullptr;
}

FMythicWitnessClaim FMythicWitnessClaim::On(uint32 Act) {
    FMythicWitnessClaim Claim;
    if (Act) Claim.Root = MakeShared<uint32, ESPMode::ThreadSafe>(Act);
    return Claim;
}

FMythicWitnessClaim UMythicCausalFabric::OpenWitnessClaim() {
    check(IsInGameThread());
    // Unrelated world events stay plain rows. Only the sparse review queue shares a page with the writer.
    if (!Intake->Page || Intake->Next == UE_ARRAY_COUNT(Intake->Page->Roots)) {
        Intake->Page = MakeShared<FMythicWorldRecordIntake::FReceiptPage, ESPMode::ThreadSafe>();
        Intake->Next = 0;
    }
    FMythicWitnessClaim Claim;
    Claim.Root = TSharedPtr<uint32, ESPMode::ThreadSafe>(Intake->Page, &Intake->Page->Roots[Intake->Next++]);
    return Claim;
}

uint32 UMythicCausalFabric::Submit(FMythicWorldEvent &Event, float *OutWitnessRadius, const FMythicDeathImpact *Death,
                                    float SignificanceScale, const FMythicWitnessClaim *Claim) {
    const bool bFrame = IsInGameThread() && Intake->World;
    PrepareEvent(Event, OutWitnessRadius, SignificanceScale);
    if (Death && bFrame) {
        auto &Command = Intake->Frame.Commands.Add_GetRef({Event.VictimEntityId, Event.WorldTime,
            Death->bAffectsFaction || Death->bResident ? Event.PrimaryFaction : FMythicFactionId(),
            FMythicPopulationCommand::EKind::Death, Death->Role});
        Command.bResident = Death->bResident;
        Intake->Frame.Time = Event.WorldTime;
    }
    if (Event.Retention == EMythicRecordRetention::Never || !FMath::IsFinite(Event.Significance)
        || Event.ActionCategory >= EMythicActionCategory::COUNT) {
        return 0;
    }
    if (bFrame) {
        if (Claim && Claim->IsBound()) {
            Intake->Frame.Stamps.Add({Intake->Frame.Events.Num(), *Claim});
        }
        Intake->Frame.Events.Add(Event);
        Intake->Frame.Time = Event.WorldTime;
        return 0;
    }
    return AppendEvent(Event, Claim);
}

void UMythicCausalFabric::QueueTransfer(int32 SettlementId, FMythicFactionId Governor) {
    check(IsInGameThread() && Intake->World);
    Intake->Frame.Time = UMythicClockSubsystem::Now(*Intake->World);
    auto &Transfer = Intake->Frame.Commands.AddDefaulted_GetRef();
    Transfer.Kind = FMythicPopulationCommand::EKind::Transfer;
    Transfer.Faction = Governor;
    Transfer.SettlementId = SettlementId;
    Transfer.Time = Intake->Frame.Time;
}

void UMythicCausalFabric::QueueInfluence(FMythicFactionId Faction, const FMythicCellCoord &Cell, float Influence, int32 Reach) {
    check(IsInGameThread() && Intake->World);
    Intake->Frame.Time = UMythicClockSubsystem::Now(*Intake->World);
    auto &Push = Intake->Frame.Commands.Add_GetRef({{}, Intake->Frame.Time, Faction, FMythicPopulationCommand::EKind::Influence});
    Push.Score = Influence;
    Push.Cell = Cell;
    Push.Reach = Reach;
}

void UMythicCausalFabric::QueueFavor(FMythicFactionId Faction, FMythicFactionId Other, float Points) {
    check(IsInGameThread() && Intake->World);
    Intake->Frame.Time = UMythicClockSubsystem::Now(*Intake->World);
    auto &Change = Intake->Frame.Commands.Add_GetRef({{}, Intake->Frame.Time, Faction, FMythicPopulationCommand::EKind::Favor});
    Change.Score = Points;
    Change.Other = Other;
}

void UMythicCausalFabric::QueueResidents(FMythicFactionId Faction, int32 Count, bool bFromCountry, const FMythicEntityId &Id) {
    check(IsInGameThread() && Intake->World);
    Intake->Frame.Time = UMythicClockSubsystem::Now(*Intake->World);
    auto &Change = Intake->Frame.Commands.Add_GetRef({Id, Intake->Frame.Time, Faction, FMythicPopulationCommand::EKind::Residents});
    Change.Residents = Count;
    Change.bFromCountry = bFromCountry;
}

void UMythicCausalFabric::QueueDeparture(const FMythicEntityId &Id) {
    check(IsInGameThread() && Intake->World);
    Intake->Frame.Time = UMythicClockSubsystem::Now(*Intake->World);
    Intake->Frame.Commands.Add({Id, Intake->Frame.Time, {}, FMythicPopulationCommand::EKind::Departure});
}

void UMythicCausalFabric::QueueShopClaim(int32 SettlementId, const FMythicEntityId &Id, FGameplayTag Role) {
    check(IsInGameThread() && Intake->World);
    Intake->Frame.Time = UMythicClockSubsystem::Now(*Intake->World);
    auto &Claim = Intake->Frame.Commands.Add_GetRef({Id, Intake->Frame.Time, {}, FMythicPopulationCommand::EKind::ShopClaim, Role});
    Claim.SettlementId = SettlementId;
}

void UMythicCausalFabric::NominateLeader(FMythicFactionId Faction, const FMythicEntityId &EntityId, float Score) {
    check(IsInGameThread() && Intake->World);
    Intake->Frame.Time = UMythicClockSubsystem::Now(*Intake->World);
    Intake->Frame.Commands.Add({EntityId, Intake->Frame.Time, Faction, FMythicPopulationCommand::EKind::Nomination, {}, Score});
    ++Intake->Nominations.FindOrAdd(EntityId);
}

bool UMythicCausalFabric::HasPendingNomination(const FMythicEntityId &EntityId) const {
    check(IsInGameThread());
    return Intake->Nominations.Contains(EntityId);
}

void UMythicCausalFabric::PublishFrame(UWorld *World, ELevelTick TickType, float DeltaSeconds) {
    if (!World || World != Intake->World) {
        return;
    }
    const auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock) {
        return;
    }
    CompactPublishedEvents();
    const bool bNewBatch = Intake->Publish(Clock->GetWorldTime());
    if (Clock->IsPaused() && (bNewBatch || Intake->NeedsDrain.load(std::memory_order_acquire))) {
        OnPausedFrame.ExecuteIfBound();
    }
}

void UMythicCausalFabric::BeginSimulationTick(TOptional<double> Due) {
    Intake->SimulationTime = Due ? *Due : Intake->PublishedTime.load(std::memory_order_acquire);
    while (const auto *Batch = Intake->Ready.Peek()) {
        if (Batch->Time > Intake->SimulationTime) {
            break;
        }
        auto Input = Intake->Ready.Dequeue();
        int32 Next = 0;
        for (const auto &Stamp : Input->Stamps) {
            while (Next < Stamp.EventIndex) AppendEvent(Input->Events[Next++]);
            AppendEvent(Input->Events[Next++], &Stamp.Claim);
        }
        while (Next < Input->Events.Num()) AppendEvent(Input->Events[Next++]);
        Input->Stamps.Reset();
        Input->Events.Reset();
        if (Input->Commands.IsEmpty()) {
            Intake->Recycled.Enqueue(MoveTemp(*Input));
        } else {
            Intake->Pending.PushLast(MoveTemp(*Input));
        }
    }
}

int32 UMythicCausalFabric::ConsumePopulationCommands(int32 Budget, TFunctionRef<void(TConstArrayView<FMythicPopulationCommand>)> Visit) {
    int32 Consumed = 0;
    while (Intake->Completed < Intake->Pending.Num() && Consumed < Budget) {
        auto &Batch = Intake->Pending[Intake->Completed];
        const int32 Count = FMath::Min(Batch.Commands.Num() - Intake->Offset, Budget - Consumed);
        Visit(MakeConstArrayView(Batch.Commands.GetData() + Intake->Offset, Count));
        Consumed += Count;
        Intake->Offset += Count;
        if (Intake->Offset == Batch.Commands.Num()) {
            ++Intake->Completed;
            Intake->Offset = 0;
        }
    }
    return Consumed;
}

void UMythicCausalFabric::ReleasePopulationCommands() {
    // Recycling unpins candidates on the game thread. The new leader must already be visible.
    while (Intake->Completed > 0) {
        Intake->Recycled.Enqueue(MoveTemp(Intake->Pending.First()));
        Intake->Pending.PopFirst();
        --Intake->Completed;
    }
    Intake->NeedsDrain.store(!Intake->Pending.IsEmpty(), std::memory_order_release);
    if (IsInGameThread()) {
        Intake->Reclaim();
    }
}

double UMythicCausalFabric::GetSimulationTime() const {
    return Intake->SimulationTime;
}

void UMythicCausalFabric::FlushIntake() {
    // The world or Clock can already be gone at shutdown. Every accepted row carries its own stamp.
    if (Intake->World) {
        Intake->Publish(Intake->PublishedTime.load(std::memory_order_relaxed));
        BeginSimulationTick();
    }
}
