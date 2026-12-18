#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Engine/NetConnection.h"
#include "EngineUtils.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Mass/MythicMassSignals.h"
#include "MassAbilityRuntime.h"
#include "MassAbilityLink.h"
#include "Misc/CommandLine.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicNpcReplication.h"
#include "Tests/GAS/MythicAbilityNetworkTestTypes.h"
#include "Tests/GAS/MythicModifierTrial.h"
#include "Tests/GAS/MythicResidentMemory.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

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
constexpr uint32 Prepared = 4;
constexpr uint32 Applied = 1;
constexpr uint32 Faded = 2;
constexpr uint32 Died = 3;
constexpr int64 Ready = 1;
constexpr int64 Active = 2;
constexpr int64 Expired = 3;
constexpr int64 Replaced = 4;
constexpr int64 Complete = 5;
constexpr int64 Priming = 6;

enum class EVariant : uint32 { Standard, Heavy, Exhaust };
enum class EHosts { Mass, Pool, Resident, Private, Full };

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
    bool bSourceDeath = false;
    EHosts Hosts = EHosts::Mass;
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
        bSourceDeath = FParse::Param(Args, TEXT("MythicStudySourceDeath"));
        if (FParse::Param(Args, TEXT("MythicStudyPool"))) Hosts = EHosts::Pool;
        if (FParse::Param(Args, TEXT("MythicStudyResident"))) Hosts = EHosts::Resident;
        if (FParse::Param(Args, TEXT("MythicStudyPrivate"))) Hosts = EHosts::Private;
        if (FParse::Param(Args, TEXT("MythicStudyFull"))) Hosts = EHosts::Full;
        Buff.Reset(LoadClass<UGameplayEffect>(nullptr, MythicEffectStudy::PowerStack));
        if (!Buff.IsValid() || !MythicEffectStudy::HasSharedModifier(Effect())) return false;
        Limit = Effect().GetStackLimitCount();
        const auto Expiry = Effect().GetStackExpirationPolicy();
        bLoseStack = Expiry == EGameplayEffectStackingExpirationPolicy::RemoveSingleStackAndRefreshDuration;
        if (bSourceDeath && (!bLoseStack || !FParse::Param(Args, TEXT("MythicPopulationQA")))) return false;
        return (bLoseStack || Expiry == EGameplayEffectStackingExpirationPolicy::ClearEntireStack)
            && Effect().StackDurationRefreshPolicy == EGameplayEffectStackingDurationPolicy::RefreshOnSuccessfulApplication
            && Effect().bFactorInStackCount && Limit >= 3 && Count > 1 && Viewers > 0 && Duration > 0.f && Magnitude > 0.f;
    }

    bool IsReference() const { return Hosts == EHosts::Full || Hosts == EHosts::Private; }

    const TCHAR *HostName() const {
        switch (Hosts) {
        case EHosts::Pool: return TEXT("pool");
        case EHosts::Resident: return TEXT("resident");
        case EHosts::Private: return TEXT("private");
        case EHosts::Full: return TEXT("full");
        default: return TEXT("mass");
        }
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
    uint64 Parts = 0;

    void SampleParts(bool bAuthority, const UMassAbilityLink &Link) {
        const auto &Stats = bAuthority ? Link.Sent() : Link.Received();
        if (Parts == Stats.Parts) return;
        Parts = Stats.Parts;
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy %s_parts=%llu at=%.6f session=%s"),
            bAuthority ? TEXT("submitted") : TEXT("received"), Parts, FPlatformTime::Seconds(), *Link.GetSession().ToString());
    }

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
    bool bPrepared = false;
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
    FEffectHandle Effect;
    int32 Stacks = 0;
    float Unit = 0;
    float Bonus = 0;
};

struct FNativeTarget {
    TWeakObjectPtr<AMythicNpcHusk> Body;
    TWeakObjectPtr<AMythicAbilityNetworkReference> Reference;
    uint64 Activation = 0;
    FActiveGameplayEffectHandle Effect;
    float Base = 0.f;

    UMythicAbilitySystemComponent *Resolve(const FRecord &Record) const {
        if (auto *Actor = Reference.Get()) return Actor->ASC;
        auto *Owner = Body.Get();
        if (!Owner || !Activation || Owner->GetActivation() != Activation
            || Owner->GetMassSource() != Record.Entity || Owner->GetEntityId() != Record.Id) return nullptr;
        return &Owner->Abilities();
    }
};

struct FHostChange {
    int32 Index;
    int32 Before;
    int32 After;
    int64 At;
    FMythicEntityId Credit;
    bool bPremature;
};

struct FNativeHosts {
    TWeakObjectPtr<UAbilitySystemComponent> Player;
    TOptional<TGuardValue<FMythicHuskPoolConfig>> StudyCapacity;
    TArray<FNativeTarget> Targets;
    TArray<FHostChange> Changes;
    int32 Claimed = 0;
    int32 Observed = 0;
    int64 MaxDrift = 0;
    bool bShortfall = false;

    bool Prepare(UMythicLivingWorldSubsystem &Living, const APlayerController &Driver, const FScenario &Setup,
                 TConstArrayView<FRecord> Records) {
        const auto *State = Driver.GetPlayerState<AMythicPlayerState>();
        if (!State) return false;
        Player = State->GetAbilitySystemComponent();
        if (!Player.IsValid()) return false;
        const bool bReference = Setup.IsReference();
        const bool bFull = Setup.Hosts == EHosts::Full;
        const bool bResident = Setup.Hosts == EHosts::Resident;
        if (bResident) {
            auto &Config = GetMutableDefault<UMythicPopulationSettings>()->HuskPool;
            auto Capacity = Config;
            Capacity.HostHuskLimit += Records.Num();
            Capacity.ServerHuskLimit += Records.Num();
            Capacity.HusksPerPlayer += Records.Num();
            StudyCapacity.Emplace(Config, Capacity);
        }
        Targets.SetNum(Records.Num());
        Changes.Reserve(Records.Num());
        int32 FirstMissing = INDEX_NONE;
        for (int32 I = 0; I < Records.Num(); ++I) {
            const auto &Record = Records[I];
            auto &Slot = Targets[I];
            if (bReference) {
                auto *Owner = Living.GetWorld()->SpawnActor<AMythicAbilityNetworkReference>();
                if (!Owner) return false;
                Owner->Index = I;
                // Only the bonus is public. Seed a nonzero private base to catch replication to observers.
                Owner->ASC->SetNumericAttributeBase(Setup.Effect().Modifiers[0].Attribute, Setup.Magnitude);
                if (bFull) Owner->SetReplicates(true);
                Slot.Reference = Owner;
            } else {
                auto *Body = Living.ClaimHit(Record.Entity, Record.Id);
                if (!Body) {
                    if (FirstMissing == INDEX_NONE) FirstMissing = I;
                    continue;
                }
                Slot.Body = Body;
                Slot.Activation = Body->GetActivation();
                if (bResident) Body->KeepForStudy(true);
            }
            const auto *ASC = Slot.Resolve(Record);
            if (!ASC || ASC->GetOwner()->GetIsReplicated() != bFull || (!bReference && ASC->GetIsReplicated())) return false;
            Slot.Base = ASC->GetNumericAttribute(Setup.Effect().Modifiers[0].Attribute);
            if (bReference && Slot.Base != Setup.Magnitude) return false;
            ++Claimed;
        }
        if (FirstMissing != INDEX_NONE) {
            const auto &Manager = Living.GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
            const auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Records[FirstMissing].Entity);
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy first_missing=%d kind=%s role=%s"),
                FirstMissing, *Identity.GetKindTag().ToString(), *Identity.GetRoleTag().ToString());
            bShortfall = Setup.Hosts == EHosts::Pool;
            return false;
        }
        if (Setup.Hosts == EHosts::Pool) {
            const double Until = UMythicClockSubsystem::Now(*Living.GetWorld()) + Setup.Duration * (Setup.Limit + 1);
            for (const auto &Record : Records) {
                if (!Living.RequestHusk(Record.Entity, Record.Id, EMythicHuskDemand::Effect, {}, 0., Until)) return false;
            }
        }
        return true;
    }

    bool Apply(const FScenario &Setup, TArrayView<FRecord> Records, const FCastSource &Source, FGameplayEffectSpec &Spec) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_GASApply);
        auto *Origin = Source.Subject == Caster ? Player.Get() : Targets[0].Resolve(Records[0]);
        if (!Origin) return false;
        auto Context = Origin->MakeEffectContext();
        auto *Credit = FMythicGameplayEffectContext::ExtractEffectContext(Context);
        if (!Credit) return false;
        Credit->StatusSource = Source.Id;
        Spec.SetContext(Context);
        const auto &Attribute = Setup.Effect().Modifiers[0].Attribute;
        for (int32 I = 0; I < Records.Num(); ++I) {
            auto &Slot = Targets[I];
            auto &Record = Records[I];
            auto *ASC = Slot.Resolve(Record);
            if (!ASC) return false;
            if (Setup.Seed) Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Setup.Amount(I));
            const auto Handle = Origin->ApplyGameplayEffectSpecToTarget(Spec, ASC);
            const auto *ActiveEffect = ASC->GetActiveGameplayEffect(Handle);
            if (!ActiveEffect || (Record.Stacks && Slot.Effect != Handle)) return false;
            const auto &AppliedSpec = ActiveEffect->Spec;
            const auto *Actual = FMythicGameplayEffectContext::ExtractEffectContext(AppliedSpec.GetEffectContext());
            if (!Actual || Actual->StatusSource != Source.Id || AppliedSpec.GetStackCount() != FMath::Min(Record.Stacks + 1, Setup.Limit)) return false;
            Slot.Effect = Handle;
            Record.Credit = Actual->StatusSource;
            Record.Stacks = AppliedSpec.GetStackCount();
            Record.Bonus = AppliedSpec.GetModifierMagnitude(0);
            const float Current = ASC->GetNumericAttribute(Attribute);
            if (!FMath::IsNearlyEqual(Current, Slot.Base + Record.Bonus)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy wrong GAS value target=%d base=%.6f bonus=%.6f current=%.6f"), I, Slot.Base, Record.Bonus, Current);
                return false;
            }
        }
        return true;
    }

    void RecordChange(const UAbilitySystemComponent &ASC, int32 Index, int32 Before, int32 After,
                      const FActiveGameplayEffect &Effect, bool bPremature = false) {
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Effect.Spec.GetEffectContext());
        const auto &Slot = Targets[Index];
        auto *Body = Slot.Body.Get();
        const auto *Reference = Slot.Reference.Get();
        const auto *World = ASC.GetWorld();
        // Park clears readiness before GAS reports removals. The original lease and effect must still match.
        const bool bParking = Body && bPremature && !After && Body->IsParkingForStudy(Slot.Activation);
        const bool bOwner = Body ? &Body->Abilities() == &ASC && (bParking || Slot.Activation == Body->GetActivation())
                                 : Reference && Reference->ASC.Get() == &ASC;
        if (!World || !Context || Slot.Effect != Effect.Handle || !bOwner) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy changed source or recipient at row=%d"), Index);
            return;
        }
        if (bParking) UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy parking_row=%d stacks=%d"), Index, Before);
        Changes.Add({Index, Before, After, FTimespan::FromSeconds(World->GetTimeSeconds()).GetTicks(),
                     Context->StatusSource, bPremature});
    }

    bool Observe(TConstArrayView<FRecord> Records) {
        for (int32 I = 0; I < Targets.Num(); ++I) {
            const auto &Slot = Targets[I];
            auto *ASC = Slot.Resolve(Records[I]);
            auto *Events = ASC ? ASC->GetActiveEffectEventSet(Slot.Effect) : nullptr;
            if (!Events) return false;
            Events->OnStackChanged.AddLambda([this, I, ASC](FActiveGameplayEffectHandle Handle, int32 Current, int32 Previous) {
                const auto *Effect = ASC->GetActiveGameplayEffect(Handle);
                if (Effect) RecordChange(*ASC, I, Previous, Current, *Effect);
                else UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy missing active effect at stack change"));
            });
            Events->OnEffectRemoved.AddLambda([this, I, ASC](const FGameplayEffectRemovalInfo &Info) {
                if (Info.ActiveEffect && !Info.bPredictionRejected) {
                    RecordChange(*ASC, I, Info.StackCount, 0, *Info.ActiveEffect, Info.bPrematureRemoval);
                } else UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy missing confirmed effect at row %d"), I);
            });
        }
        return true;
    }

    bool Read(const FScenario &Setup, const FHostChange &Change, int64 Deadline, FRecord &Record) {
        const auto &Slot = Targets[Change.Index];
        auto *ASC = Slot.Resolve(Record);
        if (!ASC || Change.Credit != Record.Credit || Change.Before != Record.Stacks
            || Setup.NextCount(Record.Stacks) != Change.After) return false;
        const auto *Effect = ASC->GetActiveGameplayEffect(Slot.Effect);
        if ((Effect ? Effect->Spec.GetStackCount() : 0) != Change.After) return false;
        Record.Bonus = Effect ? Effect->Spec.GetModifierMagnitude(0) : 0.f;
        const float Current = ASC->GetNumericAttribute(Setup.Effect().Modifiers[0].Attribute);
        if (!FMath::IsNearlyEqual(Current, Slot.Base + Record.Bonus)) return false;
        ++Observed;
        MaxDrift = FMath::Max(MaxDrift, FMath::Abs(Change.At - Deadline));
        return true;
    }

    void CheckRetention(TConstArrayView<FRecord> Records, const UMythicPersistentNPCRegistry &Registry) const {
        if (!StudyCapacity) return;
        int32 Living = 0;
        for (int32 I = 0; I < Records.Num(); ++I) {
            const auto &Record = Records[I];
            if (Registry.IsPermaDead(Record.Id)) continue;
            if (!Targets[I].Resolve(Record)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy lost resident host at row=%d"), I);
                return;
            }
            ++Living;
        }
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy retained=%d terminal=%d"), Living, Records.Num() - Living);
    }

    void Release() {
        if (!StudyCapacity) return;
        StudyCapacity.Reset();
        for (const auto &Slot : Targets) {
            auto *Body = Slot.Body.Get();
            if (Body && Body->GetActivation() == Slot.Activation) Body->KeepForStudy(false);
        }
    }
};

struct FRun {
    FScenario Setup;
    TArray<TSharedPtr<FPeer>> Peers;
    TArray<FRecord> Recipients;
    TMap<FMythicEntityId, int32> ById;
    TWeakObjectPtr<UMythicCausalFabric> Fabric;
    TWeakObjectPtr<UMythicPersistentNPCRegistry> Registry;
    TArray<FMythicWorldEvent> Events;
    uint32 LastEvent = 0;
    FCastSource Player, Npc;
    int32 Denied = 0;
    int32 Ended = 0;
    int32 Deaths = 0;
    bool bSourceRemoved = false;
    int32 RemovedStacks = 0;
    int32 ActiveStacks = 0;
    int32 SentStacks = INDEX_NONE;
    int64 Stage = 0;
    int64 LastCast = 0;
    TSharedPtr<FMassAbilityAuthority> Authority;
    FCasts Casts;
    FActiveEffects Effects;
    FNativeHosts Native;
    TOptional<FResidentMemory> BeforeCast;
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
        ById.Reset();
        ById.Reserve(Setup.Count);
        int32 WithoutHost = 0;
        int32 Players = 0;
        for (const auto &Hit : Hits) {
            if (!Hit.MassEntity.IsSet() || !Hit.EntityId.IsValid() || ById.Contains(Hit.EntityId)) continue;
            // Player movement also registers a Mass obstacle.
            if (Hit.EntityId.GetDomain() == EMythicEntityDomain::PlayerCharacter) {
                ++Players;
                continue;
            }
            ById.Add(Hit.EntityId, Recipients.Num());
            WithoutHost += !Living->FindHusk(Hit.MassEntity);
            auto &Record = Recipients.AddDefaulted_GetRef();
            Record.Entity = Hit.MassEntity;
            Record.Id = Hit.EntityId;
            if (Recipients.Num() == Setup.Count) break;
        }
        if (Recipients.Num() != Setup.Count) return false;
        Fabric = Living->GetCausalFabric();
        Registry = Living->GetPersistentNPCRegistry();
        if (!Fabric.IsValid() || !Registry.IsValid()) return false;
        LastEvent = Fabric->GetTotalEventCount();
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy npc_targets=%d player_obstacles=%d"), Recipients.Num(), Players);
        Npc = {Recipients[0].Id, Row(0), Setup.Limit};
        if (!Casts.Initialize()) return false;
        Player.Grant = Casts.Grant(Player.Subject);
        Npc.Grant = Casts.Grant(Npc.Subject);
        if (!Player.Grant.IsValid() || !Npc.Grant.IsValid()) return false;
        const int32 Initial = Living->NumActiveHusks();
        const auto Memory = FResidentMemory::Read();
        const double Begin = FPlatformTime::Seconds();
        bool bReady;
        if (Setup.Hosts == EHosts::Mass) {
            Buff = Effects.Define(MythicEffectStudy::LifetimeOf(Setup.Effect()));
            bReady = Buff != INDEX_NONE;
            Effects.Reserve(Setup.Count);
        } else {
            bReady = Native.Prepare(*Living, Driver, Setup, Recipients);
        }
        const double Ms = (FPlatformTime::Seconds() - Begin) * 1000.;
        const int32 Missing = Setup.Hosts == EHosts::Mass ? 0 : Setup.Count - Native.Claimed;
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy hosts=%s claimed=%d missing=%d active_before=%d active_after=%d startup_ms=%.4f %s"),
            Setup.HostName(), Native.Claimed, Missing, Initial, Living->NumActiveHusks(), Ms, *FResidentMemory::Read().Delta(Memory));
        if (!bReady) {
            if (Native.bShortfall) {
                UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy admission_failed"));
            } else {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy unavailable before payment"));
            }
            return false;
        }
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy selected=%d without_host=%d nearby=%d viewers=%d bubble=%d"),
            Recipients.Num(), WithoutHost, Hits.Num(), Peers.Num(), Setup.bBubble);
        return true;
    }

    void PublishAll() {
        if ((Stage == Active || Stage == Expired) && SentStacks != ActiveStacks) {
            SentStacks = ActiveStacks;
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy sent_layers=%d at=%.6f"), ActiveStacks, FPlatformTime::Seconds());
        }
        for (const auto &Peer : Peers) if (Peer->Current()) Publish(*Peer);
    }

    void Publish(FPeer &Peer) const {
        auto &Server = Peer.Stream();
        for (int32 I = 0; I < Recipients.Num(); ++I) {
            const auto Subject = Row(I);
            const auto &Record = Recipients[I];
            Server.SetAccess(Subject, EAccess::Visible);
            if (Setup.Hosts == EHosts::Full) continue;
            Server.Publish({Subject, Power}, FPlatformMath::AsUInt(Record.Bonus), EAudience::Public);
            Server.Publish({Subject, Layers}, Record.Stacks, EAudience::Public);
        }
        if (Stage == Active) Server.Publish(AppliedAt, LastCast, EAudience::Public);
        Server.Publish(Budget, Player.Points, EAudience::Owner);
        Server.Publish(Phase, Stage, EAudience::Public);
    }

    bool ApplyRows(FGameplayEffectSpec &Spec, const FCastSource &Source) {
        if (!Setup.Seed) Spec.CalculateModifierMagnitudes();
        FEffectSpec Application{Buff, Source.Subject, {}, Source.Attempts, FTimespan::FromSeconds(Setup.Duration)};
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
            Record.Effect = Event.Effect.Handle;
            if (Setup.Seed) {
                Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Setup.Amount(I));
                Spec.CalculateModifierMagnitudes();
            }
            Record.Unit = Spec.Modifiers[0].GetEvaluatedMagnitude();
            Spec.SetStackCount(Record.Stacks);
            Record.Bonus = Spec.GetModifierMagnitude(0);
        }
        return true;
    }

    bool Activate(FCastSource &Source, int32 Cost, int64 Received) {
        if ((Setup.Hosts == EHosts::Mass && Effects.GetTime().GetTicks() != Received)
            || Casts.Actions.GetTime().GetTicks() != Received) return false;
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
        float Duration;
        if (!Spec.AttemptCalculateDurationFromDef(Duration) || Duration != Setup.Duration) return false;
        if (!Casts.Pay(Input, Source.Points, Cost, false) || Forecast != Source.Points) return false;
        ++Source.Casts;
        const bool bApplied = Setup.Hosts == EHosts::Mass ? ApplyRows(Spec, Source) : Native.Apply(Setup, Recipients, Source, Spec);
        if (!bApplied) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy incomplete application after payment"));
            return false;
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
        if (Input.Action == Prepared && Stage == Priming && !Peer.bPrepared) {
            Peer.bPrepared = true;
            if (!Peers.ContainsByPredicate([](const auto &Test) { return !Test->bPrepared; })) {
                Stage = Ready;
                PublishAll();
            }
            return true;
        }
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
        if (!Player.Casts && FParse::Param(FCommandLine::Get(), TEXT("LLM"))) BeforeCast = FResidentMemory::Read();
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
            if (Setup.Hosts != EHosts::Mass && !Native.Observe(Recipients)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy failed to observe native stack changes"));
                return false;
            }
            ActiveStacks = Setup.Limit;
            Stage = Active;
        }
        const double Changed = FPlatformTime::Seconds();
        if (Stage == Active && BeforeCast) {
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy active_targets=%d %s"), Setup.Count,
                *FResidentMemory::Read().Delta(*BeforeCast));
        }
        const double PublishStart = FPlatformTime::Seconds();
        PublishAll();
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy player_casts=%d npc_casts=%d denied=%d recipients=%d apply_ms=%.4f publish_ms=%.4f"),
            Player.Casts, Npc.Casts, Denied, Recipients.Num(), (Changed - Start) * 1000., (FPlatformTime::Seconds() - PublishStart) * 1000.);
        return true;
    }

    void ReportChange(int32 Index, int32 Left, int64 At, bool bDied = false) {
        auto &Record = Recipients[Index];
        if (bDied) {
            ++Deaths;
            bSourceRemoved |= Record.Id == Npc.Id;
            RemovedStacks += Record.Stacks;
            Record.Bonus = 0.f;
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy death_row=%d cancelled_stacks=%d"), Index, Record.Stacks);
        } else {
            ActiveStacks = Left;
        }
        const FCue Cue{Row(Index), bDied ? Died : Faded, uint32(bDied ? Record.Stacks : Left), At};
        Record.Stacks = Left;
        if (!Left) ++Ended;
        for (const auto &Peer : Peers) {
            if (Peer->Current()) Peer->Stream().Emit(Cue, EAudience::Public);
        }
    }

    int32 ReadChanges() {
        if (Native.Changes.IsEmpty()) return 0;
        TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_GASRead);
        // GAS timer callbacks can arrive in heap order. Match equal deadlines by original application order.
        Native.Changes.Sort([](const FHostChange &A, const FHostChange &B) {
            if (A.After != B.After) return A.After > B.After;
            return A.Index < B.Index;
        });
        for (const auto &Change : Native.Changes) {
            auto &Record = Recipients[Change.Index];
            const int64 Deadline = Setup.Deadline(LastCast, Change.After);
            if (Change.bPremature && Stage == Active && Record.Stacks && Change.Before == Record.Stacks
                && Change.Credit == Npc.Id && Registry->IsPermaDead(Record.Id)) {
                ReportChange(Change.Index, 0, Change.At, true);
                continue;
            }
            if (Change.bPremature || Stage != Active || Record.Credit != Npc.Id || !Native.Read(Setup, Change, Deadline, Record)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy invalid native expiry row=%d stacks=%d"), Change.Index, Change.After);
                return 0;
            }
            ReportChange(Change.Index, Change.After, Deadline);
        }
        const int32 Count = Native.Changes.Num();
        Native.Changes.Reset();
        return Count;
    }

    int32 PollChanges(FTimespan Time) {
        FEffectEvent Due;
        int32 Changed = 0;
        while (Effects.Poll(Time, Due)) {
            const auto &Spec = Due.Effect.Spec;
            const int32 Index = int32(Spec.Target.Number - FirstRecipient);
            if (Stage != Active || !Recipients.IsValidIndex(Index) || Spec.Target != Row(Index)
                || Spec.Source != Npc.Subject || Spec.Context != Npc.Attempts) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy wrong expiry identity or credit at %d"), Index);
                return 0;
            }
            auto &Record = Recipients[Index];
            const int32 Left = Setup.NextCount(Record.Stacks);
            const int64 Deadline = Setup.Deadline(LastCast, Left);
            const auto Expected = Left ? EEffectChange::Reduced : EEffectChange::Expired;
            if (Record.Credit != Npc.Id || Due.PreviousStacks != Record.Stacks || Due.Change != Expected
                || Spec.Stacks != (Left ? Left : Record.Stacks) || Due.Time.GetTicks() != Deadline) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy expiry row=%d stacks=%d expected=%d time=%lld expected=%lld"),
                    Index, Spec.Stacks, Left, Due.Time.GetTicks(), Deadline);
                return 0;
            }
            ++Changed;
            Record.Bonus = Left ? GameplayEffectUtilities::ComputeStackedModifierMagnitude(Record.Unit, Left,
                Setup.Effect().Modifiers[0].ModifierOp) : 0.f;
            ReportChange(Index, Left, Deadline);
        }
        return Changed;
    }

    bool EndSourceLifetime() {
        auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        const auto &Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
        const auto &Source = Recipients[ById.FindChecked(Npc.Id)];
        if (!Manager.IsEntityActive(Source.Entity)) return false;
        const auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Source.Entity);
        if (Identity.GetEntityId() != Npc.Id) return false;
        FMythicDeathRecord Death(Npc.Id, Identity.GetFaction(), Identity.GetRoleTag(), Identity.Cell, false);
        Death.IncidentId = FGuid::NewGuid();
        if (!Death.Publish(*Living) || !MythicMass::MarkDead(*World, Source.Entity, Npc.Id)) return false;
        if (Setup.Hosts == EHosts::Resident || Setup.Hosts == EHosts::Pool) {
            if (auto *Body = Living->FindHusk(Source.Entity)) Body->KeepForStudy(false);
            Living->CancelHuskRequest(Source.Entity);
        }
        return true;
    }

    int32 ReadDeaths(int64 Through) {
        if (Fabric->ReadSince(LastEvent, Events)) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy missed world events"));
            return 0;
        }
        int32 Changed = 0;
        for (const auto &Event : Events) {
            if (Event.EventTag != TAG_WORLD_EVENT_DEATH_PERMANENT) continue;
            const int32 *Index = ById.Find(Event.VictimEntityId);
            if (!Index) continue;
            const auto &Record = Recipients[*Index];
            if (!Record.Stacks) continue;
            if (!Registry->IsPermaDead(Record.Id)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy unconfirmed death at row=%d"), *Index);
                continue;
            }
            if (Setup.Hosts == EHosts::Mass) {
                FEffectEvent Removal;
                if (!Effects.Remove(Record.Effect, Removal) || Removal.Change != EEffectChange::Removed
                    || Removal.PreviousStacks != Record.Stacks || Removal.Effect.Spec.Target != Row(*Index)
                    || Removal.Effect.Spec.Source != Npc.Subject || Removal.Effect.Spec.Context != Npc.Attempts) {
                    UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy wrong effect on death at row=%d"), *Index);
                    continue;
                }
                ReportChange(*Index, 0, Through, true);
                ++Changed;
            } else {
                const auto &Slot = Native.Targets[*Index];
                auto *ASC = Slot.Resolve(Record);
                if (!ASC || !ASC->RemoveActiveGameplayEffect(Slot.Effect)) {
                    UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy missing death removal at row=%d"), *Index);
                }
            }
        }
        return Changed + ReadChanges();
    }

    void Advance(int64 Through) {
        if (!Stage) return;
        const FTimespan Time(Through);
        FActionEvent Late;
        if (Casts.Actions.Poll(Time, Late)) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy unexpected delayed action"));
            return;
        }
        int32 Changed = Setup.Hosts == EHosts::Mass ? PollChanges(Time) : ReadChanges();
        if (Stage == Active) Changed += ReadDeaths(Through);
        if (!Changed) return;
        if (Ended == Setup.Count && !Effects.Num()) {
            ActiveStacks = 0;
            Stage = Expired;
        }
        if (Setup.bSourceDeath && SentStacks == Setup.Limit && ActiveStacks != SentStacks && !bSourceRemoved
            && !EndSourceLifetime()) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy could not record source death"));
            return;
        }
        if (ActiveStacks != SentStacks) {
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy decay=%d remaining=%d dispatch_lag_ms=%.4f"),
                Changed, ActiveStacks, (Time - FTimespan(Setup.Deadline(LastCast, ActiveStacks))).GetTotalMilliseconds());
        }
        PublishAll();
        if (Stage == Expired) {
            if (Setup.bSourceDeath && !bSourceRemoved) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy missed source death"));
            }
            if (Setup.Hosts != EHosts::Mass) {
                UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy native_changes=%d max_timer_drift_ms=%.4f"),
                    Native.Observed, FTimespan(Native.MaxDrift).GetTotalMilliseconds());
                Native.CheckRetention(Recipients, *Registry);
            }
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy expired=%d deaths=%d cancelled_stacks=%d delivery_lag_ms=%.3f"),
                Ended - Deaths, Deaths, RemovedStacks, (Time - FTimespan(Setup.Deadline(LastCast, 0))).GetTotalMilliseconds());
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
            Native.CheckRetention(Recipients, *Registry);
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
        if (Stage || Native.bShortfall || Peers.Num() < Setup.Viewers || !Player.Id.IsValid()) return;
        for (const auto &Peer : Peers) {
            if (!Peer->Link->IsConnected()) return;
        }
        const double Time = FPlatformTime::Seconds();
        if (Time < NextSearch) return;
        NextSearch = Time + Setup.Duration;
        for (const auto &Peer : Peers) {
            if (Peer->bCaster && Select(*Peer->Player)) {
                Stage = Setup.Hosts == EHosts::Full ? Priming : Ready;
                for (const auto &Other : Peers) {
                    Other->Traffic.Begin(*Other->Link);
                    Publish(*Other);
                }
                return;
            }
        }
    }
};

struct FReferenceView {
    TArray<TWeakObjectPtr<AMythicAbilityNetworkReference>> Owners;
    int32 Pending = INDEX_NONE;
    int32 Next = 0;

    bool Ready(UWorld &World, int32 Count) {
        if (Owners.Num() == Count) return true;
        Owners.SetNum(Count);
        int32 Found = 0;
        for (TActorIterator<AMythicAbilityNetworkReference> It(&World); It; ++It) {
            if (!Owners.IsValidIndex(It->Index)) continue;
            if (Owners[It->Index].IsValid()) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy duplicate reference row=%d"), It->Index);
                return false;
            }
            Owners[It->Index] = *It;
            ++Found;
        }
        if (Found == Count) return true;
        Owners.Reset();
        return false;
    }

    bool Received(const FScenario &Setup, TConstArrayView<int32> Remaining) {
        for (; Next < Owners.Num(); ++Next) {
            const auto *Actor = Owners[Next].Get();
            if (!Actor || Actor->Index != Next) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy reference lost at row=%d"), Next);
                return false;
            }
            const bool bRemote = !Actor->HasAuthority();
            if (bRemote && Actor->ASC->GetNumericAttributeBase(Setup.Effect().Modifiers[0].Attribute) != 0.f) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy exposed private Power base at row=%d"), Next);
                return false;
            }
            const FGameplayEffectSpec *Spec = nullptr;
            for (const auto &Effect : &Actor->ASC->GetActiveGameplayEffects()) {
                if (Spec || Effect.Spec.Def != &Setup.Effect()) {
                    UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy unexpected replicated effect at row=%d"), Next);
                    return false;
                }
                Spec = &Effect.Spec;
            }
            const int32 Expected = Remaining.IsEmpty() ? 0 : Remaining[Next];
            if ((Spec ? Spec->GetStackCount() : 0) != Expected) return false;
            if (!Spec) continue;
            if (Spec->GetModifierMagnitude(0) != Setup.Amount(Next) * Expected) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy wrong replicated amount at row=%d"), Next);
                return false;
            }
            const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec->GetEffectContext());
            if (bRemote && Context && Context->StatusSource.IsValid()) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy exposed private source at row=%d"), Next);
                return false;
            }
        }
        Next = 0;
        return true;
    }
};

struct FObserver {
    FReferenceView References;
    bool bPreparing = false;
    FCasts Forecasts;
    FGrantHandle Grant;
    TWeakObjectPtr<UMassAbilityLink> Link;
    FTraffic Traffic;
    TArray<int32> Remaining;
    int32 Expirations = 0;
    int32 ActiveStacks = 0;
    int32 SeenStacks = INDEX_NONE;
    int32 LastDecay = INDEX_NONE;
    int32 Deaths = 0;
    int32 RemovedStacks = 0;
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
            if (Item.Mode == EPlayback::Predict && !Predicted) {
                UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy first_preview_ms=%.4f"), (FPlatformTime::Seconds() - Traffic.Start) * 1000.);
            }
            if (!Confirmed && !PlayerCues && !MassCues
                && (Item.Mode == EPlayback::Confirm || (Item.Mode == EPlayback::Play && Cue.Event == Applied))) {
                UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy first_committed_cue_at=%.6f"), FPlatformTime::Seconds());
            }
            if (Item.Mode == EPlayback::Confirm) {
                ++Confirmed;
                bCorrected |= Confirmed == 1 && Cue.Payload == 2;
            } else if (Item.Mode == EPlayback::Cancel) ++Cancelled;
            else if (Item.Mode == EPlayback::Predict) ++Predicted;
            else if (Item.Mode == EPlayback::Play && Cue.Event == Applied) {
                if (Cue.Subject == Caster) ++PlayerCues;
                else if (Cue.Subject == Row(0)) ++MassCues;
                else UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy wrong cue source"));
            } else if (Item.Mode == EPlayback::Play && (Cue.Event == Faded || Cue.Event == Died)) {
                const int32 Index = int32(Cue.Subject.Number - FirstRecipient);
                const int64 Start = Link->Replica().Confirmed().Read(AppliedAt).Get(0);
                if (!Start || !Remaining.IsValidIndex(Index) || Cue.Subject != Row(Index) || !Remaining[Index]) {
                    UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy invalid recipient for effect removal"));
                    continue;
                }
                if (Cue.Event == Died) {
                    if (Cue.Payload < Start || Cue.Instance != uint32(Remaining[Index])) {
                        UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy invalid cancellation at row=%d"), Index);
                        continue;
                    }
                    ++Deaths;
                    RemovedStacks += Remaining[Index];
                    Remaining[Index] = 0;
                } else {
                    const int32 Left = int32(Cue.Instance);
                    if (Left != Setup.NextCount(Remaining[Index]) || (ActiveStacks == Left && Index <= LastDecay)
                        || Cue.Payload != Setup.Deadline(Start, Left)) {
                        UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy invalid decay target=%d left=%u time=%lld"), Index, Cue.Instance, Cue.Payload);
                        continue;
                    }
                    LastDecay = Index;
                    ActiveStacks = Left;
                    Remaining[Index] = Left;
                }
                if (!Remaining[Index]) ++Expirations;
            }
        }
    }

    bool FinishSample() {
        if (bStarted) {
            if (ActiveStacks == SeenStacks) return true;
            SeenStacks = ActiveStacks;
            const double Seen = FPlatformTime::Seconds();
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy seen_layers=%d at=%.6f parts=%llu elapsed_ms=%.3f"), SeenStacks,
                Seen, Link->Received().Parts, (Seen - Traffic.Start) * 1000.);
            if (SeenStacks) {
                bActive = true;
                return true;
            }
        }
        if (bCheck) return false;
        bCheck = true;
        const auto Self = Link->Replica().Confirmed().Access(Caster) == EAccess::Controlled ? Caster : Viewer;
        return Link->Submit({Self, Caster, Check});
    }

    void PollReference(UWorld &World, const FScenario &Setup) {
        if (!bPreparing && References.Pending == INDEX_NONE) return;
        if (!References.Ready(World, Setup.Count)) return;
        if (bPreparing) {
            bPreparing = false;
            const auto Self = Link->Replica().Confirmed().Access(Caster) == EAccess::Controlled ? Caster : Viewer;
            if (!Link->Submit({Self, Caster, Prepared})) UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy reference handshake failed"));
        } else if (References.Received(Setup, Remaining)) {
            References.Pending = INDEX_NONE;
            if (!FinishSample()) UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy reference completion failed"));
        }
    }

    bool Inspect(const FUpdate &Frame, const FScenario &Setup) {
        const auto &State = Link->Replica();
        const auto &Data = State.Confirmed();
        const int64 Stage = Data.Read(Phase).Get(0);
        const bool bCaster = Data.Access(Caster) == EAccess::Controlled;
        const auto Self = bCaster ? Caster : Viewer;
        if (!bCaster && Data.Read(Budget)) return false;
        auto *World = Link->GetWorld();
        if (Frame.bSnapshot && World->IsNetMode(NM_Client)) {
            if (TActorIterator<AMythicNpcHusk>{World}
                || (Setup.Hosts != EHosts::Full && TActorIterator<AMythicAbilityNetworkReference>{World})) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy replicated a private host"));
                return false;
            }
        }
        if (!Stage) return true;
        if (Data.Num() != Setup.Count + (bCaster ? 1 : 2)) return false;
        if (Stage == Priming) {
            bPreparing = References.Owners.IsEmpty();
            return Setup.Hosts == EHosts::Full && !bStarted;
        }
        if (Stage == Ready && !bStarted) {
            bStarted = true;
            ActiveStacks = Setup.Limit;
            Remaining.Init(ActiveStacks, Setup.Count);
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
            if (Expirations == Setup.Count) ActiveStacks = 0;
            if ((Stage == Active) != (ActiveStacks > 0)) return false;
            for (int32 I = 0; I < Setup.Count; ++I) {
                const int32 LayersExpected = bStarted ? Remaining[I] : 0;
                if (LayersExpected && LayersExpected != ActiveStacks) return false;
                if (Setup.Hosts == EHosts::Full) {
                    if (Data.Read({Row(I), Power}) || Data.Read({Row(I), Layers})) return false;
                    continue;
                }
                const uint32 PowerExpected = FPlatformMath::AsUInt(Setup.Amount(I) * LayersExpected);
                if (Data.Read({Row(I), Power}) != PowerExpected || Data.Read({Row(I), Layers}) != LayersExpected) return false;
            }
            if (Stage == Expired) {
                if (bStarted) {
                    if (!bActive || Expirations != Setup.Count || MassCues != Setup.Limit - 1) return false;
                    UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy observed_deaths=%d cancelled_stacks=%d"), Deaths, RemovedStacks);
                    if (bCaster) {
                        if (!bCorrected || Predicted != 3 || Confirmed != 2 || Cancelled != 1 || PlayerCues
                            || Link->Received().Denials != 1 || State.Read(Budget) != Setup.Limit - 3) return false;
                    } else if (PlayerCues != 2 || Predicted || Confirmed || Cancelled || Link->Received().Denials) return false;
                } else if (!Frame.bSnapshot || Link->Received().Cues || bCaster) return false;
            }
            if (Setup.Hosts != EHosts::Full) return FinishSample();
            if (References.Pending != INDEX_NONE && References.Pending != ActiveStacks) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy missed replicated layer=%d row=%d"),
                    References.Pending, References.Next);
                return false;
            }
            References.Next = 0;
            References.Pending = ActiveStacks;
            return true;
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
        if (Observer.Link.IsValid()) {
            Observer.Traffic.SampleParts(false, *Observer.Link);
            Observer.PollReference(*World, Trial.Setup);
        }
        if (World->IsNetMode(NM_Client) && Observer.Link.IsValid()) return;
        if (Trial.Setup.bRelay && !Relay.IsValid()) {
            Relay = UMassAbilityRelay::FindOrCreate(*World);
            if (!Relay.IsValid()) return;
        }
        Trial.World = World;
        if (!World->IsNetMode(NM_Client)) {
            for (auto &Peer : Trial.Peers) {
                if (Peer->Current()) Peer->Traffic.SampleParts(true, *Peer->Link);
            }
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
    FWorldDelegates::OnWorldCleanup.AddLambda([Session](UWorld *World, bool, bool) {
        if (Session->Trial.World.Get() == World) Session->Trial.Native.Release();
    });
    FWorldDelegates::OnWorldPostActorTick.AddLambda([Session](UWorld *World, ELevelTick, float) {
        Session->Tick(World);
    });
});
}
#endif
