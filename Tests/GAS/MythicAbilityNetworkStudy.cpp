#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Engine/NetConnection.h"
#include "EngineUtils.h"
#include "MassAbilityRuntime.h"
#include "MassAbilityLink.h"
#include "Misc/CommandLine.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicNpcReplication.h"
#include "Tests/GAS/MythicModifierTrial.h"

DEFINE_LOG_CATEGORY_STATIC(LogAbilityStudy, Log, All);

namespace MythicAbilityStudy {
using namespace UE::MassAbilities;
using namespace UE::MassAbilities::Sync;

// Each connection sees the instigator and numbered recipients. Observers have their own private input slot.
constexpr uint32 Schema = 1;
constexpr FSubject Caster{1, 1};
constexpr FSubject Viewer{2, 1};
constexpr uint32 FirstRecipient = Viewer.Number + 1;
constexpr FAddress Phase{Caster, 1};
constexpr FAddress Budget{Caster, 2};
constexpr FAddress AppliedAt{Caster, 3};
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

enum class EVariant : uint32 { Standard, Heavy, Exhaust };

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
    bool bRelay = false;
    bool bLoseStack = false;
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
        bRelay = FParse::Param(Args, TEXT("MythicStudyRelay"));
        Buff.Reset(LoadClass<UGameplayEffect>(nullptr, MythicEffectStudy::PowerStack));
        if (!Buff.IsValid() || !MythicEffectStudy::HasSharedModifier(Effect())) return false;
        Limit = Effect().GetStackLimitCount();
        const auto Expiry = Effect().GetStackExpirationPolicy();
        bLoseStack = Expiry == EGameplayEffectStackingExpirationPolicy::RemoveSingleStackAndRefreshDuration;
        return (bLoseStack || Expiry == EGameplayEffectStackingExpirationPolicy::ClearEntireStack)
            && Effect().StackDurationRefreshPolicy == EGameplayEffectStackingDurationPolicy::RefreshOnSuccessfulApplication
            && Effect().bFactorInStackCount && Limit >= 3 && Count > 1 && Viewers > 0 && Duration > 0.f && Magnitude > 0.f;
    }

    int32 NextCount(int32 Stacks) const { return bLoseStack ? Stacks - 1 : 0; }

    int64 Deadline(int64 Start, int32 Remaining) const {
        const int64 Intervals = bLoseStack ? Limit - Remaining : 1;
        return Start + Intervals * FTimespan::FromSeconds(Duration).GetTicks();
    }

    int32 Price(EVariant Variant) const {
        switch (Variant) {
        case EVariant::Standard: return 1;
        case EVariant::Heavy: return 2;
        case EVariant::Exhaust: return Limit;
        default: return 0;
        }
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
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy %s_pass driver=%d updates=%llu snapshots=%llu parts=%llu payload=%llu cues=%llu denied=%llu in_bytes=%u out_bytes=%u elapsed_ms=%.3f raw_bytes=%llu codec_us=%.3f relayed=%llu unrouted=%llu backlog=%d session=%s"),
            bAuthority ? TEXT("authority") : TEXT("receiver"), bCaster, Stats.Updates, Stats.Snapshots, Stats.Parts,
            Stats.PayloadBytes, Stats.Cues, Stats.Denials, Connection.IsValid() ? uint32(Connection->InTotalBytes) - In : 0,
            Connection.IsValid() ? uint32(Connection->OutTotalBytes) - Out : 0, (FPlatformTime::Seconds() - Start) * 1000.,
            Stats.RawBytes, FPlatformTime::ToSeconds64(Stats.EncodeCycles + Stats.DecodeCycles) * 1000000.,
            Stats.RelayParts, Link.UnroutedParts(), Link.Received().PeakBacklog, *Link.GetSession().ToString());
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

struct FCasts {
    FMassAbilityProgram Program;
    FActionRuntime Actions{Program};
    int32 Definition = INDEX_NONE;

    bool Initialize() {
        const FMassAbilityParameter Parameters[]{{GAS_SETBYCALLER_GENERIC}, {GAS_SETBYCALLER_COST}};
        FText Error;
        if (!Program.Compile(Parameters, {}, Error)) return false;
        FMassAbilityActionSpec Spec;
        Spec.Costs.Add({Parameters[0].Key, {Parameters[1].Key}});
        Definition = Actions.Define(Spec, Error);
        return Definition != INDEX_NONE;
    }

    FGrantHandle Grant(FSubject Subject) {
        return Actions.Give(Subject, Definition);
    }

    bool Pay(const FActionRequest &Request, int32 &Points, int32 Cost, bool bForecast) {
        const float Amount = float(Points);
        FModifierValue Values[]{{Amount, Amount}, {float(Cost), float(Cost)}};
        const FMassAbilityRows Rows{Values, {}};
        if (bForecast) {
            if (Actions.Forecast(Request, Rows, {}) != EActionResult::Accepted) return false;
        } else {
            FActionHandle Cast;
            if (Actions.Request(Request, Rows, {}, Cast) != EActionResult::Accepted) return false;
            FActionEvent Event;
            bool bCompleted = false;
            while (Actions.Poll(Actions.GetTime(), Event)) {
                if (Event.Handle != Cast || Event.Source != Request.Source || Event.Target != Request.Target) return false;
                bCompleted = Event.Stage == EActionStage::Completed;
            }
            if (!bCompleted) return false;
        }
        Points = int32(Values[0].Current);
        return true;
    }
};

struct FCastSource {
    FMythicEntityId Id;
    FSubject Subject;
    int32 Points = 0;
    int32 Casts = 0;
    FGrantHandle Grant;
    uint64 Attempts = 0;
};

struct FRecord {
    FMassEntityHandle Entity;
    FMythicEntityId Id;
    FMythicEntityId Credit;
    int32 Stacks = 0;
    float Unit = 0;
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
    TSharedPtr<FMassAbilityAuthority> Authority;
    FCasts Casts;
    FActiveEffects Effects;
    int32 Buff = INDEX_NONE;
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
        if (!Casts.Initialize()) return false;
        Player.Grant = Casts.Grant(Player.Subject);
        Npc.Grant = Casts.Grant(Npc.Subject);
        Buff = Effects.Define(MythicEffectStudy::LifetimeOf(Setup.Effect()));
        if (Buff == INDEX_NONE || !Player.Grant.IsValid() || !Npc.Grant.IsValid()) return false;
        Effects.Reserve(Setup.Count);
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy selected=%d without_host=%d nearby=%d viewers=%d bubble=%d"),
            Recipients.Num(), WithoutHost, Hits.Num(), Peers.Num(), Setup.bBubble);
        return true;
    }

    void PublishAll() const {
        if (Stage == Active || Stage == Expired) {
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy sent_layers=%d at=%.6f"), Recipients[0].Stacks, FPlatformTime::Seconds());
        }
        for (const auto &Peer : Peers) if (Peer->Current()) Publish(*Peer);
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
        if (Stage == Active) Server.Publish(AppliedAt, LastCast, EAudience::Public);
        Server.Publish(Budget, Player.Points, EAudience::Owner);
        Server.Publish(Phase, Stage, EAudience::Public);
    }

    bool Activate(FCastSource &Source, int32 Cost, int64 Received) {
        if (Effects.GetTime().GetTicks() != Received || Casts.Actions.GetTime().GetTicks() != Received) return false;
        const FActionRequest Input{Source.Subject, Caster, Source.Grant, ++Source.Attempts};
        int32 Forecast = Source.Points;
        if (!Casts.Pay(Input, Forecast, Cost, true)) return false;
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
        if (!Casts.Pay(Input, Source.Points, Cost, false) || Forecast != Source.Points) return false;
        ++Source.Casts;
        FEffectSpec Application{Buff, Source.Subject, {}, Input.Input, FTimespan::FromSeconds(Duration)};
        for (int32 I = 0; I < Recipients.Num(); ++I) {
            auto &Record = Recipients[I];
            Application.Target = Row(I);
            FEffectEvent Event;
            if (Effects.Apply(Application, Event) != EApplyResult::Accepted) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy rejected eligible target %d after payment"), I);
                return false;
            }
            Record.Credit = Source.Id;
            Record.Stacks = Event.Effect.Spec.Stacks;
            if (Setup.Seed) {
                Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Setup.Amount(I));
                Spec.CalculateModifierMagnitudes();
            }
            Record.Unit = Spec.Modifiers[0].GetEvaluatedMagnitude();
            Spec.SetStackCount(Record.Stacks);
            Record.Bonus = Spec.GetModifierMagnitude(0);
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
        if (!Peer.bCaster || Input.Action != CastAction || Stage != Ready) return false;
        const int32 Cost = Setup.Price(EVariant(Input.Variant));
        if (!Cost) return false;
        const double Start = FPlatformTime::Seconds();
        if (!Activate(Player, Cost, Received)) {
            ++Denied;
            return false;
        }
        if (Player.Casts == 2) {
            if (Denied != 1) return false;
            while (Npc.Casts + Player.Casts <= Setup.Limit) {
                if (!Activate(Npc, Setup.Price(EVariant::Standard), Received)) return false;
            }
            Stage = Active;
        }
        const double Changed = FPlatformTime::Seconds();
        PublishAll();
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy player_casts=%d npc_casts=%d denied=%d recipients=%d apply_ms=%.4f publish_ms=%.4f"),
            Player.Casts, Npc.Casts, Denied, Recipients.Num(), (Changed - Start) * 1000., (FPlatformTime::Seconds() - Changed) * 1000.);
        return true;
    }

    void Advance(int64 Through) {
        if (!Stage) return;
        const FTimespan Time(Through);
        FActionEvent Late;
        if (Casts.Actions.Poll(Time, Late)) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy unexpected delayed action"));
            return;
        }
        FEffectEvent Due;
        int32 Changed = 0;
        while (Effects.Poll(Time, Due)) {
            const auto &Spec = Due.Effect.Spec;
            const int32 Index = int32(Spec.Target.Number - FirstRecipient);
            if (Stage != Active || !Recipients.IsValidIndex(Index) || Spec.Target != Row(Index)
                || Spec.Source != Npc.Subject || Spec.Context != Npc.Attempts) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy wrong expiry identity or credit at %d"), Index);
                return;
            }
            auto &Record = Recipients[Index];
            const int32 Left = Setup.NextCount(Record.Stacks);
            const int64 Deadline = Setup.Deadline(LastCast, Left);
            const auto Expected = Left ? EEffectChange::Reduced : EEffectChange::Expired;
            if (Record.Credit != Npc.Id || Due.PreviousStacks != Record.Stacks || Due.Change != Expected
                || Spec.Stacks != (Left ? Left : Record.Stacks) || Due.Time.GetTicks() != Deadline) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy expiry row=%d stacks=%d expected=%d time=%lld expected=%lld"),
                    Index, Spec.Stacks, Left, Due.Time.GetTicks(), Deadline);
                return;
            }
            ++Changed;
            Record.Stacks = Left;
            Record.Bonus = Left ? GameplayEffectUtilities::ComputeStackedModifierMagnitude(Record.Unit, Left,
                Setup.Effect().Modifiers[0].ModifierOp) : 0.f;
            if (!Left) ++Ended;
            for (const auto &Peer : Peers) {
                if (Peer->Current()) Peer->Stream().Emit({Spec.Target, Faded, uint32(Left), Due.Time.GetTicks()}, EAudience::Public);
            }
        }
        if (!Changed) return;
        if (Ended == Setup.Count && !Effects.Num()) Stage = Expired;
        PublishAll();
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy decay=%d remaining=%d"), Changed, Recipients[0].Stacks);
        if (Stage == Expired) {
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy expired=%d delivery_lag_ms=%.3f"), Ended,
                (Time - FTimespan(Setup.Deadline(LastCast, 0))).GetTotalMilliseconds());
        }
    }

    void Join(APlayerController &Controller, UMassAbilityLink &Link, const FMythicEntityId &Id) {
        auto Peer = MakeShared<FPeer>();
        Peers.Add(Peer);
        Peer->Player = &Controller;
        Peer->Identity = Id;
        Peer->bCaster = !Player.Id.IsValid() && (!Controller.IsLocalController() || Setup.Viewers == 1);
        if (Peer->bCaster) Player = {Id, Caster, Setup.Limit};
        Peer->Link = &Link;
        if (!Authority) Authority = MakeShared<FMassAbilityAuthority>([this] { return Now(); },
            [this](int64 Through) { Advance(Through); });
        if (!Link.StartSharedAuthority(Schema, Authority.ToSharedRef(),
            [this, Peer](const FIntent &Input, int64 Received) { return Execute(*Peer, Input, Received); })) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy authority failed to start"));
            return;
        }
        auto &Server = Peer->Stream();
        Server.SetAccess(Caster, Peer->bCaster ? EAccess::Controlled : EAccess::Visible);
        if (!Peer->bCaster) Server.SetAccess(Viewer, EAccess::Controlled);
        if (Stage) {
            Peer->Traffic.Begin(Link);
            Publish(*Peer);
        }
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy %s driver=%d actor=%s"),
            Stage ? TEXT("rejoin") : TEXT("joined"), Peer->bCaster, *Link.GetOwner()->GetName());
    }

    void Poll() {
        Peers.RemoveAllSwap([](const auto &Peer) { return !Peer->Current(); });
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

struct FObserver {
    FCasts Forecasts;
    FGrantHandle Grant;
    TWeakObjectPtr<UMassAbilityLink> Link;
    FTraffic Traffic;
    TArray<int32> Remaining;
    int32 Expirations = 0;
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

    void Play(TConstArrayView<FPlayback> Items, const FScenario &Setup) {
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
                const int64 Start = Link->Replica().Confirmed().Read(AppliedAt).Get(0);
                if (!Start || !Remaining.IsValidIndex(Index) || Cue.Subject != Row(Index) || !Remaining[Index]
                    || Cue.Instance != uint32(Setup.NextCount(Remaining[Index]))
                    || Cue.Payload != Setup.Deadline(Start, int32(Cue.Instance))) {
                    UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy invalid decay target=%d left=%u time=%lld"), Index, Cue.Instance, Cue.Payload);
                    continue;
                }
                Remaining[Index] = int32(Cue.Instance);
                if (!Cue.Instance) ++Expirations;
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
            Remaining.Init(Setup.Limit, Setup.Count);
            Traffic.Begin(*Link);
            if (!bCaster) return true;
            if (State.Read(Budget) != Setup.Limit) return false;
            for (const auto Variant : {EVariant::Heavy, EVariant::Exhaust, EVariant::Standard}) {
                if (!Link->Submit({Self, Caster, CastAction, uint32(Variant)})) return false;
            }
            return State.NumPending() == 3 && State.Read(Budget) == Setup.Limit - 3;
        }
        if (Stage == Ready) return true;
        if (Stage == Active || Stage == Expired) {
            for (int32 I = 0; I < Setup.Count; ++I) {
                const int32 LayersExpected = bStarted ? Remaining[I] : 0;
                if ((Stage == Active) != (LayersExpected > 0)) return false;
                const uint32 PowerExpected = FPlatformMath::AsUInt(Setup.Amount(I) * LayersExpected);
                if (Data.Read({Row(I), Power}) != PowerExpected || Data.Read({Row(I), Layers}) != LayersExpected) return false;
            }
            if (bStarted) {
                const double Seen = FPlatformTime::Seconds();
                UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy seen_layers=%d at=%.6f elapsed_ms=%.3f"), Remaining[0],
                    Seen, (Seen - Traffic.Start) * 1000.);
            }
            if (Stage == Active) {
                bActive = true;
                return true;
            }
            if (bStarted) {
                if (!bActive || Expirations != Setup.Count || MassCues != Setup.Limit - 1) return false;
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
        Channel.OnPlayback.AddLambda([this, &Setup](TConstArrayView<FPlayback> Items) { Play(Items, Setup); });
        Channel.OnFrame.AddLambda([this, &Setup](const FUpdate &Frame) {
            if (!Inspect(Frame, Setup)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy mismatch rev=%llu phase=%lld rows=%d predicted=%d confirmed=%d cancelled=%d player=%d npc=%d expired=%d"),
                    Frame.Revision, Link->Replica().Read(Phase).Get(0), Link->Replica().Confirmed().Num(),
                    Predicted, Confirmed, Cancelled, PlayerCues, MassCues, Expirations);
            }
        });
        if (!Forecasts.Initialize()) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy forecast setup failed"));
            return;
        }
        Grant = Forecasts.Grant(Caster);
        const auto Predict = [this](const FIntent &Input, FPreview &Preview) {
            const auto Available = Preview.Read(Budget);
            if (Input.Action != CastAction || Input.Instigator != Caster || Input.Target != Caster || !Available) return false;
            int32 Points = int32(*Available);
            // Predict the base price to exercise server correction and rejection.
            if (!Forecasts.Pay({Caster, Caster, Grant, 1}, Points, 1, true)) return false;
            Preview.Set(Budget, Points);
            Preview.Emit({Caster, Applied, 0, 1});
            return true;
        };
        if (!Channel.StartReceiver(Schema, Predict)) UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy receiver failed to start"));
    }
};

struct FSession {
    FRun Trial;
    FObserver Observer;
    TWeakObjectPtr<UMassAbilityRelay> Relay;

    bool Route(UMassAbilityLink &Link) const {
        if (!Trial.Setup.bRelay || Link.RouteThrough(*Relay)) return true;
        UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy could not attach game state relay"));
        return false;
    }

    void Visit(APlayerController &Controller, AActor &Endpoint) {
        if (!Endpoint.HasActorBegunPlay()) return;
        auto *Link = Endpoint.FindComponentByClass<UMassAbilityLink>();
        if (!Link && Controller.HasAuthority()) {
            const auto *State = Controller.GetPlayerState<AMythicPlayerState>();
            if (!Controller.GetPawn() || !State || !State->GetPersistentEntityId().IsValid()) return;
            Link = NewObject<UMassAbilityLink>(&Endpoint);
            Link->RegisterComponent();
            if (Route(*Link)) Trial.Join(Controller, *Link, State->GetPersistentEntityId());
        }
        if (Link && Controller.IsLocalController() && !Observer.Link.IsValid() && Endpoint.HasLocalNetOwner()) {
            if (Route(*Link)) Observer.Start(*Link, Trial.Setup);
        }
    }

    void Tick(UWorld *World) {
        if (!World || World->WorldType != EWorldType::Game || !World->HasBegunPlay()
            || World->IsNetMode(NM_Standalone) || !World->GetMapName().Contains(TEXT("IslandMap_WP"))) return;
        if (World->IsNetMode(NM_Client) && Observer.Link.IsValid()) return;
        if (Trial.Setup.bRelay && !Relay.IsValid()) {
            Relay = UMassAbilityRelay::FindOrCreate(*World);
            if (!Relay.IsValid()) return;
        }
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
