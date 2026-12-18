#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Engine/NetConnection.h"
#include "EngineUtils.h"
#include "MassAbilities/Timeline.h"
#include "MassAbilityLink.h"
#include "Misc/CommandLine.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicNpcReplication.h"
#include "Tests/GAS/MythicModifierTrial.h"

DEFINE_LOG_CATEGORY_STATIC(LogAbilityStudy, Log, All);

namespace MythicAbilityStudy {
using namespace UE::MassAbilities::Sync;

// Each connection sees the instigator and numbered recipients. Observers have their own private input slot.
constexpr uint32 Schema = 1;
constexpr FSubject Caster{1, 1};
constexpr FSubject Viewer{2, 1};
constexpr uint32 FirstRecipient = Viewer.Number + 1;
constexpr FAddress Phase{Caster, 1};
constexpr FAddress Budget{Caster, 2};
constexpr uint32 Power = 3;
constexpr uint32 Layers = 4;
constexpr uint32 CastAction = 1;
constexpr uint32 Check = 2;
constexpr uint32 Finish = 3;
constexpr uint32 Applied = 1;
constexpr uint32 Faded = 2;
constexpr int64 Ready = 1;
constexpr int64 Active = 2;
constexpr int64 Expired = 3;
constexpr int64 Replaced = 4;
constexpr int64 Complete = 5;

FSubject Row(int32 Index, uint32 Generation = 1) {
    return {FirstRecipient + uint32(Index), Generation};
}

struct FScenario {
    int32 Count = 0;
    int32 Viewers = 0;
    float Duration = 0;
    float Magnitude = 0;
    uint32 Seed = 0;
    bool bBubble = false;
    TStrongObjectPtr<UClass> Buff;
    int32 Limit = 0;

    bool Load() {
        const TCHAR *Args = FCommandLine::Get();
        FParse::Value(Args, TEXT("MythicStudyRecipients="), Count);
        FParse::Value(Args, TEXT("MythicStudyViewers="), Viewers);
        FParse::Value(Args, TEXT("MythicStudyMagnitude="), Magnitude);
        FParse::Value(Args, TEXT("MythicStudyDuration="), Duration);
        FParse::Value(Args, TEXT("MythicStudySeed="), Seed);
        bBubble = FParse::Param(Args, TEXT("MythicStudyBubble"));
        Buff.Reset(LoadClass<UGameplayEffect>(nullptr, MythicEffectStudy::PowerStack));
        if (!Buff.IsValid() || !MythicEffectStudy::HasSharedModifier(Effect())) return false;
        Limit = Effect().GetStackLimitCount();
        return Limit >= 3 && Count > 1 && Viewers > 0 && Duration > 0.f && Magnitude > 0.f;
    }

    float Amount(int32 Index) const {
        return Seed ? FRandomStream(int32(HashCombineFast(Seed, uint32(Index)))).FRand() * Magnitude : Magnitude;
    }

    const UGameplayEffect &Effect() const { return *Buff->GetDefaultObject<UGameplayEffect>(); }
};

struct FTraffic {
    TWeakObjectPtr<UNetConnection> Connection;
    uint32 In = 0;
    uint32 Out = 0;
    double Start = 0.;

    void Begin(UMassAbilityLink &Link) {
        Start = FPlatformTime::Seconds();
        Connection = Link.GetOwner()->GetNetConnection();
        if (Connection.IsValid()) {
            In = Connection->InTotalBytes;
            Out = Connection->OutTotalBytes;
        }
    }

    void Report(bool bAuthority, bool bCaster, const UMassAbilityLink &Link) const {
        const auto &Stats = bAuthority ? Link.Sent() : Link.Received();
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy %s_pass driver=%d updates=%llu snapshots=%llu parts=%llu payload=%llu cues=%llu denied=%llu in_bytes=%u out_bytes=%u elapsed_ms=%.3f raw_bytes=%llu codec_us=%.3f session=%s"),
            bAuthority ? TEXT("authority") : TEXT("receiver"), bCaster, Stats.Updates, Stats.Snapshots, Stats.Parts,
            Stats.PayloadBytes, Stats.Cues, Stats.Denials, Connection.IsValid() ? uint32(Connection->InTotalBytes) - In : 0,
            Connection.IsValid() ? uint32(Connection->OutTotalBytes) - Out : 0, (FPlatformTime::Seconds() - Start) * 1000.,
            Stats.RawBytes, FPlatformTime::ToSeconds64(Stats.EncodeCycles + Stats.DecodeCycles) * 1000000., *Link.GetSession().ToString());
    }
};

struct FPeer {
    TWeakObjectPtr<APlayerController> Player;
    TWeakObjectPtr<UMassAbilityLink> Link;
    FMythicEntityId Identity;
    FTraffic Traffic;
    bool bCaster = false;
    bool bChecked = false;
    uint64 FinalRevision = 0;
    bool bReported = false;

    bool Current() const {
        const auto *State = Player.IsValid() ? Player->GetPlayerState<AMythicPlayerState>() : nullptr;
        return State && State->GetPersistentEntityId() == Identity && Link.IsValid();
    }

    FServer &Stream() const { return *Link->Publisher(); }
};

struct FCastSource {
    FMythicEntityId Id;
    FSubject Subject;
    int32 Points;
    int32 Casts = 0;
};

struct FRecord {
    FMassEntityHandle Entity;
    FMythicEntityId Id;
    UE::MassAbilities::FEffectHandle Deadline;
    FMythicEntityId Credit;
    int32 Stacks = 0;
    float Bonus = 0;
};

struct FRun {
    FScenario Setup;
    TArray<TSharedPtr<FPeer>> Peers;
    TArray<FRecord> Recipients;
    FCastSource Player, Npc;
    int32 Denied = 0;
    int32 Ended = 0;
    int64 Stage = 0;
    int64 LastCast = 0;
    UE::MassAbilities::FTimeline Clock;
    TWeakObjectPtr<UWorld> World;
    double NextSearch = 0.;

    int64 Now() const { return FTimespan::FromSeconds(World->GetTimeSeconds()).GetTicks(); }

    bool Select(const APlayerController &Driver) {
        auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        if (!Living || !Living->IsSystemActive() || !Driver.GetPawn()) return false;
        FMythicCombatQueryFilter Filter;
        Filter.bIncludeActors = false;
        TArray<FMythicCombatQueryHit> Hits;
        FMythicCombatQueryResolver::QuerySphere(*World, Driver.GetPawn()->GetActorLocation(),
            UMythicPopulationSettings::Get().MaxDistance, Filter, Hits);
        if (Hits.Num() < Setup.Count) return false;
        Recipients.Reset(Setup.Count);
        TSet<FMythicEntityId> Seen;
        int32 WithoutHost = 0;
        for (const auto &Hit : Hits) {
            if (!Hit.MassEntity.IsSet() || !Hit.EntityId.IsValid() || Seen.Contains(Hit.EntityId)) continue;
            Seen.Add(Hit.EntityId);
            WithoutHost += !Living->FindHusk(Hit.MassEntity);
            auto &Record = Recipients.AddDefaulted_GetRef();
            Record.Entity = Hit.MassEntity;
            Record.Id = Hit.EntityId;
            if (Recipients.Num() == Setup.Count) break;
        }
        if (Recipients.Num() != Setup.Count) return false;
        Npc = {Recipients[0].Id, Row(0), Setup.Limit};
        Clock.Reserve(Setup.Count);
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy selected=%d without_host=%d nearby=%d viewers=%d bubble=%d"),
            Recipients.Num(), WithoutHost, Hits.Num(), Peers.Num(), Setup.bBubble);
        return true;
    }

    void Publish(FPeer &Peer) const {
        auto &Server = Peer.Stream();
        for (int32 I = 0; I < Recipients.Num(); ++I) {
            const auto Subject = Row(I);
            const auto &Record = Recipients[I];
            Server.SetAccess(Subject, EAccess::Visible);
            Server.Publish({Subject, Power}, FPlatformMath::AsUInt(Record.Bonus), EAudience::Public);
            Server.Publish({Subject, Layers}, Record.Stacks, EAudience::Public);
        }
        Server.Publish(Budget, Player.Points, EAudience::Owner);
        Server.Publish(Phase, Stage, EAudience::Public);
    }

    bool Activate(FCastSource &Source, int32 Cost, int64 Received) {
        if (Cost <= 0 || Cost > Source.Points) return false;
        const auto &Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
        for (const auto &Record : Recipients) {
            if (!Manager.IsEntityActive(Record.Entity)
                || Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Record.Entity).GetEntityId() != Record.Id) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy recipient changed during cast"));
                return false;
            }
        }
        const auto &Effect = Setup.Effect();
        const MythicEffectStudy::FModifierTrial Trial{Effect, Effect.Modifiers[0], Setup.Magnitude, Setup.Duration};
        auto Spec = Trial.MakeSpec({});
        if (!Setup.Seed) Spec.CalculateModifierMagnitudes();
        float Duration;
        if (!Spec.AttemptCalculateDurationFromDef(Duration) || Duration != Setup.Duration) return false;
        const UE::MassAbilities::FTiming Timing{FTimespan::FromSeconds(Duration), FTimespan::Zero()};
        Source.Points -= Cost;
        ++Source.Casts;
        const FTimespan Start(Received);
        for (int32 I = 0; I < Recipients.Num(); ++I) {
            auto &Record = Recipients[I];
            Record.Credit = Source.Id;
            Record.Stacks = FMath::Min(Record.Stacks + 1, Setup.Limit);
            if (Setup.Seed) {
                Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Setup.Amount(I));
                Spec.CalculateModifierMagnitudes();
            }
            Spec.SetStackCount(Record.Stacks);
            Record.Bonus = Spec.GetModifierMagnitude(0);
            if (Record.Deadline.IsValid()) {
                if (!Clock.Refresh(Record.Deadline, Start, Timing, true)) return false;
            } else {
                Record.Deadline = Clock.Schedule(I, Start, Timing);
                if (!Record.Deadline.IsValid()) return false;
            }
        }
        LastCast = Received;
        const FCue Cue{Source.Subject, Applied, 0, Cost};
        for (const auto &Peer : Peers) {
            if (!Peer->Current()) continue;
            auto &Server = Peer->Stream();
            if (Peer->bCaster && Source.Subject == Caster) Server.EmitForInput(Cue, EAudience::Public);
            else Server.Emit(Cue, EAudience::Public);
        }
        return true;
    }

    bool Execute(FPeer &Peer, const FIntent &Input, int64 Received) {
        const FSubject Self = Peer.bCaster ? Caster : Viewer;
        if (!Peer.Current() || Input.Instigator != Self || Input.Target != Caster) return false;
        auto &Server = Peer.Stream();
        if (Input.Action == Check && Stage == Expired && !Peer.bChecked) {
            Peer.bChecked = true;
            Server.SetAccess(Row(0), EAccess::Hidden);
            Server.SetAccess(Row(0, 2), EAccess::Visible);
            Server.Publish({Row(0, 2), Layers}, 0, EAudience::Public);
            return Server.Publish(Phase, Replaced, EAudience::Public);
        }
        if (Input.Action == Finish && Peer.bChecked && !Peer.FinalRevision) {
            Peer.FinalRevision = Server.GetRevision() + 1;
            return Server.Publish(Phase, Complete, EAudience::Public);
        }
        if (!Peer.bCaster || Input.Action != CastAction || Stage != Ready || Input.Variant > uint32(Setup.Limit)) return false;
        const double Start = FPlatformTime::Seconds();
        if (!Activate(Player, Input.Variant, Received)) {
            ++Denied;
            return false;
        }
        if (Player.Casts == 2) {
            if (Denied != 1) return false;
            while (Npc.Casts + Player.Casts <= Setup.Limit) {
                if (!Activate(Npc, 1, Received)) return false;
            }
            Stage = Active;
        }
        const double Changed = FPlatformTime::Seconds();
        for (const auto &Recipient : Peers) {
            if (Recipient->Current()) Publish(*Recipient);
        }
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy player_casts=%d npc_casts=%d denied=%d recipients=%d apply_ms=%.4f publish_ms=%.4f"),
            Player.Casts, Npc.Casts, Denied, Recipients.Num(), (Changed - Start) * 1000., (FPlatformTime::Seconds() - Changed) * 1000.);
        return true;
    }

    void Advance() {
        const FTimespan Time(Now());
        UE::MassAbilities::FDue Due;
        while (Clock.PopDue(Time, Due)) {
            auto &Record = Recipients[Due.Payload];
            if (Stage != Active || !Due.bExpired || Record.Credit != Npc.Id || Record.Stacks != Setup.Limit
                || Due.Time.GetTicks() != LastCast + FTimespan::FromSeconds(Setup.Duration).GetTicks()) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy wrong deadline, stack count or credit"));
                return;
            }
            ++Ended;
            Record.Bonus = 0;
            Record.Stacks = 0;
            for (const auto &Peer : Peers) {
                Peer->Stream().Emit({Row(Due.Payload), Faded, 0, Due.Time.GetTicks()}, EAudience::Public);
            }
        }
        if (Ended == Setup.Count) {
            Stage = Expired;
            for (auto &Peer : Peers) Publish(*Peer);
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy expired=%d delivery_lag_ms=%.3f"), Ended,
                (Time - FTimespan(LastCast)).GetTotalMilliseconds() - Setup.Duration * 1000.);
        }
    }

    void Join(APlayerController &Controller, AActor &Endpoint, const FMythicEntityId &Id) {
        auto Peer = MakeShared<FPeer>();
        Peers.Add(Peer);
        Peer->Player = &Controller;
        Peer->Identity = Id;
        Peer->bCaster = !Player.Id.IsValid() && (!Controller.IsLocalController() || Setup.Viewers == 1);
        if (Peer->bCaster) Player = {Id, Caster, Setup.Limit};
        auto *Link = NewObject<UMassAbilityLink>(&Endpoint);
        Peer->Link = Link;
        Link->RegisterComponent();
        if (!Link->StartAuthority(Schema, [this] { return Now(); },
            [this, Peer](const FIntent &Input, int64 Received) { return Execute(*Peer, Input, Received); })) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy authority failed to start"));
            return;
        }
        auto &Server = Peer->Stream();
        Server.SetAccess(Caster, Peer->bCaster ? EAccess::Controlled : EAccess::Visible);
        if (!Peer->bCaster) Server.SetAccess(Viewer, EAccess::Controlled);
        if (Stage) {
            Peer->Traffic.Begin(*Link);
            Publish(*Peer);
        }
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy %s driver=%d actor=%s"),
            Stage ? TEXT("rejoin") : TEXT("joined"), Peer->bCaster, *Endpoint.GetName());
    }

    void Poll() {
        Peers.RemoveAllSwap([](const auto &Peer) { return !Peer->Current(); });
        if (Stage == Active) Advance();
        if (Stage == Expired) {
            for (auto &Peer : Peers) {
                if (Peer->FinalRevision && !Peer->bReported && Peer->Stream().GetAcknowledgedRevision() >= Peer->FinalRevision) {
                    Peer->Traffic.Report(true, Peer->bCaster, *Peer->Link);
                    Peer->bReported = true;
                }
            }
        }
        if (Stage || Peers.Num() < Setup.Viewers || !Player.Id.IsValid()) return;
        for (const auto &Peer : Peers) {
            if (!Peer->Link->IsConnected()) return;
        }
        const double Time = FPlatformTime::Seconds();
        if (Time < NextSearch) return;
        NextSearch = Time + Setup.Duration;
        for (const auto &Peer : Peers) {
            if (Peer->bCaster && Select(*Peer->Player)) {
                Stage = Ready;
                for (const auto &Other : Peers) {
                    Other->Traffic.Begin(*Other->Link);
                    Publish(*Other);
                }
                return;
            }
        }
    }
};

bool Predict(const FIntent &Input, FPreview &Preview) {
    const auto Points = Preview.Read(Budget);
    if (Input.Action != CastAction || !Points || *Points < 1) return false;
    Preview.Set(Budget, *Points - 1);
    Preview.Emit({Caster, Applied, 0, 1});
    return true;
}

struct FObserver {
    TWeakObjectPtr<UMassAbilityLink> Link;
    FTraffic Traffic;
    TBitArray<> Expirations;
    int32 Confirmed = 0;
    int32 Cancelled = 0;
    int32 Predicted = 0;
    int32 MassCues = 0;
    int32 PlayerCues = 0;
    bool bCorrected = false;
    bool bStarted = false;
    bool bActive = false;
    bool bCheck = false;
    bool bRecover = false;
    bool bFinished = false;

    void Play(TConstArrayView<FPlayback> Items) {
        for (const auto &Item : Items) {
            const auto &Cue = Item.Notice.Cue;
            if (Item.Mode == EPlayback::Confirm) {
                ++Confirmed;
                bCorrected |= Item.Notice.Input == 1 && Cue.Payload == 2;
            } else if (Item.Mode == EPlayback::Cancel) ++Cancelled;
            else if (Item.Mode == EPlayback::Predict) ++Predicted;
            else if (Item.Mode == EPlayback::Play && Cue.Event == Applied) {
                if (Cue.Subject == Caster) ++PlayerCues;
                else if (Cue.Subject == Row(0)) ++MassCues;
                else UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy wrong cue source"));
            } else if (Item.Mode == EPlayback::Play && Cue.Event == Faded) {
                const int32 Index = int32(Cue.Subject.Number - FirstRecipient);
                if (!Expirations.IsValidIndex(Index) || Expirations[Index] || Cue.Subject != Row(Index)) {
                    UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy duplicate or invalid expiry"));
                } else Expirations[Index] = true;
            }
        }
    }

    bool Inspect(const FUpdate &Frame, const FScenario &Setup) {
        const auto &State = Link->Replica();
        const auto &Data = State.Confirmed();
        const int64 Stage = Data.Read(Phase).Get(0);
        const bool bCaster = Data.Access(Caster) == EAccess::Controlled;
        const auto Self = bCaster ? Caster : Viewer;
        if (!bCaster && Data.Read(Budget)) return false;
        if (!Stage) return true;
        if (Data.Num() != Setup.Count + (bCaster ? 1 : 2)) return false;
        if (Stage == Ready && !bStarted) {
            bStarted = true;
            Traffic.Begin(*Link);
            if (!bCaster) return true;
            if (State.Read(Budget) != Setup.Limit) return false;
            for (uint32 Cost : {2u, uint32(Setup.Limit), 1u}) {
                if (!Link->Submit({Self, Caster, CastAction, Cost})) return false;
            }
            return State.NumPending() == 3 && State.Read(Budget) == Setup.Limit - 3;
        }
        if (Stage == Ready) return true;
        if (Stage == Active || Stage == Expired) {
            const int32 LayersExpected = Stage == Active ? Setup.Limit : 0;
            for (int32 I = 0; I < Setup.Count; ++I) {
                const uint32 PowerExpected = FPlatformMath::AsUInt(Setup.Amount(I) * LayersExpected);
                if (Data.Read({Row(I), Power}) != PowerExpected || Data.Read({Row(I), Layers}) != LayersExpected) return false;
            }
            if (Stage == Active) {
                bActive = true;
                return true;
            }
            if (bStarted) {
                if (!bActive || Expirations.CountSetBits() != Setup.Count || MassCues != Setup.Limit - 1) return false;
                if (bCaster) {
                    if (!bCorrected || Predicted != 3 || Confirmed != 2 || Cancelled != 1 || PlayerCues
                        || Link->Received().Denials != 1 || State.Read(Budget) != Setup.Limit - 3) return false;
                } else if (PlayerCues != 2 || Predicted || Confirmed || Cancelled || Link->Received().Denials) return false;
            } else if (!Frame.bSnapshot || Link->Received().Cues || bCaster) return false;
            if (bCheck) return false;
            bCheck = true;
            return Link->Submit({Self, Caster, Check});
        }
        if (Data.Access(Row(0)) != EAccess::Hidden || Data.Read({Row(0, 2), Power})
            || Data.Read({Row(0, 2), Layers}) != 0) return false;
        if (Stage == Replaced) {
            if (!bRecover) {
                bRecover = true;
                return Link->RequestSnapshot();
            }
            return Frame.bSnapshot && Frame.Cues.IsEmpty() && Link->Submit({Self, Caster, Finish});
        }
        if (Stage != Complete || bFinished || State.NumPending() || Link->Received().Snapshots != 2) return false;
        bFinished = true;
        Traffic.Report(false, bCaster, *Link);
        return true;
    }

    void Start(UMassAbilityLink &Channel, const FScenario &Setup) {
        Link = &Channel;
        Traffic.Begin(Channel);
        Expirations.Init(false, Setup.Count);
        Channel.OnPlayback.AddRaw(this, &FObserver::Play);
        Channel.OnFrame.AddLambda([this, &Setup](const FUpdate &Frame) {
            if (!Inspect(Frame, Setup)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy mismatch rev=%llu phase=%lld rows=%d predicted=%d confirmed=%d cancelled=%d player=%d npc=%d expired=%d"),
                    Frame.Revision, Link->Replica().Read(Phase).Get(0), Link->Replica().Confirmed().Num(),
                    Predicted, Confirmed, Cancelled, PlayerCues, MassCues, Expirations.CountSetBits());
            }
        });
        if (!Channel.StartReceiver(Schema, Predict)) UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy receiver failed to start"));
    }
};

struct FSession {
    FRun Trial;
    FObserver Observer;

    void Visit(APlayerController &Controller, AActor &Endpoint) {
        if (!Endpoint.HasActorBegunPlay()) return;
        auto *Link = Endpoint.FindComponentByClass<UMassAbilityLink>();
        if (!Link && Controller.HasAuthority()) {
            const auto *State = Controller.GetPlayerState<AMythicPlayerState>();
            if (!Controller.GetPawn() || !State || !State->GetPersistentEntityId().IsValid()) return;
            Trial.Join(Controller, Endpoint, State->GetPersistentEntityId());
            Link = Trial.Peers.Last()->Link.Get();
        }
        if (Link && Controller.IsLocalController() && !Observer.Link.IsValid() && Endpoint.HasLocalNetOwner()) {
            Observer.Start(*Link, Trial.Setup);
        }
    }

    void Tick(UWorld *World) {
        if (!World || World->WorldType != EWorldType::Game || !World->HasBegunPlay()
            || World->IsNetMode(NM_Standalone) || !World->GetMapName().Contains(TEXT("IslandMap_WP"))) return;
        if (World->IsNetMode(NM_Client) && Observer.Link.IsValid()) return;
        Trial.World = World;
        if (!World->IsNetMode(NM_Client)) {
            Trial.Poll();
            if (Trial.Peers.Num() == World->GetNumPlayerControllers()) return;
        }
        if (Trial.Setup.bBubble) {
            for (TActorIterator<AMythicNpcBubble> It(World); It; ++It) {
                auto *Controller = Cast<APlayerController>(It->GetOwner());
                if (Controller && (!Controller->HasAuthority() || !Controller->IsLocalController())) Visit(*Controller, **It);
            }
        }
        for (auto It = World->GetPlayerControllerIterator(); It; ++It) {
            auto *Controller = It->Get();
            if (Controller && (!Trial.Setup.bBubble || (Controller->HasAuthority() && Controller->IsLocalController()))) {
                Visit(*Controller, *Controller);
            }
        }
    }
};

static FDelayedAutoRegisterHelper Register(EDelayedRegisterRunPhase::EndOfEngineInit, [] {
    if (!FParse::Param(FCommandLine::Get(), TEXT("MythicAbilityStudy")) || GIsEditor || IsRunningCommandlet()) return;
    auto Session = MakeShared<FSession>();
    if (!Session->Trial.Setup.Load()) {
        UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy invalid parameters or missing Power effect"));
        return;
    }
    FWorldDelegates::OnWorldPostActorTick.AddLambda([Session](UWorld *World, ELevelTick, float) {
        Session->Tick(World);
    });
});
}
#endif
