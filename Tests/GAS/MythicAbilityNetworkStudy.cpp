#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Async/ParallelFor.h"
#include "Engine/NetConnection.h"
#include "EngineUtils.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicImpactRules.h"
#include "Settings/MythicCombatSettings.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectFilter.h"
#include "Iris/ReplicationSystem/NetObjectGroupHandle.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicMassSignals.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassAbilityLoadout.h"
#include "MassAbilitySet.h"
#include "MassAbilityLink.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "MassSignalSubsystem.h"
#include "MassReplicationSubsystem.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "Player/MythicPlayerState.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Stats/MythicStatDefinition.h"
#include "Tests/GAS/MythicAbilityNetworkTestTypes.h"
#include "Tests/GAS/MythicChainStudy.h"
#include "Tests/GAS/MythicEffectStudy.h"
#include "Tests/GAS/MythicModifierTrial.h"
#include "Tests/GAS/MythicPaymentStudy.h"
#include "Tests/GAS/MythicResidentMemory.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

DEFINE_LOG_CATEGORY_STATIC(LogAbilityStudy, Log, All);

bool MythicEffectStudy::FCohort::HoldOthers(int32 First) const {
    const double Now = UMythicClockSubsystem::Now(*Fixture.World);
    const auto Others = TConstArrayView<FSubject>(Subjects).Slice(First, Subjects.Num() - First);
    // These effects occupy server slots without borrowing from the player choosing a target.
    for (const auto &Other : Others) {
        if (!Living->RequestHusk(Other.Entity, Other.Id, Now)) return false;
    }
    Living->ServiceHusks(*Manager, Now);
    for (const auto &Other : Others) {
        auto *Body = Living->FindHusk(Other.Entity);
        if (!Body || Body->GetEntityId() != Other.Id) return false;
        Body->KeepForStudy(true);
    }
    return Living->NumActiveHusks() == Others.Num();
}

bool MythicEffectStudy::FCohort::ReleaseOthers(int32 First) const {
    const auto Others = TConstArrayView<FSubject>(Subjects).Slice(First, Subjects.Num() - First);
    for (const auto &Other : Others) {
        auto *Body = Living->FindHusk(Other.Entity);
        if (!Body || Body->GetEntityId() != Other.Id) return false;
        Body->KeepForStudy(false);
        Living->CancelHuskRequest(Other.Entity);
    }
    Living->ServiceHusks(*Manager, UMythicClockSubsystem::Now(*Fixture.World));
    return !Others.ContainsByPredicate([this](const FSubject &Other) { return Living->HasHuskDemand(Other.Entity); });
}

namespace MythicAbilityStudy {
using namespace UE::MassAbilities;
using namespace UE::MassAbilities::Sync;

constexpr uint32 Schema = 9;
constexpr FSubject Caster{1, 1};
constexpr FSubject Viewer{2, 1};
constexpr uint32 FirstRecipient = Viewer.Number + 1;
// A sustained cue watches its field on every subject, including the controlled character.
enum EStudyField : uint32 {
    PhaseField = 1, BudgetField, AppliedAtField, CellField, CastStacksField, ChainDoneField, StaminaField,
    Power, EndedBeforeJoin, Unavailable, Layers, ChainParent, ChainStacks, ChainTime,
    PlayerBonus, NpcBonus, ImpactShield, ImpactHealth
};
constexpr FAddress Phase{Caster, PhaseField};
constexpr FAddress Budget{Caster, BudgetField};
constexpr FAddress AppliedAt{Caster, AppliedAtField};
constexpr FAddress CellIndex{Caster, CellField};
constexpr FAddress CastStacks{Caster, CastStacksField};
constexpr FAddress ChainDone{Caster, ChainDoneField};
constexpr FAddress StaminaAccount{Caster, StaminaField};
constexpr uint32 CastAction = 1;
constexpr uint32 Check = 2;
constexpr uint32 Finish = 3;
constexpr uint32 Prepared = 4;
constexpr uint32 Applied = 1;
constexpr uint32 Faded = 2;
constexpr uint32 Died = 3;
constexpr uint32 KillingBlow = 4;
constexpr uint32 Extra = 5;
constexpr int64 Ready = 1;
constexpr int64 Active = 2;
constexpr int64 Expired = 3;
constexpr int64 Replaced = 4;
constexpr int64 Complete = 5;
constexpr int64 Priming = 6;

enum class EVariant : uint32 { Standard, Heavy, Exhaust };
enum class EHosts { Mass, Pool, Resident, Private, Full };
enum class EPayments { Mass, Gas, Verify };

FSubject Row(int32 Index, uint32 Generation = 1) {
    return {FirstRecipient + uint32(Index), Generation};
}

struct FRegion {
    int32 First = 0;
    int32 End = 0;

    int32 Num() const { return End - First; }
    bool Contains(int32 I) const { return I >= First && I < End; }
    int32 Index() const { return First ? 1 : 0; }
    // Give distant observers a public cue source without revealing the NPC row.
    FSubject Credit() const { return First ? Row(End) : Row(0); }
};

struct FScenario {
    int32 Count = 0;
    int32 Viewers = 0;
    float Duration = 0;
    FTimespan Interval;
    float Magnitude = 0;
    uint32 Seed = 0;
    bool bBubble = false;
    bool bRelay = false;
    bool bStream = false;
    bool bSourceDeath = false;
    bool bTargetDeath = false;
    bool bChain = false;
    bool bContacts = false;
    bool bVerifyContacts = false;
    int32 ContactParts = 1;
    bool bImpacts = false;
    bool bFollowUps = false;
    int32 Stamina = 0;
    int32 FollowCost = 0;
    float FollowPower = 0.f;
    float PlayerShare = 100.f;
    float NpcShare = 100.f;
    bool bFollowPercent = false;
    bool bFollowExtra = false;
    FGameplayTag FollowMeasure;
    float BaseDamage = 0.f;
    float StartingHealth = 0.f;
    float StartingShield = 0.f;
    bool bSplit = false;
    bool bReconnect = false;
    int32 ArrivalWindowMs = 0;
    EHosts Hosts = EHosts::Mass;
    EPayments Payments = EPayments::Mass;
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
        bStream = FParse::Param(Args, TEXT("MythicStudyStream"));
        if (bRelay && bStream) return false;
        bSourceDeath = FParse::Param(Args, TEXT("MythicStudySourceDeath"));
        bTargetDeath = FParse::Param(Args, TEXT("MythicStudyTargetDeath"));
        bSplit = FParse::Param(Args, TEXT("MythicStudySplit"));
        bReconnect = FParse::Param(Args, TEXT("MythicStudyReturn"));
        FParse::Value(Args, TEXT("MythicStudyArrivalWindowMs="), ArrivalWindowMs);
        if (ArrivalWindowMs < 0 || ArrivalWindowMs >= Duration * 1000.) return false;
        if (FParse::Param(Args, TEXT("MythicStudyPool"))) Hosts = EHosts::Pool;
        if (FParse::Param(Args, TEXT("MythicStudyResident"))) Hosts = EHosts::Resident;
        if (FParse::Param(Args, TEXT("MythicStudyPrivate"))) Hosts = EHosts::Private;
        if (FParse::Param(Args, TEXT("MythicStudyFull"))) Hosts = EHosts::Full;
        bContacts = FParse::Param(Args, TEXT("MythicStudyContacts"));
        bVerifyContacts = FParse::Param(Args, TEXT("MythicVerifyContacts"));
        FParse::Value(Args, TEXT("MythicStudyContactParts="), ContactParts);
        if (ContactParts < 1 || (bVerifyContacts && ContactParts == 1)
            || (ContactParts > 1 && (!bContacts || Hosts != EHosts::Mass || ContactParts > Count))) return false;
        FParse::Value(Args, TEXT("MythicStudyPlayerShare="), PlayerShare);
        FParse::Value(Args, TEXT("MythicStudyNpcShare="), NpcShare);
        if (!FMath::IsFinite(PlayerShare) || !FMath::IsFinite(NpcShare) || Share(true) <= 0.f || Share(false) <= 0.f) return false;
        bImpacts = FParse::Param(Args, TEXT("MythicStudyImpacts"));
        FString Method;
        if (FParse::Value(Args, TEXT("MythicStudyPayments="), Method)) {
            if (!bImpacts) return false;
            if (Method == TEXT("gas")) Payments = EPayments::Gas;
            else if (Method == TEXT("verify")) Payments = EPayments::Verify;
            else if (Method != TEXT("mass")) return false;
        }
        if (Payments != EPayments::Mass && Count == MAX_int32) return false;
        if (bImpacts && (!bContacts || Hosts != EHosts::Mass
            || !FParse::Value(Args, TEXT("MythicStudyDamage="), BaseDamage) || !FMath::IsFinite(BaseDamage) || BaseDamage <= 0.f
            || !FParse::Value(Args, TEXT("MythicStudyHealth="), StartingHealth) || !FMath::IsFinite(StartingHealth) || StartingHealth <= 0.f
            || !FParse::Value(Args, TEXT("MythicStudyShield="), StartingShield) || !FMath::IsFinite(StartingShield) || StartingShield < 0.f)) return false;
        bFollowUps = FParse::Param(Args, TEXT("MythicStudyFollowUps"));
        bFollowPercent = FParse::Param(Args, TEXT("MythicStudyFollowPercent"));
        if (bFollowPercent && !bFollowUps) return false;
        FString Basis;
        if (FParse::Value(Args, TEXT("MythicStudyFollowBasis="), Basis)) {
            if (!bFollowPercent) return false;
            if (Basis == TEXT("extra")) bFollowExtra = true;
            else if (Basis == TEXT("health")) FollowMeasure = GAS_MEASURE_HEALTH_LOST;
            else if (Basis == TEXT("shield")) FollowMeasure = GAS_MEASURE_SHIELD_ABSORBED;
            else if (Basis != TEXT("total")) return false;
        }
        if (bFollowUps && (!bImpacts
            || !FParse::Value(Args, TEXT("MythicStudyStamina="), Stamina) || Stamina < 0 || double(float(Stamina)) != Stamina
            || !FParse::Value(Args, TEXT("MythicStudyFollowCost="), FollowCost) || FollowCost <= 0 || double(float(FollowCost)) != FollowCost
            || !FParse::Value(Args, TEXT("MythicStudyFollowDamage="), FollowPower) || !FMath::IsFinite(FollowPower) || FollowPower <= 0.f)) return false;
        if (bFollowPercent) FollowPower /= 100.f;
        bChain = FParse::Param(Args, TEXT("MythicStudyChain"));
        if (bChain && (Hosts != EHosts::Mass || Region(false).Num() < 3)) return false;
        Buff.Reset(LoadClass<UGameplayEffect>(nullptr, MythicEffectStudy::PowerStack));
        if (!Buff.IsValid() || !MythicEffectStudy::HasSharedModifier(Effect())) return false;
        Limit = Effect().GetStackLimitCount();
        const auto Expiry = Effect().GetStackExpirationPolicy();
        bLoseStack = Expiry == EGameplayEffectStackingExpirationPolicy::RemoveSingleStackAndRefreshDuration;
        if ((bSourceDeath || bTargetDeath) && !FParse::Param(Args, TEXT("MythicPopulationQA"))) return false;
        if (bSourceDeath && !bLoseStack) return false;
        return (bLoseStack || Expiry == EGameplayEffectStackingExpirationPolicy::ClearEntireStack)
            && Effect().StackDurationRefreshPolicy == EGameplayEffectStackingDurationPolicy::RefreshOnSuccessfulApplication
            && Effect().bFactorInStackCount && Limit >= 3 && Count > 1 && Viewers > 0 && Magnitude > 0.f
            && FMassAbilityAmount::ReadTime(Duration, Interval) && Interval > FTimespan::Zero()
            && Interval.GetTicks() < MAX_int64 / Limit;
    }

    float Share(bool bPlayer) const { return (bPlayer ? PlayerShare : NpcShare) / 100.f; }

    FRegion Region(bool bDistant) const {
        if (!bSplit) return {0, Count};
        return bDistant ? FRegion{Count / 2, Count} : FRegion{0, Count / 2};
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
        return Start + Intervals * Interval.GetTicks();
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

    MythicEffectStudy::FModifierTrial Trial() const {
        const auto &BuffEffect = Effect();
        return {BuffEffect, BuffEffect.Modifiers[0], Magnitude, Duration};
    }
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
#if UE_WITH_IRIS
        if (bAuthority) {
            const auto Quantization = FMythicNpcSnapshot::QuantizationStats();
            if (!Quantization.IsEmpty()) UE_LOG(LogAbilityStudy, Display, TEXT("NpcQuantization %s"), *Quantization);
            const auto Comparison = FMythicNpcSnapshot::ComparisonStats();
            if (!Comparison.IsEmpty()) UE_LOG(LogAbilityStudy, Display, TEXT("NpcComparison %s"), *Comparison);
        }
#endif
        const auto &Stats = bAuthority ? Link.Sent() : Link.Received();
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy %s_pass driver=%d updates=%llu snapshots=%llu parts=%llu payload=%llu cues=%llu denied=%llu in_bytes=%u out_bytes=%u elapsed_ms=%.3f raw_bytes=%llu codec_us=%.3f relayed=%llu streamed=%llu unrouted=%llu backlog=%d session=%s"),
            bAuthority ? TEXT("authority") : TEXT("receiver"), bCaster, Stats.Updates, Stats.Snapshots, Stats.Parts,
            Stats.PayloadBytes, Stats.Cues, Stats.Denials, Connection.IsValid() ? uint32(Connection->InTotalBytes) - In : 0,
            Connection.IsValid() ? uint32(Connection->OutTotalBytes) - Out : 0, (FPlatformTime::Seconds() - Start) * 1000.,
            Stats.RawBytes, FPlatformTime::ToSeconds64(Stats.EncodeCycles + Stats.DecodeCycles) * 1000000.,
            Stats.RelayParts, Stats.StreamParts, Link.UnroutedParts(), Link.Received().PeakBacklog, *Link.GetSession().ToString());
    }
};

struct FChainEvents {
    uint32 Order = 0;
    int32 Count = 0;
    int64 Last = 0;

    void Add(int32 Victim, int32 Parent, int64 At) {
        const int64 RowData[]{Victim, Parent, At};
        Order = FCrc::MemCrc32(RowData, sizeof(RowData), Order);
        ++Count;
        Last = At;
    }
};

struct FChainResult {
    int32 Parent = INDEX_NONE;
    int32 Stacks = 0;
    int64 Time = 0;

    void Publish(FServer &Server, FSubject Victim) const {
        Server.Publish({Victim, ChainParent}, Parent, EAudience::Public);
        Server.Publish({Victim, ChainStacks}, Stacks, EAudience::Public);
        Server.Publish({Victim, ChainTime}, Time, EAudience::Public);
    }
};

void ReportChain(const UMassAbilityLink &Link, bool bSent, TConstArrayView<FChainResult> Rows, const FChainEvents &Events) {
    uint32 Digest = 0;
    int32 Kills = 0;
    for (int32 I = 0; I < Rows.Num(); ++I) {
        const auto &Hit = Rows[I];
        if (Hit.Parent == INDEX_NONE) continue;
        const int64 Fields[]{I, Hit.Parent, Hit.Time, Hit.Stacks};
        Digest = FCrc::MemCrc32(Fields, sizeof(Fields), Digest);
        ++Kills;
    }
    UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy chain_sent=%d session=%s kills=%d digest=%u cues=%d order=%u"),
        bSent, *Link.GetSession().ToString(), Kills, Digest, Events.Count, Events.Order);
}

struct FPeer {
    TWeakObjectPtr<APlayerController> Player;
    TWeakObjectPtr<UMassAbilityLink> Link;
    FMythicEntityId Identity;
    FTraffic Traffic;
    FRegion Region;
    FChainEvents ChainEvents;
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

struct FBindings {
    FGrantHandle Skill;
    FGrantHandle Gear;
    FGrantHandle Talent;
    FGrantHandle Command;
    TArray<FModifierValue, TInlineAllocator<4>> Values;
    TArray<FModifierInput, TInlineAllocator<2>> Inputs;

    FMassAbilityRows Rows() { return {Values, Inputs}; }

    bool Initialize(FAbilityLoadout &Loadout, FMassAbilityWorkspace &Work) {
        Values.SetNum(Loadout.Program.NumValues());
        Inputs.SetNum(Loadout.Program.NumInputs());
        return Loadout.Initialize(Rows(), {}, Work);
    }
};

struct FCasts {
    TUniquePtr<FAbilityLoadout> Loadout;
    FMassAbilityWorkspace Work;
    FReactionBatch Batch;
    FGuid Skill, Gear, Ward, Talent;
    FName Command;
    int32 DeniedCosts = 0;
    int32 PaidSignals = 0;
    int32 Revocations = 0;

    int32 StaminaSlot = INDEX_NONE;
    int32 ShareSlot = INDEX_NONE;
    FName ShareName;

    bool Initialize(const FScenario &Setup, const UMythicItemizationDataRegistrySubsystem *Stats) {
        auto *Profile = NewObject<UMassAbilityProfile>();
        Profile->Parameters = {{GAS_SETBYCALLER_GENERIC, float(Setup.Limit)}, {GAS_SETBYCALLER_COST, float(Setup.Price(EVariant::Standard))}};
        Command = Setup.Effect().GetClass()->GetFName();
        Skill = FGuid::NewDeterministicGuid(Setup.Effect().GetClass()->GetPathName());
        Gear = FGuid::NewDeterministicGuid(GAS_SETBYCALLER_COST.GetTag().ToString());

        auto *Action = NewObject<UMassAbilityAction>();
        Action->Action.Costs.Add({GAS_SETBYCALLER_GENERIC, {GAS_SETBYCALLER_COST}});
        Action->Action.Tasks.Add({{}, {}, GAS_EVENT_SKILL_BEGIN, EMassAbilityResponse::Complete, {GAS_SETBYCALLER_COST}});
        auto *Grant = NewObject<UMassAbilitySet>();
        Grant->Actions.Add(Command, Action);

        auto *Equipment = NewObject<UMassAbilitySet>();
        Equipment->Modifiers = NewObject<UMassAbilityRuleSet>();
        auto &Rule = Equipment->Modifiers->Modifiers.AddDefaulted_GetRef();
        Rule.Parameter = GAS_SETBYCALLER_COST;
        Rule.Operation = EMassAbilityOperation::Override;
        Rule.Magnitude = Setup.Price(EVariant::Standard);
        auto *Listener = NewObject<UMassAbilityReaction>();
        Listener->Reaction.Listen = GAS_EVENT_SKILL_BEGIN;
        Listener->Reaction.Response = GAS_EVENT_SKILL_END;
        Listener->Reaction.Magnitude.Fixed = 1.f;
        Listener->Reaction.bScaleEvent = true;
        Equipment->Reactions.Add(GAS_EVENT_SKILL_END.GetTag().GetTagName(), Listener);

        TArray<FAbilitySetSource> Sources{{Skill, Grant}, {Gear, Equipment}};
        if (Setup.bContacts) {
            auto &Behind = Equipment->Outcomes.AddDefaulted_GetRef();
            Behind.Owner = EMassOutcomeSide::Launch;
            Behind.Action = FGameplayTagQuery::MakeQuery_MatchTag(GAS_HIT_SKILL);
            Behind.Tests.Add({GAS_MEASURE_IMPACT_FACING, EMassMeasureComparison::Below});
            Behind.Outcome = GAS_HIT_CRITICAL;

            auto *Bonus = NewObject<UMassAbilitySet>();
            auto &OnCritical = Bonus->Outcomes.AddDefaulted_GetRef();
            OnCritical.Outcome = GAS_HIT_TALENT;
            OnCritical.RequiresResults = FGameplayTagQuery::MakeQuery_MatchTag(GAS_HIT_CRITICAL);
            ShareSlot = Profile->Parameters.Add({GAS_SETBYCALLER_DAMAGE, 0.f});
            ShareName = GAS_SETBYCALLER_DAMAGE.GetTag().GetTagName();
            Bonus->Modifiers = NewObject<UMassAbilityRuleSet>();
            auto &Share = Bonus->Modifiers->Modifiers.AddDefaulted_GetRef();
            Share.Parameter = GAS_SETBYCALLER_DAMAGE;
            Share.RollName = ShareName;
            Share.Action = OnCritical.RequiresResults;
            auto &Gain = Bonus->Conversions.AddDefaulted_GetRef();
            Gain.Fraction.Value = Share.Parameter;
            Gain.Action = FGameplayTagQuery::MakeQuery_MatchTag(GAS_HIT_TALENT);
            Gain.From = GAS_SETBYCALLER_GENERIC;
            Gain.To = GAS_SETBYCALLER_DAMAGE;
            Gain.Mode = EMassConversion::GainExtra;
            if (Setup.bFollowUps) {
                const auto *Capacity = Stats ? Stats->FindStat(UMythicAttributeSet_Utility::GetMaxStaminaAttribute()) : nullptr;
                const auto *Stat = Capacity ? Stats->FindStat(Capacity->PairedStat.GetPrimaryAssetId()) : nullptr;
                if (!Stat) return false;
                StaminaSlot = Profile->Parameters.Add({Stat->StatTag, float(Setup.Stamina)});
                auto *SkillAsset = NewObject<UMassAbilityAction>();
                auto &SkillSpec = SkillAsset->Action;
                SkillSpec.Command = GAS_HIT_TALENT;
                SkillSpec.Costs.Add({Stat->StatTag, {{}, float(Setup.FollowCost)}});
                SkillSpec.Tasks.Add({{}, {}, GAS_EVENT_DMG_PRE, EMassAbilityResponse::Complete, {{}, Setup.FollowPower}, Setup.bFollowPercent});
                Grant->Actions.Add(SkillSpec.Command.GetTagName(), SkillAsset);
                auto *Trigger = NewObject<UMassAbilityReaction>();
                auto &Response = Trigger->Reaction;
                Response.Listen = GAS_EVENT_DMG_DELIVERED;
                Response.Action = Gain.Action;
                Response.Ranges.Add({EMassReactionSubject::Owner, Share.Parameter,
                    FMath::Min(Setup.Share(true), Setup.Share(false)), FMath::Max(Setup.Share(true), Setup.Share(false))});
                Response.Target = EMassReactionSubject::Other;
                Response.Response = SkillSpec.Command;
                Response.bStartAction = true;
                if (Setup.bFollowExtra) {
                    Response.AmountSource = EMassReactionAmountSource::Converted;
                    Response.AmountKey = Gain.To;
                } else if (Setup.FollowMeasure.IsValid()) {
                    Response.AmountSource = EMassReactionAmountSource::Measurement;
                    Response.AmountKey = Setup.FollowMeasure;
                    Response.Tests.Add({Setup.FollowMeasure, EMassMeasureComparison::Above});
                }
                Bonus->Reactions.Add(Response.Listen.GetTagName(), Trigger);
            }
            Talent = FGuid::NewDeterministicGuid(GAS_HIT_TALENT.GetTag().ToString());
            Sources.Add({Talent, Bonus});

            auto *Protection = NewObject<UMassAbilitySet>();
            auto &Prevent = Protection->Outcomes.AddDefaulted_GetRef();
            Prevent.Owner = EMassOutcomeSide::Target;
            Prevent.Outcome = GAS_HIT_CRITICAL;
            Prevent.Decision = EMassOutcomeDecision::Prevent;
            Ward = FGuid::NewDeterministicGuid(GAS_HIT_CRITICAL.GetTag().ToString());
            Sources.Add({Ward, Protection});
        }
        FText Error;
        Loadout = FAbilityLoadout::Compile(*Profile, Sources, Error);
        if (!Loadout) UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy sets %s"), *Error.ToString());
        return Loadout.IsValid();
    }

    bool Equip(FSubject Subject, FBindings &State, const FScenario *Worn = nullptr) {
        if (!State.Initialize(*Loadout, Work)) return false;
        const auto Rows = State.Rows();
        State.Skill = Loadout->Give(Subject, Skill, Rows, Work);
        State.Command = Loadout->Action(State.Skill, Command);
        if (Worn) {
            State.Gear = Loadout->Give(Subject, Gear, Rows, Work);
            if (!State.Gear.IsValid()) return false;
            if (Talent.IsValid()) {
                const TMap<FName, float> Rolls{{ShareName, Worn->Share(Subject == Caster)}};
                State.Talent = Loadout->Give(Subject, Talent, Rows, Work, {}, nullptr, &Rolls);
                if (!State.Talent.IsValid()) return false;
            }
        }
        return State.Command.IsValid();
    }

    bool RemoveTalent(FSubject Subject, FBindings &State) {
        if (!Loadout->Revoke(State.Talent, Subject, State.Rows(), Work)) return false;
        State.Talent = {};
        ++Revocations;
        return true;
    }

    bool Withdraw(FSubject Subject, FBindings &State) {
        if (State.Talent.IsValid() && !RemoveTalent(Subject, State)) return false;
        for (auto Handle : {State.Gear, State.Skill}) {
            if (!Loadout->Revoke(Handle, Subject, State.Rows(), Work)) return false;
            ++Revocations;
        }
        return !Loadout->Actions.IsBound(State.Command);
    }

    bool Pay(const FActionRequest &Request, FBindings &State, int32 &Points, int32 Cost, bool bForecast) {
        // Resolve a per-use roll on scratch rows. Denials and prediction replay leave the equipped copy unchanged.
        FBindings Pending = State;
        const auto Rows = Pending.Rows();
        if (!Loadout->Program.SetBase(Rows, GAS_SETBYCALLER_GENERIC, float(Points), Work)
            || !Loadout->Program.SetMagnitude(Rows, Gear, 0, float(Cost), Work)) return false;

        auto &Actions = Loadout->Actions;
        if (bForecast) {
            const auto Result = Actions.Forecast(Request, Rows, {});
            if (Result == EActionResult::Cost) ++DeniedCosts;
            if (Result != EActionResult::Accepted) return false;
        } else {
            FActionHandle Cast;
            if (Actions.Request(Request, Rows, {}, Cast) != EActionResult::Accepted) return false;
            FActionEvent Event;
            bool bCompleted = false;
            const int32 Before = PaidSignals;
            while (Actions.Poll(Actions.GetTime(), Event)) {
                if (Event.Handle != Cast || Event.Source != Request.Source || Event.Target != Request.Target) return false;
                bCompleted = Event.Stage == EActionStage::Completed;
                if (Event.Stage != EActionStage::Signal) continue;
                const FReactionEvent Fact{Event.Source, Event.Target, Event.Tag, Request.Input, Event.Time, Event.Magnitude};
                const auto Response = [&](const FReactionResponse &Result) {
                    ++PaidSignals;
                    return Result.Target == Request.Source && Result.Tag == GAS_EVENT_SKILL_END && Result.Magnitude == Cost;
                };
                if (!Batch.Reset() || Loadout->Reactions.Dispatch(Batch, Fact, {}, Rows, {},
                    [](auto, auto) { return 0.f; }, Response) != EDelivery::Applied) return false;
            }
            if (!bCompleted || PaidSignals != Before + 1) return false;
            State = Pending;
        }
        Points = int32(Pending.Values[0].Current);
        return true;
    }
};

struct FCastSource {
    FMythicEntityId Id;
    FSubject Subject;
    int32 Points = 0;
    int32 Casts = 0;
    FBindings Sets;
    uint64 Attempts = 0;
    uint64 FollowRequests = 0;
};

struct FRecord {
    FMassEntityHandle Entity;
    FMythicEntityId Id;
    FMythicEntityId Credit;
    int32 Stacks = 0;
    float Bonus = 0;
    uint64 Context = 0;
    bool bUnavailable = false;
    bool bDeathQueued = false;
};

struct FBonusTotal {
    int64 Player = 0;
    int64 Npc = 0;
    uint32 Digest = 0;

    void Add(int32 Index, int64 PlayerAmount, int64 NpcAmount) {
        Player += PlayerAmount;
        Npc += NpcAmount;
        const int64 Fields[]{Index, PlayerAmount, NpcAmount};
        Digest = FCrc::MemCrc32(Fields, sizeof(Fields), Digest);
    }

    void Report(const UMassAbilityLink &Link, bool bSent) const {
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy contact_sent=%d session=%s player=%lld npc=%lld digest=%u"),
            bSent, *Link.GetSession().ToString(), Player, Npc, Digest);
    }
};

struct FImpactTotal {
    uint32 Digest = 0;
    double Health = 0.;
    double Shield = 0.;
    int32 Rows = 0;

    void Add(int32 Index, float Life, float Guard) {
        const uint32 Fields[]{uint32(Index), FPlatformMath::AsUInt(Life), FPlatformMath::AsUInt(Guard)};
        Digest = FCrc::MemCrc32(Fields, sizeof(Fields), Digest);
        Health += Life;
        Shield += Guard;
        ++Rows;
    }

    void Report(const UMassAbilityLink &Link, bool bSent) const {
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy impact_sent=%d session=%s rows=%d health=%.6f shield=%.6f digest=%u"),
            bSent, *Link.GetSession().ToString(), Rows, Health, Shield, Digest);
    }
};

struct FNativePayments {
    using FLife = UMythicAttributeSet_Life;
    using FDefense = UMythicAttributeSet_Defense;

    TStrongObjectPtr<UClass> Fixed;
    TArray<TWeakObjectPtr<UMythicAbilitySystemComponent>> Accounts;

    bool Initialize(UWorld &World, const FScenario &Setup, const UMythicCombatSettings &Settings) {
        Fixed.Reset(Settings.FallDamageEffect.LoadSynchronous());
        if (!Fixed.IsValid() || !Fixed->GetDefaultObject<UGameplayEffect>()->Executions.ContainsByPredicate([](const auto &Rule) {
            return Rule.CalculationClass.Get() == UMythicFixedDamage::StaticClass();
        })) return false;
        FActorSpawnParameters Params;
        // Once GAS is ready for replication, adding attributes registers them even if replication is later disabled.
        Params.CustomPreSpawnInitialization = [](AActor *Spawned) {
            CastChecked<AMythicAbilityNetworkReference>(Spawned)->ASC->SetIsReplicated(false);
        };
        Accounts.Reserve(Setup.Count + 1);
        for (int32 I = 0; I <= Setup.Count; ++I) {
            auto *Owner = World.SpawnActor<AMythicAbilityNetworkReference>(Params);
            if (!Owner || Owner->GetIsReplicated()) return false;
            Owner->Index = I;
            auto *ASC = Owner->ASC.Get();
            if (ASC->GetIsReplicated() || ASC->IsReadyForReplication()) return false;
            ASC->bSuppressGameplayCues = true;
            ASC->AddAttributeSetSubobject(NewObject<FLife>(Owner));
            ASC->AddAttributeSetSubobject(NewObject<FDefense>(Owner));
            // Binding the real identity here would overwrite that NPC's combat state in the live registry.
            auto *Life = NewObject<UMythicLifeComponent>(Owner);
            Life->SetIsReplicated(false);
            Owner->AddInstanceComponent(Life);
            Life->RegisterComponent();
            Life->InitializeWithAbilitySystem(ASC);
            if (!Life->IsInitialized()) return false;
            ASC->SetNumericAttributeBase(FLife::GetMaxHealthAttribute(), Setup.StartingHealth);
            ASC->SetNumericAttributeBase(FLife::GetHealthAttribute(), Setup.StartingHealth);
            ASC->SetNumericAttributeBase(FDefense::GetMaxShieldAttribute(), Setup.StartingShield);
            ASC->SetNumericAttributeBase(FDefense::GetShieldAttribute(), Setup.StartingShield);
            ASC->SetNumericAttributeBase(FDefense::GetArmorAttribute(), 0.f);
            ASC->SetNumericAttributeBase(FDefense::GetIncomingDamageMultiplierAttribute(), 1.f);
            if (ASC->GetIsReplicated() || ASC->GetNumericAttribute(FLife::GetHealthAttribute()) != Setup.StartingHealth
                || ASC->GetNumericAttribute(FDefense::GetShieldAttribute()) != Setup.StartingShield) return false;
            Accounts.Add(ASC);
        }
        return true;
    }

    bool Pay(MythicPaymentStudy::FBalance &Balance, const FCastSource &Source, int32 Index, float Amount) const {
        auto *Sender = Source.Subject == Caster ? Accounts.Last().Get() : Accounts[0].Get();
        auto *Target = Accounts[Index].Get();
        if (!Sender || !Target || Sender == Target || (Source.Subject != Caster && Source.Subject != Row(0))) return false;
        auto Context = Sender->MakeEffectContext();
        auto *Hit = FMythicGameplayEffectContext::ExtractEffectContext(Context);
        if (!Hit) return false;
        Hit->DamageOrigin = GAS_HIT_SKILL;
        FGameplayEffectSpec Spec(Fixed->GetDefaultObject<UGameplayEffect>(), Context, 1.f);
        Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Amount);
        if (!Sender->ApplyGameplayEffectSpecToTarget(Spec, Target).WasSuccessfullyApplied() || !Hit->ResolvedDamage.bAccepted) return false;
        const float Life = Target->GetNumericAttribute(FLife::GetHealthAttribute());
        const float Guard = Target->GetNumericAttribute(FDefense::GetShieldAttribute());
        if (!FMath::IsNearlyEqual(Hit->ResolvedDamage.HealthLost, Balance.GetHealth() - Life, UE_KINDA_SMALL_NUMBER)
            || !FMath::IsNearlyEqual(Hit->ResolvedDamage.ShieldAbsorbed, Balance.GetShield() - Guard, UE_KINDA_SMALL_NUMBER)) return false;
        Balance.Values[MythicPaymentStudy::FBalance::Shield] = {Guard, Guard};
        Balance.Values[MythicPaymentStudy::FBalance::Health] = {Life, Life};
        return true;
    }
};

// The network trial owns isolated balances. Live combat and the death ledger remain authoritative for the actual NPC.
struct FImpactBatch {
    using FBalance = MythicPaymentStudy::FBalance;
    MythicPaymentStudy::FImpactExecution Execution;
    TUniquePtr<FNativePayments> Gas;
    TArray<FBalance> Balances;
    TArray<FBalance> Compared;
    FString Directions;
    uint64 Incident = 0;
    const FMythicDamageOriginRules *Origin = nullptr;
    float Critical = 0.f;
    float Minimum = 0.f;

    bool Initialize(UWorld &World, const FScenario &Setup, const UMythicItemizationDataRegistrySubsystem &Stats, FText &Error) {
        const auto &Settings = *GetDefault<UMythicCombatSettings>();
        Origin = Settings.DamageOrigins.Find(GAS_HIT_SKILL);
        Critical = Execution.Multiplier(Settings);
        Minimum = Settings.MinChipDamage;
        if (!Origin || !FMath::IsFinite(Critical) || Critical <= 0.f) return false;
        if (Origin->bChip && FMath::Min(1.f, Critical) * Setup.BaseDamage < Minimum) {
            Error = FText::FromString(TEXT("Choose base damage above the chip floor for the independent comparison."));
            return false;
        }
        FBalance Start;
        Start.Values[FBalance::Shield] = {Setup.StartingShield, Setup.StartingShield};
        Start.Values[FBalance::Health] = {Setup.StartingHealth, Setup.StartingHealth};
        Balances.Init(Start, Setup.Count);
        Directions = FString::ChrN(Setup.Count, TEXT('-'));
        if (Setup.Payments != EPayments::Gas && !Execution.Compile(Stats, Error)) return false;
        if (Setup.Payments == EPayments::Mass) return true;
        if (Setup.Payments == EPayments::Verify) Compared = Balances;
        Gas = MakeUnique<FNativePayments>();
        return Gas->Initialize(World, Setup, Settings);
    }

    bool Apply(int32 Index, const FCastSource &Source, float Damage, FMythicImpactRules &Contact,
            double &Absorbed, double &Injury) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_Payment);
        auto &Balance = Balances[Index];
        const float Life = Balance.GetHealth();
        const float Guard = Balance.GetShield();
        const FMythicTargetDamageRules Rules{*Origin};
        const auto Payment = Rules.Settle(Rules.Scale(Damage, 1.f, 1.f), 0.f, Minimum, Guard);
        if (!FMath::IsFinite(Damage) || Payment.Total <= 0.f || Life <= 0.f) return false;
        ++Incident;
        const bool bCompare = !Compared.IsEmpty();
        auto &Result = bCompare ? Compared[Index] : Balance;
        const auto PayGas = [&] {
            TRACE_CPUPROFILER_EVENT_SCOPE_CONDITIONAL(MassAbility_CheckGas, bCompare);
            return Gas->Pay(Balance, Source, Index, Damage);
        };
        const auto PayMass = [&] {
            TRACE_CPUPROFILER_EVENT_SCOPE_CONDITIONAL(MassAbility_CheckMass, bCompare);
            return Execution.Pay(Result, Source.Subject, Row(Index), Incident, Origin->bShield, Payment.Total);
        };
        if (bCompare) {
            // Alternate first use of the same hit data to share any cache advantage.
            const bool bPaid = Incident % 2 ? PayGas() && PayMass() : PayMass() && PayGas();
            if (!bPaid || Result.GetHealth() != Balance.GetHealth() || Result.GetShield() != Balance.GetShield()) return false;
        } else if (!(Gas ? PayGas() : PayMass())) return false;
        if (!FMath::IsNearlyEqual(Balance.GetShield(), Guard - Payment.Shield, UE_KINDA_SMALL_NUMBER)
                || !FMath::IsNearlyEqual(Balance.GetHealth(), FMath::Max(0.f, Life - Payment.Health()), UE_KINDA_SMALL_NUMBER)) return false;
        Contact.RecordPayment(Life, Balance.GetHealth(), Payment.Shield);
        Absorbed += double(Guard) - Balance.GetShield();
        Injury += double(Life) - Balance.GetHealth();
        return true;
    }
};

struct FFollowUps {
    FReactionBatch Batch;
    TArray<FReactionResult> Results;
    uint64 Sequence = 0;
    int32 Nearby = 0;
    int32 Distant = 0;
    int32 Denied = 0;
    int32 Stopped = 0;

    bool Begin() {
        Nearby = Distant = Denied = Stopped = 0;
        return Batch.Reset();
    }

    bool OnHit(const FScenario &Setup, FAbilityLoadout &Kit, FCastSource &Source, int32 Index, bool bLocal,
            FMythicImpactRules &Rules, const TMap<FGameplayTag, float> &Parts, float Damage,
            FImpactBatch &Impacts, double &Absorbed, double &Injury) {
        const FSubject Target = Row(Index);
        const auto Rows = Source.Sets.Rows();
        auto &Actions = Kit.Actions;
        const auto Admit = [&](const FReactionResponse &Response, FMassAbilityContext &Current) {
            if (Response.Grant.Owner != Source.Subject || Response.Target != Target) return uint64(0);
            Current.World = Rules.Settled.World;
            return ++Source.FollowRequests;
        };
        const FReactionCommands Commands{Actions, Rows, Admit};
        const auto Send = [&](float Amount, FReactionCause Parent, const TMap<FGameplayTag, float> *Components = nullptr) {
            const FReactionEvent Event{Source.Subject, Target, GAS_EVENT_DMG_DELIVERED, ++Sequence,
                Actions.GetTime(), Amount, Parent};
            return Kit.Reactions.Dispatch(Batch, Event, Rules.Settled, Rows, {},
                [](auto, auto) { return 0.f; }, [](auto) { return false; }, &Results, &Commands,
                {&Rules.Measurements, Components});
        };
        const auto Delivered = Send(Damage, {}, &Parts);
        if (Delivered == EDelivery::Ineligible) {
            if (Results.IsEmpty()) return true;
            if (Results.Num() != 1) return false;
            if (!Results[0].Request.IsSet()) {
                return Results[0].Reason == EReactionReason::Action
                    || (Results[0].Reason == EReactionReason::Measurement && Setup.FollowMeasure.IsValid()
                        && Rules.Measurements.FindChecked(Setup.FollowMeasure) == 0.f);
            }
            ++Denied;
            return Results[0].Request.GetValue() == EActionResult::Cost;
        }
        if (Delivered != EDelivery::Applied || Results.Num() != 1) return false;

        bool bComplete = false;
        int32 Signals = 0;
        FActionEvent Event;
        while (Actions.Poll(Actions.GetTime(), Event)) {
            const auto Cause = Batch.Follow(Event);
            if (Event.Source != Source.Subject || Event.Target != Target || Event.Handle.Input != Source.FollowRequests) return false;
            bComplete = Event.Stage == EActionStage::Completed;
            if (Event.Stage != EActionStage::Signal) continue;
            float Basis = Damage;
            if (Setup.bFollowExtra) Basis = Setup.BaseDamage * Impacts.Critical * Setup.Share(Source.Subject == Caster);
            else if (Setup.FollowMeasure.IsValid()) Basis = Rules.Measurements.FindChecked(Setup.FollowMeasure);
            const float Expected = Setup.bFollowPercent ? Basis * Setup.FollowPower : Setup.FollowPower;
            if (Event.Tag != GAS_EVENT_DMG_PRE || Event.Magnitude != Expected || (Impacts.Origin->bChip && Expected < Impacts.Minimum)
                || !Impacts.Apply(Index, Source, Event.Magnitude, Rules, Absorbed, Injury)) return false;
            ++Signals;
            ++(bLocal ? Nearby : Distant);
            if (Send(Event.Magnitude, Cause) != EDelivery::Ineligible || Results.Num() != 1
                || Results[0].Reason != EReactionReason::Cycle) return false;
            ++Stopped;
        }
        return bComplete && Signals == 1;
    }
};

struct FContactStudy {
    struct FRow {
        FTransform Body;
        FGrantHandle Ward;
        int32 Player = 0;
        int32 Npc = 0;
    };

    struct FContact {
        int32 Index = INDEX_NONE;
        int32 TagEnd = 0;
        int32 MeasureEnd = 0;
        int32 AmountEnd = 0;
        float Damage = 0.f;
        bool bRear = false;
        bool bCritical = false;
        bool bBonus = false;
    };

    struct FRange {
        FMythicImpactRules Rules;
        FConversionResult Converted;
        TMap<FGameplayTag, float> Starting;
        TArray<FContact> Hits;
        TArray<FGameplayTag> Tags;
        TArray<TPair<FGameplayTag, float>> Numbers;
        bool bReady = false;

        void Begin(int32 Count) {
            bReady = false;
            Hits.Reset(Count);
            Tags.Reset();
            Numbers.Reset();
        }

        void StoreEvent(FContact &Hit) {
            Tags.Append(Rules.Settled.Action.GetGameplayTagArray());
            Hit.TagEnd = Tags.Num();
            for (const auto &Pair : Rules.Measurements) Numbers.Add(Pair);
            Hit.MeasureEnd = Numbers.Num();
            for (const auto &Pair : Converted.Amounts()) Numbers.Add(Pair);
            Hit.AmountEnd = Numbers.Num();
        }

        void ReadEvent(int32 Offset, FMythicImpactRules &Out, TMap<FGameplayTag, float> &Parts) const {
            const auto &Hit = Hits[Offset];
            Out.Settled.Action.Reset();
            Out.Measurements.Reset();
            for (int32 I = Offset ? Hits[Offset - 1].TagEnd : 0; I < Hit.TagEnd; ++I) {
                Out.Settled.Action.AddTagFast(Tags[I]);
            }
            int32 Index = Offset ? Hits[Offset - 1].AmountEnd : 0;
            for (; Index < Hit.MeasureEnd; ++Index) Out.Measurements.Add(Numbers[Index].Key, Numbers[Index].Value);
            Parts.Reset();
            for (; Index < Hit.AmountEnd; ++Index) Parts.Add(Numbers[Index].Key, Numbers[Index].Value);
        }

        SIZE_T BufferBytes() const {
            return Hits.GetAllocatedSize() + Tags.GetAllocatedSize() + Numbers.GetAllocatedSize();
        }
    };

    TArray<FRange> Ranges;
    TArray<FRow> Rows;
    TUniquePtr<FImpactBatch> Impacts;
    TUniquePtr<FFollowUps> FollowUps;
    TWeakObjectPtr<APlayerController> Driver;
    FMythicImpactRules QueuedRules;
    FRange Reference;
    FEventCapture Launch;
    TMap<FGameplayTag, float> QueuedAmounts;
    int32 Nearby = 0;
    int32 Distant = 0;
    bool bProtected = false;

    bool Protect(FCasts &Casts, FCastSource &Npc, TConstArrayView<FRecord> Records, bool bEquip) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_Ward);
        if (bProtected == bEquip) return false;
        FBindings Defender;
        if (!Defender.Initialize(*Casts.Loadout, Casts.Work)) return false;
        for (int32 I = 0; I < Rows.Num(); ++I) {
            const auto Subject = Row(I);
            auto &Handle = Rows[I].Ward;
            if (bEquip ? Records[I].bUnavailable : !Handle.IsValid()) continue;
            // The ward has no modifiers. Only the NPC caster already has a personal cost and payment history.
            auto Values = Subject == Npc.Subject ? Npc.Sets.Rows() : Defender.Rows();
            if (bEquip) {
                Handle = Casts.Loadout->Give(Subject, Casts.Ward, Values, Casts.Work);
                if (!Handle.IsValid()) return false;
            } else if (!Casts.Loadout->Revoke(Handle, Subject, Values, Casts.Work)) return false;
        }
        bProtected = bEquip;
        return true;
    }

    int64 Cue(bool bFar) const {
        const int32 Bonuses = bFar ? Distant : Nearby;
        if (!FollowUps) return Bonuses;
        const int32 Skills = bFar ? FollowUps->Distant : FollowUps->Nearby;
        return (int64(Skills) << 32) | Bonuses;
    }

    bool Strike(const FScenario &Setup, FCasts &Casts, FCastSource &Source, const FVector &From,
                TConstArrayView<FRecord> Records) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_Strike);
        if (!Casts.Loadout->Capture(Source.Subject, {}, Source.Sets.Values, Launch)) return false;
        const bool bPlayer = Source.Subject == Caster;
        const bool bTalent = Source.Sets.Talent.IsValid();
        const auto Local = Setup.Region(false);
        const float SoftCap = GetDefault<UMythicCombatSettings>()->ProbabilitySoftCap;
        const float Chance = 0.f;
        FMassAbilityContext Context;
        Context.Action.AddTag(GAS_HIT_SKILL);
        int32 Tested = 0;
        int32 Rear = 0;
        double Absorbed = 0.;
        double Injury = 0.;
        Nearby = Distant = 0;
        const uint64 PaidBefore = Impacts ? Impacts->Incident : 0;
        if (FollowUps && !FollowUps->Begin()) return false;
        const auto Eligible = [&](int32 I) { return !Records[I].bUnavailable && Row(I) != Source.Subject; };
        const auto Resolve = [&](int32 I, FRange &Range, FContact &Contact) {
            const auto &Hit = Rows[I];
            auto &Rules = Range.Rules;
            auto &Converted = Range.Converted;
            const FVector Travel = Hit.Body.GetLocation() - From;
            const bool bBehind = !Travel.GetSafeNormal().IsZero()
                && FVector::DotProduct(Travel, Hit.Body.TransformVectorNoScale(FVector::ForwardVector)) > 0.;
            const auto Pair = FGuid::Combine(Source.Id.GetAuthorityGuid(), Records[I].Id.GetAuthorityGuid());
            const MythicCombat::FHitRollKey Key{Pair, uint32(Source.Attempts)};
            FMythicHitIntent Intent;
            if (!Rules.Resolve(*Casts.Loadout, {Source.Subject, Row(I), Context, From, Hit.Body, nullptr, &Launch, FollowUps ? &From : nullptr},
                    {Key, {}, MakeArrayView(&Chance, 1), SoftCap}, MakeArrayView(&Intent, 1))
                || Intent.bEnabled != (bBehind && !bProtected) || Intent.bOverridden != (bBehind || bProtected)) return false;

            const float Base = Impacts ? Setup.BaseDamage * (Intent.bEnabled ? Impacts->Critical : 1.f) : 1.f;
            Range.Starting.Add(GAS_SETBYCALLER_GENERIC, Base);
            if (!Casts.Loadout->Convert({Source.Subject, Row(I), Rules.Settled, Rules.Measurements, Range.Starting,
                    Source.Sets.Rows(), {}, &Launch}, Converted)) return false;
            const auto &Result = Converted.Amounts();
            const float Gain = Result.FindRef(GAS_SETBYCALLER_DAMAGE);
            const bool bBonus = Intent.bEnabled && bTalent;
            if (Rules.Settled.Action.HasTagExact(GAS_HIT_TALENT) != bBonus
                || Result.FindRef(GAS_SETBYCALLER_GENERIC) != Base || Gain != (bBonus ? Base * Setup.Share(bPlayer) : 0.f)
                || Source.Sets.Values[Casts.ShareSlot].Current != 0.f) return false;
            Contact.Index = I;
            Contact.bRear = bBehind;
            Contact.bCritical = Intent.bEnabled;
            Contact.bBonus = bBonus;
            Contact.Damage = Base + Gain;
            return true;
        };
        const auto Deliver = [&](const FContact &Contact, FMythicImpactRules &Rules,
                const TMap<FGameplayTag, float> &Parts) {
            const int32 I = Contact.Index;
            ++Tested;
            if (Contact.bRear) ++Rear;
            if (Impacts) {
                const float Damage = Contact.Damage;
                Impacts->Directions[I] = Contact.bRear ? TEXT('R') : TEXT('F');
                if (!Impacts->Apply(I, Source, Damage, Rules, Absorbed, Injury)) return false;
                if (FollowUps && !FollowUps->OnHit(Setup, *Casts.Loadout, Source, I, Local.Contains(I),
                        Rules, Parts, Damage, *Impacts, Absorbed, Injury)) return false;
            }
            if (Contact.bBonus) {
                ++(bPlayer ? Rows[I].Player : Rows[I].Npc);
                ++(Local.Contains(I) ? Nearby : Distant);
            }
            return true;
        };

        int32 Checked = 0;
        SIZE_T Bytes = 0;
        if (Ranges.Num() == 1) {
            for (int32 I = 0; I < Rows.Num(); ++I) {
                if (!Eligible(I)) continue;
                FContact Hit;
                if (!Resolve(I, Ranges[0], Hit) || !Deliver(Hit, Ranges[0].Rules, Ranges[0].Converted.Amounts())) return false;
            }
        } else {
            // Only these independent rolls share one snapshot. Triggered skills spend from the same balance in target order.
            {
                TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_ResolveContacts);
                ParallelFor(TEXT("MythicContactRanges"), Ranges.Num(), 1, [&](int32 Part) {
                    auto &Range = Ranges[Part];
                    const int32 Start = int32(int64(Part) * Rows.Num() / Ranges.Num());
                    const int32 End = int32(int64(Part + 1) * Rows.Num() / Ranges.Num());
                    Range.Begin(End - Start);
                    for (int32 I = Start; I < End; ++I) {
                        if (!Eligible(I)) continue;
                        auto &Hit = Range.Hits.AddDefaulted_GetRef();
                        if (!Resolve(I, Range, Hit)) return;
                        if (FollowUps) Range.StoreEvent(Hit);
                    }
                    Range.bReady = true;
                });
            }
            for (const auto &Range : Ranges) if (!Range.bReady) return false;
            TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_DeliverContacts);
            for (const auto &Range : Ranges) {
                Bytes += Range.BufferBytes();
                for (int32 Offset = 0; Offset < Range.Hits.Num(); ++Offset) {
                    const auto &Hit = Range.Hits[Offset];
                    if (FollowUps) Range.ReadEvent(Offset, QueuedRules, QueuedAmounts);
                    if (Setup.bVerifyContacts) {
                        FContact Test;
                        if (!Resolve(Hit.Index, Reference, Test) || Hit.Damage != Test.Damage || Hit.bBonus != Test.bBonus
                            || Hit.bCritical != Test.bCritical || Hit.bRear != Test.bRear) return false;
                        if (FollowUps && (QueuedRules.Settled.Action != Reference.Rules.Settled.Action
                            || !QueuedRules.Measurements.OrderIndependentCompareEqual(Reference.Rules.Measurements)
                            || !QueuedAmounts.OrderIndependentCompareEqual(Reference.Converted.Amounts()))) return false;
                        ++Checked;
                    }
                    if (!Deliver(Hit, QueuedRules, QueuedAmounts)) return false;
                }
            }
        }
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy contact_parts=%d checked_hits=%d buffer_bytes=%llu"),
            Ranges.Num(), Checked, uint64(Bytes));
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy contacts=%d player=%d protected=%d talent=%d rear=%d nearby=%d distant=%d"),
            Tested, bPlayer, bProtected, bTalent, Rear, Nearby, Distant);
        if (Impacts) {
            const auto Paid = Impacts->Incident - PaidBefore;
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy impact_payments=%llu gas_accounts=%d checked_payments=%llu"),
                Paid, Impacts->Gas ? Impacts->Gas->Accounts.Num() : 0, Impacts->Compared.IsEmpty() ? 0ull : Paid);
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy directions=%s"), *Impacts->Directions);
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy impacts=%d absorbed=%.9f injury=%.9f multiplier=%.9f"),
                Tested, Absorbed, Injury, Impacts->Critical);
            if (FollowUps) {
                if (FollowUps->Stopped != FollowUps->Nearby + FollowUps->Distant) return false;
                UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy follow_player=%d local=%d far=%d denied=%d stopped=%d stamina=%.9f"),
                    bPlayer, FollowUps->Nearby, FollowUps->Distant, FollowUps->Denied, FollowUps->Stopped,
                    Source.Sets.Values[Casts.StaminaSlot].Current);
            }
        }
        return true;
    }

    void Report(const FPeer &Peer) const {
        FBonusTotal Total;
        for (int32 I = Peer.Region.First; I < Peer.Region.End; ++I) Total.Add(I, Rows[I].Player, Rows[I].Npc);
        Total.Report(*Peer.Link, true);
        if (Impacts) {
            FImpactTotal Lives;
            for (int32 I = Peer.Region.First; I < Peer.Region.End; ++I) {
                const auto &Balance = Impacts->Balances[I];
                Lives.Add(I, Balance.GetHealth(), Balance.GetShield());
            }
            Lives.Report(*Peer.Link, true);
        }
    }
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

struct FReferenceGroups {
    TWeakObjectPtr<UReplicationSystem> System;
    UE::Net::FNetObjectGroupHandle Groups[2];

    bool Start(UWorld &World) {
        auto *Replication = UE::Net::FReplicationSystemUtil::GetReplicationSystem(&World);
        if (!Replication || !Replication->IsServer()) return false;
        System = Replication;
        for (int32 I = 0; I < int32(UE_ARRAY_COUNT(Groups)); ++I) {
            Groups[I] = Replication->CreateGroup(FName(*FString::Printf(TEXT("AbilityTestCell_%d"), I)));
            if (!Groups[I].IsValid() || !Replication->AddExclusionFilterGroup(Groups[I])) return false;
        }
        return true;
    }

    bool Add(AActor &Owner, int32 Index) const {
        auto *Bridge = UE::Net::FReplicationSystemUtil::GetEngineReplicationBridge(Owner.GetWorld());
        if (!Bridge) return false;
        const auto Handle = Bridge->GetReplicatedRefHandle(&Owner);
        if (!Handle.IsValid()) return false;
        System->AddToGroup(Groups[Index], Handle);
        return true;
    }

    bool Allow(const FPeer &Peer) const {
        if (!System.IsValid() || Peer.Player->IsLocalController()) return true;
        const auto *Connection = Peer.Player->GetNetConnection();
        if (!Connection || !Connection->GetConnectionHandle().IsValid()) return false;
        const uint32 Id = Connection->GetConnectionHandle().GetParentConnectionId();
        // A returning connection can reuse a slot. Allow just its current cell before replication resumes.
        for (int32 I = 0; I < int32(UE_ARRAY_COUNT(Groups)); ++I) {
            System->SetGroupFilterStatus(Groups[I], Id,
                I == Peer.Region.Index() ? UE::Net::ENetFilterStatus::Allow : UE::Net::ENetFilterStatus::Disallow);
        }
        return true;
    }

    void Release() {
        if (!System.IsValid()) return;
        for (auto Handle : Groups) if (System->IsValidGroup(Handle)) System->DestroyGroup(Handle);
        System.Reset();
    }
};

struct FNativeHosts {
    FReferenceGroups Views;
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
        if (bFull && Setup.bSplit && !Views.Start(*Living.GetWorld())) return false;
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
                if (bFull) {
                    Owner->SetReplicates(true);
                    if (Setup.bSplit && !Views.Add(*Owner, Setup.Region(false).Contains(I) ? 0 : 1)) return false;
                }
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
                if (!Living.RequestHusk(Record.Entity, Record.Id, Until)) return false;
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
            if (Record.bUnavailable) continue;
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
            if (Records[I].bUnavailable) continue;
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
            if (Record.bUnavailable || Registry.IsPermaDead(Record.Id)) continue;
            if (!Targets[I].Resolve(Record)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy lost resident host at row=%d"), I);
                return;
            }
            ++Living;
        }
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy retained=%d terminal=%d"), Living, Records.Num() - Living);
    }

    void Release() {
        Views.Release();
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
    TMap<FMythicEntityId, FRegion> Membership;
    TArray<FVector, TInlineAllocator<2>> Centers;
    TMap<FMythicEntityId, int32> ById;
    TWeakObjectPtr<UMythicCausalFabric> Fabric;
    TWeakObjectPtr<UMythicPersistentNPCRegistry> Registry;
    TArray<FMythicWorldEvent> Events;
    TArray<int32> DeathRows;
    uint32 LastEvent = 0;
    FCastSource Player, Npc;
    int32 Denied = 0;
    int32 Ended = 0;
    int32 Excluded = 0;
    int32 Deaths = 0;
    bool bSourceRemoved = false;
    int32 RemovedStacks = 0;
    int32 ActiveStacks = 0;
    int32 SentStacks = INDEX_NONE;
    int64 Stage = 0;
    int64 BubbleSamples = 0;
    int64 Visited = 0;
    int64 Retained = 0;
    int64 LastCast = 0;
    TSharedPtr<FMassAbilityAuthority> Authority;
    FCasts Casts;
    FContactStudy Contacts;
    MythicEffectStudy::FSustainedTrial Effects;
    FNativeHosts Native;
    MythicGrantStudy::FIslandChain Chain;
    TArray<FChainResult> ChainResults;
    bool bChainFinished = false;
    TOptional<FResidentMemory> BeforeCast;
    TWeakObjectPtr<UWorld> World;
    double NextSearch = 0.;

    int64 Now() const { return FTimespan::FromSeconds(World->GetTimeSeconds()).GetTicks(); }

    bool Collect(const FVector &Location, FRegion Region, int32 &Nearby, int32 &Players) {
        FMythicCombatQueryFilter Filter;
        Filter.bIncludeActors = false;
        TArray<FMythicCombatQueryHit> Hits;
        FMythicCombatQueryResolver::QuerySphere(*World, Location, UMythicPopulationSettings::Get().MaxDistance, Filter, Hits);
        if (Hits.Num() < Region.Num()) return false;
        Nearby += Hits.Num();
        for (const auto &Hit : Hits) {
            if (!Hit.MassEntity.IsSet() || !Hit.EntityId.IsValid() || ById.Contains(Hit.EntityId)) continue;
            // Player movement also registers a Mass obstacle.
            if (Hit.EntityId.GetDomain() == EMythicEntityDomain::PlayerCharacter) {
                ++Players;
                continue;
            }
            ById.Add(Hit.EntityId, Recipients.Num());
            auto &Record = Recipients.AddDefaulted_GetRef();
            Record.Entity = Hit.MassEntity;
            Record.Id = Hit.EntityId;
            if (Recipients.Num() == Region.End) return true;
        }
        return false;
    }

    bool Locate(FPeer &Peer) {
        if (!Peer.Player.IsValid() || !Peer.Player->GetPawn()) return false;
        const FVector Location = Peer.Player->GetPawn()->GetActorLocation();
        const double Radius = UMythicPopulationSettings::Get().MaxDistance;
        const double Distance = FVector::Dist2D(Centers[0], Location);
        const bool bDistant = Setup.bSplit && Distance > Radius;
        if (bDistant) {
            if (Centers.Num() == 1) {
                if (Distance <= 2. * Radius) return false;
                Centers.Add(Location);
            } else if (FVector::Dist2D(Centers[1], Location) > Radius) return false;
        }
        Peer.Region = Setup.Region(bDistant);
        return true;
    }

    bool Select(const APlayerController &Driver) {
        auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        if (!Living || !Living->IsSystemActive() || !Driver.GetPawn()) return false;
        Centers.Reset();
        Centers.Add(Driver.GetPawn()->GetActorLocation());
        Membership.Reset();
        for (const auto &Peer : Peers) {
            if (!Locate(*Peer)) return false;
            Membership.Add(Peer->Identity, Peer->Region);
        }
        if (Membership.Num() != Peers.Num() || (Setup.bSplit && Centers.Num() != 2)) return false;

        Recipients.Reset(Setup.Count);
        ById.Reset();
        ById.Reserve(Setup.Count);
        int32 Nearby = 0;
        int32 Players = 0;
        for (int32 I = 0; I < Centers.Num(); ++I) {
            if (!Collect(Centers[I], Setup.Region(I != 0), Nearby, Players)) return false;
        }
        if (Setup.bSplit) {
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy separation_cm=%.0f radius_cm=%.0f"),
                FVector::Dist2D(Centers[0], Centers[1]), double(UMythicPopulationSettings::Get().MaxDistance));
        }
        int32 WithoutHost = 0;
        for (const auto &Record : Recipients) WithoutHost += !Living->FindHusk(Record.Entity);
        Fabric = Living->GetCausalFabric();
        Registry = Living->GetPersistentNPCRegistry();
        if (!Fabric.IsValid() || !Registry.IsValid()) return false;
        LastEvent = Fabric->GetTotalEventCount();
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy npc_targets=%d player_obstacles=%d"), Recipients.Num(), Players);
        Npc = {Recipients[0].Id, Row(0), Setup.Limit};
        const auto *Stats = World->GetGameInstance()->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
        if (!Casts.Initialize(Setup, Stats) || !Casts.Equip(Player.Subject, Player.Sets, &Setup)
            || !Casts.Equip(Npc.Subject, Npc.Sets, &Setup)) return false;
        if (Setup.bContacts) {
            Contacts.Rows.SetNum(Recipients.Num());
            Contacts.Ranges.SetNum(Setup.ContactParts);
        }
        const int32 Initial = Living->NumActiveHusks();
        const auto Memory = FResidentMemory::Read();
        const double Begin = FPlatformTime::Seconds();
        bool bReady;
        if (Setup.Hosts == EHosts::Mass) {
            FText Error;
            bReady = Stats && Effects.Initialize(Error, *Stats, Setup.Trial(), Setup.Count, Setup.Count, [](int32) { return 0.f; });
            if (bReady && Setup.bImpacts) {
                Contacts.Impacts = MakeUnique<FImpactBatch>();
                bReady = Contacts.Impacts->Initialize(*World.Get(), Setup, *Stats, Error);
                if (bReady && Setup.bFollowUps) {
                    Contacts.FollowUps = MakeUnique<FFollowUps>();
                    Contacts.FollowUps->Batch.Reserve(Recipients.Num(), Recipients.Num(), 1);
                    Contacts.FollowUps->Results.Reserve(1);
                }
            }
            if (bReady && Setup.bChain) {
                MythicEffectStudy::FMassSubjects Roster;
                Roster.Manager = &World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
                const int32 Count = Setup.Region(false).Num();
                Roster.Subjects.Reserve(Count);
                for (int32 I = 0; I < Count; ++I) Roster.Subjects.Add({Recipients[I].Entity, Recipients[I].Id});
                ChainResults.SetNum(Count);
                bReady = Chain.Prepare(*World.Get(), MoveTemp(Roster), Error);
            }
            if (!bReady) UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy cannot bind Mass effects. %s"), *Error.ToString());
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
        auto *Signals = World->GetSubsystem<UMassSignalSubsystem>();
        if (!Signals) return false;
        DeathRows.Reserve(Setup.Count);
        Signals->GetSignalDelegateByName(MythicMass::Died()).AddWeakLambda(World.Get(),
            [this](FName, TConstArrayView<FMassEntityHandle> Entities) {
                if (Stage != Active) return;
                const auto &Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
                for (const auto Entity : Entities) {
                    const auto View = FMassEntityView::TryMakeView(Manager, Entity);
                    if (!View.IsSet()) continue;
                    if (const auto *Id = View.GetFragmentDataPtr<FMythicIdentityFragment>()) QueueDeath(Id->GetEntityId());
                }
            });
        CSV_EVENT_GLOBAL(TEXT("MassAbilitySelected"));
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy selected=%d without_host=%d nearby=%d viewers=%d bubble=%d"),
            Recipients.Num(), WithoutHost, Nearby, Peers.Num(), Setup.bBubble);
        return true;
    }

    void PublishAll() {
        TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_Publish);
        if ((Stage == Active || Stage == Expired) && SentStacks != ActiveStacks) {
            SentStacks = ActiveStacks;
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy sent_layers=%d at=%.6f"), ActiveStacks, FPlatformTime::Seconds());
        }
        for (const auto &Peer : Peers) if (Peer->Current() && Peer->Region.Num()) Publish(*Peer);
    }

    void Begin(FPeer &Peer) const {
        if (!Native.Views.Allow(Peer)) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy failed to allow replication"));
            return;
        }
        Peer.Traffic.Begin(*Peer.Link);
        auto &Server = Peer.Stream();
        if (Setup.bSplit) {
            Server.Publish(CellIndex, Peer.Region.Index(), EAudience::Public);
            if (Peer.Region.First) Server.SetAccess(Peer.Region.Credit(), EAccess::Visible);
        }
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy visible_start=%d visible_count=%d session=%s at=%.6f"),
            Peer.Region.First, Peer.Region.Num(), *Peer.Link->GetSession().ToString(), FPlatformTime::Seconds());
        Publish(Peer);
        if (Setup.bChain) {
            if (!Peer.Region.First) {
                for (int32 I = 0; I < ChainResults.Num(); ++I) {
                    if (ChainResults[I].Parent != INDEX_NONE) ChainResults[I].Publish(Server, Row(I));
                }
            }
            if (bChainFinished) Server.Publish(ChainDone, 1, EAudience::Public);
        }
        if (Stage == Active) {
            for (int32 I = Peer.Region.First; I < Peer.Region.End; ++I) {
                if (!Recipients[I].Stacks && !Recipients[I].bUnavailable) Server.Publish({Row(I), EndedBeforeJoin}, 1, EAudience::Public);
            }
        }
    }

    void Publish(FPeer &Peer) const {
        auto &Server = Peer.Stream();
        for (int32 I = Peer.Region.First; I < Peer.Region.End; ++I) {
            const auto Subject = Row(I);
            const auto &Record = Recipients[I];
            Server.SetAccess(Subject, EAccess::Visible);
            if (Record.bUnavailable) Server.Publish({Subject, Unavailable}, 1, EAudience::Public);
            if (Setup.bContacts && Stage >= Active && Stage <= Expired) {
                Server.Publish({Subject, PlayerBonus}, Contacts.Rows[I].Player, EAudience::Public);
                Server.Publish({Subject, NpcBonus}, Contacts.Rows[I].Npc, EAudience::Public);
                if (Contacts.Impacts) {
                    const auto &Balance = Contacts.Impacts->Balances[I];
                    Server.Publish({Subject, ImpactHealth}, FPlatformMath::AsUInt(Balance.GetHealth()), EAudience::Public);
                    Server.Publish({Subject, ImpactShield}, FPlatformMath::AsUInt(Balance.GetShield()), EAudience::Public);
                }
            }
            if (Setup.Hosts == EHosts::Full) continue;
            Server.Publish({Subject, Power}, FPlatformMath::AsUInt(Record.Bonus), EAudience::Public);
            Server.Publish({Subject, Layers}, Record.Stacks, EAudience::Public);
        }
        if (Stage == Active) Server.Publish(AppliedAt, LastCast, EAudience::Public);
        if (Stage == Active || Stage == Expired) Server.Publish(CastStacks, ActiveStacks, EAudience::Public);
        Server.Publish(Budget, Player.Points, EAudience::Owner);
        if (Setup.bFollowUps) Server.Publish(StaminaAccount, int64(Player.Sets.Values[Casts.StaminaSlot].Current), EAudience::Owner);
        Server.Publish(Phase, Stage, EAudience::Public);
    }

    bool ApplyRows(const FCastSource &Source) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_ApplyRows);
        for (int32 I = 0; I < Recipients.Num(); ++I) {
            auto &Record = Recipients[I];
            if (Record.bUnavailable) continue;
            auto &Value = Effects.Rows[I];
            if ((Setup.Seed && !Effects.SetMagnitude(Setup.Amount(I)))
                || !Effects.Grant(Value, {0, Source.Subject, Row(I), Source.Attempts})
                || Value.Stacks != FMath::Min(Record.Stacks + 1, Setup.Limit)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy rejected eligible target %d after payment"), I);
                return false;
            }
            Record.Credit = Source.Id;
            Record.Context = Source.Attempts;
            Record.Stacks = Value.Stacks;
            Record.Bonus = Value.Receipt().Current;
        }
        return true;
    }

    bool CancelEffect(int32 Index, const FRecord &Record) {
        if (Setup.Hosts != EHosts::Mass) {
            const auto &Slot = Native.Targets[Index];
            auto *ASC = Slot.Resolve(Record);
            return ASC && ASC->RemoveActiveGameplayEffect(Slot.Effect);
        }
        FEffectDelivery Removal;
        auto &Value = Effects.Rows[Index];
        if (!Effects.Runtime.Remove(Value.Handle) || !Effects.Runtime.Poll(Effects.Runtime.GetTime(), Removal)) return false;
        const auto &Removed = Removal.Get();
        if (Record.Credit != Player.Id && Record.Credit != Npc.Id) return false;
        const FSubject Credit = Record.Credit == Npc.Id ? Npc.Subject : Player.Subject;
        return Removed.Change == EEffectChange::Removed && Removed.PreviousStacks == Record.Stacks
            && Removed.Effect.Spec.Target == Row(Index) && Removed.Effect.Spec.Source == Credit
            && Removed.Effect.Spec.Context == Record.Context && Effects.Resolve(Value, Removal)
            && !Value.Stacks && Value.Receipt().Current == 0.f;
    }

    bool CheckRecipients(const FCastSource &Source) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_Eligibility);
        const auto &Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
        for (int32 I = 0; I < Recipients.Num(); ++I) {
            auto &Record = Recipients[I];
            if (Contacts.Impacts) Contacts.Impacts->Directions[I] = TEXT('-');
            if (Record.bUnavailable) continue;
            const auto View = FMassEntityView::TryMakeView(Manager, Record.Entity);
            const bool bPresent = View.IsSet();
            const auto *Identity = bPresent ? View.GetFragmentDataPtr<FMythicIdentityFragment>() : nullptr;
            const bool bSame = Identity && Identity->GetEntityId() == Record.Id;
            const auto *Condition = bSame ? View.GetFragmentDataPtr<FMythicConditionFragment>() : nullptr;
            const bool bDead = (Condition && Condition->Values.Life.IsDead()) || Registry->IsPermaDead(Record.Id)
                || (bSame && View.HasTag<FMythicDeadTag>());
            if (bSame && !bDead) {
                if (Setup.bContacts) {
                    const auto *Motion = View.GetFragmentDataPtr<FTransformFragment>();
                    if (!Motion || !Motion->GetTransform().IsValid()) return false;
                    Contacts.Rows[I].Body = Motion->GetTransform();
                }
                continue;
            }
            if (Record.Stacks && !CancelEffect(I, Record)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy failed to cancel a partial cast at row=%d"), I);
                return false;
            }
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy excluded_row=%d present=%d same_identity=%d dead=%d paid_layers=%d"),
                I, bPresent, bSame, bDead, Record.Stacks);
            Record.bUnavailable = true;
            Record.Stacks = 0;
            Record.Bonus = 0.f;
            ++Excluded;
            ++Ended;
        }
        if (Source.Subject == Npc.Subject && Recipients[ById.FindChecked(Npc.Id)].bUnavailable) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy original NPC caster disappeared before activation"));
            return false;
        }
        return Excluded < Recipients.Num();
    }

    bool Activate(FCastSource &Source, int32 Cost, int64 Received) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_Cast);
        if ((Setup.Hosts == EHosts::Mass && Effects.Runtime.GetTime().GetTicks() != Received)
            || Casts.Loadout->Actions.GetTime().GetTicks() != Received) return false;
        const FActionRequest Input{Source.Subject, Caster, Source.Sets.Command, ++Source.Attempts};
        int32 Forecast = Source.Points;
        if (!Casts.Pay(Input, Source.Sets, Forecast, Cost, true) || Forecast != Source.Points - Cost) return false;
        if (!CheckRecipients(Source)) return false;
        FVector Origin = FVector::ZeroVector;
        if (Setup.bContacts) {
            if (Source.Subject == Caster) {
                const APawn *Pawn = Contacts.Driver.IsValid() ? Contacts.Driver->GetPawn() : nullptr;
                if (!Pawn) return false;
                Origin = Pawn->GetActorLocation();
            } else {
                Origin = Contacts.Rows[ById.FindChecked(Source.Id)].Body.GetLocation();
            }
        }
        TOptional<FGameplayEffectSpec> Spec;
        if (Setup.Hosts != EHosts::Mass) {
            Spec.Emplace(Setup.Trial().MakeSpec({}));
            float Duration;
            if (!Spec->AttemptCalculateDurationFromDef(Duration) || Duration != Setup.Duration) return false;
        }
        if (!Casts.Pay(Input, Source.Sets, Source.Points, Cost, false) || Forecast != Source.Points) return false;
        ++Source.Casts;
        if (Setup.bContacts && !Contacts.Strike(Setup, Casts, Source, Origin, Recipients)) return false;
        const bool bApplied = Spec ? Native.Apply(Setup, Recipients, Source, *Spec) : ApplyRows(Source);
        if (!bApplied) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy incomplete application after payment"));
            return false;
        }
        LastCast = Received;
        for (const auto &Peer : Peers) {
            if (!Peer->Current()) continue;
            auto &Server = Peer->Stream();
            const auto Emit = [&](uint32 Code, int64 Payload) {
                const FCue Cue{Source.Subject == Caster ? Caster : Peer->Region.Credit(), Code, 0, Payload};
                if (Peer->bCaster && Source.Subject == Caster) Server.EmitForInput(Cue, EAudience::Public);
                else Server.Emit(Cue, EAudience::Public);
            };
            Emit(Applied, Cost);
            if (Setup.bContacts) Emit(Extra, Contacts.Cue(Peer->Region.First != 0));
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
            if (Setup.bContacts) Contacts.Report(Peer);
            if (Setup.bChain) {
                if (!bChainFinished) return false;
                TConstArrayView<FChainResult> Rows;
                if (!Peer.Region.First) Rows = ChainResults;
                ReportChain(*Peer.Link, true, Rows, Peer.ChainEvents);
            }
            Peer.bChecked = true;
            Server.SetAccess(Row(Peer.Region.First), EAccess::Hidden);
            Server.SetAccess(Row(Peer.Region.First, 2), EAccess::Visible);
            Server.Publish({Row(Peer.Region.First, 2), Layers}, 0, EAudience::Public);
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
        if (Setup.bTargetDeath && !Player.Attempts && !Registry->IsPermaDead(Recipients.Last().Id)
            && !EndLifetime(Recipients.Last())) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy could not record a death before payment"));
            return false;
        }
        const double Start = FPlatformTime::Seconds();
        if (!Activate(Player, Cost, Received)) {
            ++Denied;
            return false;
        }
        // Only a paid cast changes the ward, so predicted and rejected inputs cannot toggle it.
        if (Setup.bContacts && !Contacts.Protect(Casts, Npc, Recipients, Player.Casts == 1)) return false;
        if (Player.Casts == 2) {
            if (Denied != 1 || Denied != Casts.DeniedCosts) return false;
            while (Npc.Casts + Player.Casts <= Setup.Limit) {
                if (Setup.bContacts && Npc.Casts + Player.Casts == Setup.Limit && !Casts.RemoveTalent(Npc.Subject, Npc.Sets)) return false;
                if (!Activate(Npc, Setup.Price(EVariant::Standard), Received)) return false;
            }
            if (!Casts.Withdraw(Player.Subject, Player.Sets) || !Casts.Withdraw(Npc.Subject, Npc.Sets)) return false;
            if (Casts.PaidSignals != Player.Casts + Npc.Casts) return false;
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy paid_signals=%d sets_removed=%d unpaid=%d stacks_in_flight=%d"),
                Casts.PaidSignals, Casts.Revocations, Casts.DeniedCosts, Setup.Limit);
            if (Setup.bChain) {
                TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_ChainStart);
                FText Error;
                if (!Chain.Start(FTimespan(Received), Error)) {
                    UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy chain failed to start. %s"), *Error.ToString());
                    return false;
                }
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
            if (Peer->Current() && Peer->Region.Contains(Index)) Peer->Stream().Emit(Cue, EAudience::Public);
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
        FAbilityStep Step;
        int32 Changed = 0;
        for (;;) {
            const auto Next = Step.Next(Time, Casts.Loadout->Actions, Effects.Runtime);
            if (Next == EAbilityStep::Done) return Changed;
            if (Next != EAbilityStep::Effect) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy unexpected pending step %d"), int32(Next));
                return 0;
            }
            const auto &Due = Step.Effect;
            const auto &Delivery = Due.Get();
            const auto &Spec = Delivery.Effect.Spec;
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
            if (Record.Credit != Npc.Id || Delivery.PreviousStacks != Record.Stacks || Delivery.Change != Expected
                || Spec.Stacks != (Left ? Left : Record.Stacks) || Delivery.Time.GetTicks() != Deadline) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy expiry row=%d stacks=%d expected=%d time=%lld expected=%lld"),
                    Index, Spec.Stacks, Left, Delivery.Time.GetTicks(), Deadline);
                return 0;
            }
            auto &Value = Effects.Rows[Index];
            if (!Effects.Resolve(Value, Due) || Value.Stacks != Left) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy unresolved stack change at row=%d"), Index);
                return 0;
            }
            ++Changed;
            Record.Bonus = Value.Receipt().Current;
            ReportChange(Index, Left, Deadline);
        }
    }

    bool EndLifetime(const FRecord &Source) {
        auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        const auto &Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
        const MythicEffectStudy::FSubject Ending{Source.Entity, Source.Id};
        if (!Living || !Ending.PublishDeath(*Living, Manager, FGuid::NewGuid())) return false;
        if (Setup.Hosts == EHosts::Resident || Setup.Hosts == EHosts::Pool) {
            if (auto *Body = Living->FindHusk(Source.Entity)) Body->KeepForStudy(false);
            Living->CancelHuskRequest(Source.Entity);
        }
        return true;
    }

    // Mass signals arrive before the World Record commits. Both can describe the same death.
    void QueueDeath(const FMythicEntityId &Id) {
        const int32 *Index = ById.Find(Id);
        if (!Index) return;
        auto &Record = Recipients[*Index];
        if (!Record.Stacks || Record.bDeathQueued) return;
        Record.bDeathQueued = true;
        DeathRows.Add(*Index);
    }

    int32 ReadDeaths(int64 Through) {
        if (Fabric->ReadSince(LastEvent, Events)) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy missed world events"));
            return 0;
        }
        int32 Changed = 0;
        for (const auto &Event : Events) {
            if (Event.EventTag == TAG_WORLD_EVENT_DEATH_PERMANENT) QueueDeath(Event.VictimEntityId);
        }
        for (int32 Index : DeathRows) {
            const auto &Record = Recipients[Index];
            if (!Record.Stacks) continue;
            if (!Registry->IsPermaDead(Record.Id)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy unconfirmed death at row=%d"), Index);
                continue;
            }
            if (!CancelEffect(Index, Record)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy failed to remove the effect on death at row=%d"), Index);
                continue;
            }
            if (Setup.Hosts == EHosts::Mass) {
                ReportChange(Index, 0, Through, true);
                ++Changed;
            }
        }
        DeathRows.Reset();
        return Changed + ReadChanges();
    }

    void AdvanceChain(int64 Through) {
        const auto PublishWave = [&](const MythicGrantStudy::FChainWave &Batch) {
            TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_ChainPublish);
            const double Begin = FPlatformTime::Seconds();
            for (const auto &Pulse : Batch.Pulses) {
                auto &Result = ChainResults[Pulse.Subject];
                if (Result.Parent != INDEX_NONE) {
                    UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy duplicate kill at row=%d"), Pulse.Subject);
                    continue;
                }
                Result = {Pulse.Parent, Pulse.Stacks, Batch.Time};
                for (const auto &Peer : Peers) {
                    if (!Peer->Current() || !Peer->Region.Contains(Pulse.Subject)) continue;
                    auto &Server = Peer->Stream();
                    Result.Publish(Server, Row(Pulse.Subject));
                    Server.Emit({Row(Pulse.Subject), KillingBlow, uint32(Pulse.Parent), Batch.Time}, EAudience::Public);
                    Peer->ChainEvents.Add(Pulse.Subject, Pulse.Parent, Batch.Time);
                }
            }
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy chain_wave=%d kills=%d applications=%d pending=%d cancelled=%d scheduled=%lld lag_ms=%.3f resolve_ms=%.4f verify_ms=%.4f publish_ms=%.4f"),
                Batch.Wave, Batch.Pulses.Num(), Batch.Applications, Batch.Pending, Batch.Cancelled, Batch.Time,
                FTimespan(Through - Batch.Time).GetTotalMilliseconds(), Batch.ResolveMs, Batch.VerifyMs,
                (FPlatformTime::Seconds() - Begin) * 1000.);
        };
        if (!Chain.Advance(FTimespan(Through), PublishWave)) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy live chain disagreed with the expected recipients or attribution"));
            return;
        }
        if (!Chain.Done()) return;
        bChainFinished = true;
        for (const auto &Peer : Peers) {
            if (Peer->Current() && Peer->Region.Num()) Peer->Stream().Publish(ChainDone, 1, EAudience::Public);
        }
        CSV_EVENT_GLOBAL(TEXT("MassAbilityChainDone"));
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy chain_complete=%lld"), Through);
    }

    void Advance(int64 Through) {
        if (!Stage) return;
        AdvanceEffects(Through);
        if (Setup.bChain && !bChainFinished && (Stage == Active || Stage == Expired)) AdvanceChain(Through);
        // Resolve due changes before admitting a new viewer so the snapshot cannot replay an earlier cue.
        for (const auto &Peer : Peers) {
            if (Peer->Region.Num() || !Peer->Current() || !Peer->Link->IsConnected()) continue;
            const auto *Previous = Membership.Find(Peer->Identity);
            if (Setup.bReconnect != (Previous != nullptr) || Peer->Identity == Player.Id) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy unexpected returning identity"));
                return;
            }
            if (Setup.ArrivalWindowMs && Stage == Active) {
                auto &Server = Peer->Stream();
                // Acknowledge the empty view first. Only the effect data should race the next change.
                const uint64 Revision = Server.GetRevision();
                if (!Revision || Server.GetAcknowledgedRevision() != Revision) continue;
                const int64 Due = Setup.Deadline(LastCast, Setup.NextCount(ActiveStacks));
                const double LeadMs = FTimespan(Due - Through).GetTotalMilliseconds();
                if (LeadMs <= 0. || LeadMs > Setup.ArrivalWindowMs) continue;
                if (!Server.Recover(Revision)) {
                    UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy could not request the arrival snapshot"));
                    return;
                }
                UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy arrival_lead_ms=%.4f session=%s layers=%d"),
                    LeadMs, *Peer->Link->GetSession().ToString(), ActiveStacks);
            }
            if (!Locate(*Peer)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy arrival outside the two test cells"));
                return;
            }
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy same_character=%d previous_cell=%d current_cell=%d"),
                Previous != nullptr, Previous ? Previous->Index() : INDEX_NONE, Peer->Region.Index());
            Native.CheckRetention(Recipients, *Registry);
            Begin(*Peer);
        }
    }

    void AdvanceEffects(int64 Through) {
        const FTimespan Time(Through);
        FActionEvent Late;
        if (Setup.Hosts != EHosts::Mass && Casts.Loadout->Actions.Poll(Time, Late)) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy unexpected delayed action"));
            return;
        }
        int32 Changed = Setup.Hosts == EHosts::Mass ? PollChanges(Time) : ReadChanges();
        if (Stage == Active) Changed += ReadDeaths(Through);
        if (!Changed) return;
        if (Setup.bSourceDeath && SentStacks == Setup.Limit && ActiveStacks != SentStacks && !bSourceRemoved) {
            const int32 Index = ById.FindChecked(Npc.Id);
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy source_end=%d remaining=%d"), Index, Recipients[Index].Stacks);
            if (!EndLifetime(Recipients[Index])) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy could not record source death"));
                return;
            }
            Changed += ReadChanges();
            Changed += ReadDeaths(Through);
            if (!bSourceRemoved) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy source removal missed its death frame"));
                return;
            }
        }
        if (Ended == Setup.Count && !Effects.Runtime.Num()) {
            ActiveStacks = 0;
            Stage = Expired;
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
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy bubble_samples=%lld handled=%lld tracked=%lld"),
                BubbleSamples, Visited, Retained);
            CSV_EVENT_GLOBAL(TEXT("MassAbilityExpired"));
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy expired=%d deaths=%d excluded=%d cancelled_stacks=%d delivery_lag_ms=%.3f"),
                Ended - Deaths - Excluded, Deaths, Excluded, RemovedStacks, (Time - FTimespan(Setup.Deadline(LastCast, 0))).GetTotalMilliseconds());
        }
    }

    void Join(APlayerController &Controller, UMassAbilityLink &Link, const FMythicEntityId &Id) {
        auto Peer = MakeShared<FPeer>();
        Peers.Add(Peer);
        Peer->Player = &Controller;
        Peer->Identity = Id;
        Peer->bCaster = !Player.Id.IsValid() && (!Controller.IsLocalController() || Setup.Viewers == 1);
        if (Peer->bCaster) {
            Player = {Id, Caster, Setup.Limit};
            Contacts.Driver = &Controller;
        }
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
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy %s driver=%d actor=%s"),
            Stage ? TEXT("arrived") : TEXT("joined"), Peer->bCaster, *Link.GetOwner()->GetName());
    }

    void Poll() {
        Peers.RemoveAllSwap([](const auto &Peer) { return !Peer->Current(); });
#if UE_REPLICATION_COMPILE_SERVER_CODE
        if (Stage == Active && Setup.bBubble) {
            if (const auto *Subsystem = World->GetSubsystem<UMassReplicationSubsystem>()) {
                for (const auto Client : Subsystem->GetClientReplicationHandles()) {
                    if (!Subsystem->IsValidClientHandle(Client)) continue;
                    const auto &Info = Subsystem->GetClientReplicationInfoChecked(Client);
                    ++BubbleSamples;
                    Visited += Info.HandledEntities.Num();
                    Retained += Info.AgentsData.Num();
                }
            }
        }
#endif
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
                for (const auto &Other : Peers) Begin(*Other);
                return;
            }
        }
    }
};

struct FReferenceView {
    TArray<TWeakObjectPtr<AMythicAbilityNetworkReference>> Owners;
    int32 Pending = INDEX_NONE;
    int32 Next = 0;
    int32 Observed = INDEX_NONE;

    bool Ready(UWorld &World, FRegion Region) {
        if (Owners.Num() == Region.End) return true;
        Observed = INDEX_NONE;
        Owners.SetNum(Region.End);
        int32 Found = 0;
        for (TActorIterator<AMythicAbilityNetworkReference> It(&World); It; ++It) {
            if (!Region.Contains(It->Index)) {
                if (!World.IsNetMode(NM_Client)) continue;
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy replicated a hidden reference owner at row=%d"), It->Index);
                return false;
            }
            if (Owners[It->Index].IsValid()) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy duplicate reference row=%d"), It->Index);
                return false;
            }
            Owners[It->Index] = *It;
            ++Found;
        }
        if (Found == Region.Num()) return true;
        Owners.Reset();
        return false;
    }

    bool Received(const FScenario &Setup, FRegion Region, TConstArrayView<int32> Remaining) {
        Next = FMath::Max(Region.First, Next);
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
            Observed = Spec ? Spec->GetStackCount() : 0;
            if (Observed != Expected) return false;
            if (!Spec) continue;
            if (Spec->GetModifierMagnitude(0) != Setup.Amount(Next) * Expected) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy wrong replicated amount at row=%d"), Next);
                return false;
            }
            const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec->GetEffectContext());
            if (bRemote && Region.First && Context &&
                (Cast<AMythicAbilityNetworkReference>(Context->GetInstigator()) ||
                 Cast<AMythicAbilityNetworkReference>(Context->GetEffectCauser()))) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy exposed the distant caster at row=%d"), Next);
                return false;
            }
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
    FRegion Region;
    bool bPreparing = false;
    FCasts Forecasts;
    FBindings PreviewSets;
    TWeakObjectPtr<UMassAbilityLink> Link;
    FTraffic Traffic;
    TArray<int32> Remaining;
    TArray<int32> Presented;
    int32 LoopStarts = 0;
    int32 LoopEnds = 0;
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
    bool bJoinedActive = false;
    bool bCheckedEligibility = false;
    bool bCheck = false;
    bool bRecover = false;
    bool bFinished = false;
    TArray<FChainResult> Observed;
    FChainEvents Live;
    bool bChainVerified = false;
    bool bContactsVerified = false;
    int32 PreviewedBonuses = 0;
    int32 ConfirmedBonuses = 0;
    int32 CancelledBonuses = 0;

    bool BonusCue(const FMassPresentedCue &Cue, FSubject Subject, const FScenario &Setup) {
        if (Cue.Phase != EMassCuePhase::Executed || Cue.Tag != GAS_HIT_TALENT || Cue.Payload < 0
            || (Subject != Caster && Subject != Region.Credit())) return false;
        if (Cue.Mode != EMassCueMode::Play && (Subject != Caster || !Cue.Input)) return false;
        switch (Cue.Mode) {
        case EMassCueMode::Predict:
            ++PreviewedBonuses;
            return !Cue.Payload;
        case EMassCueMode::Cancel:
            ++CancelledBonuses;
            return !Cue.Payload;
        case EMassCueMode::Confirm:
            ++ConfirmedBonuses;
            break;
        case EMassCueMode::Play:
            break;
        default:
            return false;
        }
        const uint32 Bonuses = uint32(Cue.Payload);
        const uint32 Skills = uint32(Cue.Payload >> 32);
        if (Skills > Bonuses || (Skills && !Setup.bFollowUps)) return false;
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy contact_cue=%u player=%d skills=%u"), Bonuses, Subject == Caster, Skills);
        return true;
    }

    bool RecordKill(int32 Victim, int64 Parent, int64 Time) {
        if (!Region.Contains(Victim) || !Observed.IsValidIndex(Victim) || Parent < Region.First || Parent >= Region.End
            || Parent == Victim || Time <= 0 || Observed[Victim].Parent != INDEX_NONE) return false;
        const auto &Data = Link->Replica().Confirmed();
        const auto Subject = Row(Victim);
        const int64 Stacks = Data.Read({Subject, ChainStacks}).Get(0);
        if (Stacks <= 0 || Stacks > MAX_int32 || Data.Read({Subject, ChainTime}) != Time
            || Data.Read({Subject, ChainParent}) != Parent) return false;
        Observed[Victim] = {int32(Parent), int32(Stacks), Time};
        return true;
    }

    bool InspectChain(bool bSnapshot) {
        const auto &Data = Link->Replica().Confirmed();
        const auto CompleteFlag = Data.Read(ChainDone);
        if (bChainVerified) return CompleteFlag == 1;
        if (!bSnapshot && !CompleteFlag) return true;
        if (CompleteFlag && CompleteFlag != 1) return false;
        for (int32 I = Region.First; I < Region.End; ++I) {
            const auto Parent = Data.Read({Row(I), ChainParent});
            const auto At = Data.Read({Row(I), ChainTime});
            const auto Stacks = Data.Read({Row(I), ChainStacks});
            if (bSnapshot && Parent && Observed.IsValidIndex(I) && Observed[I].Parent == INDEX_NONE
                && !RecordKill(I, *Parent, At.Get(0))) return false;
            if (Region.First || Observed[I].Parent == INDEX_NONE) {
                if (Parent || At || Stacks) return false;
                continue;
            }
            const auto &Hit = Observed[I];
            if (Parent != Hit.Parent || At != Hit.Time || Stacks != Hit.Stacks) return false;
            if (Hit.Parent) {
                // A snapshot can list a victim before the parent that caused its death.
                const auto Earlier = Data.Read({Row(Hit.Parent), ChainTime});
                if (!Earlier || *Earlier >= Hit.Time) return false;
            }
        }
        if (CompleteFlag) {
            bChainVerified = true;
            ReportChain(*Link, false, Observed, Live);
        }
        return true;
    }

    void Play(TConstArrayView<FMassPresentedCue> Items, const FScenario &Setup) {
        for (const auto &Cue : Items) {
            const FSubject Subject{uint32(Cue.Subject), uint32(Cue.Generation)};
            if (Cue.Code == Extra) {
                if (!Setup.bContacts || !BonusCue(Cue, Subject, Setup)) {
                    UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy invalid contact feedback"));
                }
                continue;
            }
            if (Cue.Code == KillingBlow) {
                const int32 Victim = int32(Subject.Number - FirstRecipient);
                if (!Setup.bChain || bChainVerified || Cue.Mode != EMassCueMode::Play || Cue.Tag != GAS_EVENT_DEATH
                    || Cue.Phase != EMassCuePhase::Executed || Subject != Row(Victim) || Cue.Payload < Live.Last
                    || !RecordKill(Victim, Cue.Instance, Cue.Payload)) {
                    UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy invalid chain delivery at row=%d"), Victim);
                    continue;
                }
                Live.Add(Victim, int32(Cue.Instance), Cue.Payload);
                continue;
            }
            if (Cue.Code == Layers) {
                const int32 Index = int32(Subject.Number - FirstRecipient);
                if (!Presented.IsValidIndex(Index) || Subject != Row(Index) || Cue.Tag != GAS_EVENT_SKILL_BEGIN
                    || Cue.Payload <= 0 || Cue.Payload > Setup.Limit
                    || (Cue.Phase == EMassCuePhase::WhileActive) != !Presented[Index]) {
                    UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy invalid sustained cue at row=%d"), Index);
                    continue;
                }
                if (Cue.Phase == EMassCuePhase::Removed) {
                    if (Cue.Payload != Presented[Index]) UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy wrong final cue value"));
                    Presented[Index] = 0;
                    ++LoopEnds;
                } else {
                    Presented[Index] = int32(Cue.Payload);
                    if (Cue.Phase == EMassCuePhase::WhileActive) ++LoopStarts;
                }
                continue;
            }
            const auto Expected = Cue.Code == Applied ? EMassCuePhase::OnActive : EMassCuePhase::Executed;
            if (Cue.Phase != Expected) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy wrong cue phase"));
                continue;
            }
            if (Cue.Mode == EMassCueMode::Predict && !Predicted) {
                UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy first_preview_ms=%.4f"), (FPlatformTime::Seconds() - Traffic.Start) * 1000.);
            }
            if (!Confirmed && !PlayerCues && !MassCues
                && (Cue.Mode == EMassCueMode::Confirm || (Cue.Mode == EMassCueMode::Play && Cue.Code == Applied))) {
                UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy first_committed_cue_at=%.6f"), FPlatformTime::Seconds());
            }
            if (Cue.Mode == EMassCueMode::Confirm) {
                ++Confirmed;
                bCorrected |= Confirmed == 1 && Cue.Payload == 2;
            } else if (Cue.Mode == EMassCueMode::Cancel) ++Cancelled;
            else if (Cue.Mode == EMassCueMode::Predict) ++Predicted;
            else if (Cue.Mode == EMassCueMode::Play && Cue.Code == Applied) {
                if (Subject == Caster) ++PlayerCues;
                else if (Subject == Region.Credit()) ++MassCues;
                else UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy wrong cue source"));
            } else if (Cue.Mode == EMassCueMode::Play && (Cue.Code == Faded || Cue.Code == Died)) {
                const int32 Index = int32(Subject.Number - FirstRecipient);
                const int64 Start = Link->Replica().Confirmed().Read(AppliedAt).Get(0);
                if (!Start || !Region.Contains(Index) || !Remaining.IsValidIndex(Index) || Subject != Row(Index) || !Remaining[Index]) {
                    UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy invalid recipient for effect removal"));
                    continue;
                }
                if (Cue.Code == Died) {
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
                        UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy invalid decay target=%d left=%lld time=%lld"), Index, Cue.Instance, Cue.Payload);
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

    bool FinishSample(bool bWait = false) {
        if (bStarted && ActiveStacks != SeenStacks) {
            SeenStacks = ActiveStacks;
            const double Seen = FPlatformTime::Seconds();
            UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy seen_layers=%d at=%.6f parts=%llu elapsed_ms=%.3f"), SeenStacks,
                Seen, Link->Received().Parts, (Seen - Traffic.Start) * 1000.);
            if (SeenStacks) {
                bActive = true;
                return true;
            }
        }
        if (ActiveStacks || bWait) return true;
        if (bCheck) return false;
        bCheck = true;
        const auto Self = Link->Replica().Confirmed().Access(Caster) == EAccess::Controlled ? Caster : Viewer;
        return Link->Submit({Self, Caster, Check});
    }

    void PollReference(UWorld &World, const FScenario &Setup) {
        if (!bPreparing && References.Pending == INDEX_NONE) return;
        if (!References.Ready(World, Region)) return;
        if (bPreparing) {
            bPreparing = false;
            const auto Self = Link->Replica().Confirmed().Access(Caster) == EAccess::Controlled ? Caster : Viewer;
            if (!Link->Submit({Self, Caster, Prepared})) UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy reference handshake failed"));
        } else if (References.Received(Setup, Region, Remaining)) {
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
        if (!bCaster && (Data.Read(Budget) || Data.Read(StaminaAccount))) return false;
        auto *World = Link->GetWorld();
        if (Frame.bSnapshot && World->IsNetMode(NM_Client)) {
            if (TActorIterator<AMythicNpcHusk>{World}
                || (Setup.Hosts != EHosts::Full && TActorIterator<AMythicAbilityNetworkReference>{World})) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy replicated a private host"));
                return false;
            }
        }
        if (!Stage) return true;
        const int64 Cell = Data.Read(CellIndex).Get(Setup.bSplit ? -1 : 0);
        if (Cell < 0 || Cell > int64(Setup.bSplit) || (bCaster && Cell)) return false;
        if (!Region.Num()) Region = Setup.Region(Cell != 0);
        if (Region.Index() != Cell || Data.Num() != Region.Num() + (bCaster ? 1 : 2) + Region.Index()) return false;
        if (Setup.bSplit) {
            if (Region.First && (Data.Access(Region.Credit()) != EAccess::Visible
                || Data.Read({Region.Credit(), Power}) || Data.Read({Region.Credit(), Layers})
                || Data.Read({Region.Credit(), PlayerBonus}) || Data.Read({Region.Credit(), NpcBonus})
                || Data.Read({Region.Credit(), ImpactHealth}) || Data.Read({Region.Credit(), ImpactShield}))) return false;
            const FRegion Hidden = Setup.Region(!Cell);
            for (int32 I = Hidden.First; I < Hidden.End; ++I) {
                if (Data.Access(Row(I)) != EAccess::Hidden) return false;
            }
        }
        if (Stage == Priming) {
            bPreparing = References.Owners.IsEmpty();
            return Setup.Hosts == EHosts::Full && !bStarted;
        }
        if (Stage == Ready && !bStarted) {
            bStarted = true;
            ActiveStacks = Setup.Limit;
            Remaining.Init(ActiveStacks, Region.End);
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
            if (Setup.bChain && !InspectChain(Frame.bSnapshot)) return false;
            if (Setup.bContacts && Stage == Expired && !bContactsVerified) {
                FBonusTotal Total;
                FImpactTotal Lives;
                for (int32 I = Region.First; I < Region.End; ++I) {
                    const auto PlayerAmount = Data.Read({Row(I), PlayerBonus});
                    const auto NpcAmount = Data.Read({Row(I), NpcBonus});
                    if (!PlayerAmount || !NpcAmount || *PlayerAmount < 0 || *NpcAmount < 0) return false;
                    Total.Add(I, *PlayerAmount, *NpcAmount);
                    if (Setup.bImpacts) {
                        const auto Life = Data.Read({Row(I), ImpactHealth});
                        const auto Guard = Data.Read({Row(I), ImpactShield});
                        if (!Life || !Guard || *Life < 0 || *Life > MAX_uint32 || *Guard < 0 || *Guard > MAX_uint32) return false;
                        const float Health = FPlatformMath::AsFloat(uint32(*Life));
                        const float Shield = FPlatformMath::AsFloat(uint32(*Guard));
                        if (!FMath::IsFinite(Health) || Health < 0.f || Health > Setup.StartingHealth
                            || !FMath::IsFinite(Shield) || Shield < 0.f || Shield > Setup.StartingShield) return false;
                        Lives.Add(I, Health, Shield);
                    }
                }
                if (PreviewedBonuses != Predicted || ConfirmedBonuses != Confirmed || CancelledBonuses != Cancelled) return false;
                Total.Report(*Link, false);
                if (Setup.bImpacts) Lives.Report(*Link, false);
                if (Setup.bFollowUps && bCaster) {
                    const auto Stamina = Data.Read(StaminaAccount);
                    if (!Stamina || *Stamina < 0 || *Stamina > Setup.Stamina) return false;
                    UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy stamina_received=%lld"), *Stamina);
                }
                bContactsVerified = true;
            }
            const int64 Scheduled = Data.Read(CastStacks).Get(-1);
            if (Scheduled < 0 || Scheduled > Setup.Limit || (Stage == Active) != (Scheduled > 0)) return false;
            if (Stage == Active && !bStarted) {
                if (bCaster || !Frame.bSnapshot || Link->Received().Cues) return false;
                bJoinedActive = true;
                bStarted = true;
                ActiveStacks = int32(Scheduled);
                Remaining.Init(ActiveStacks, Region.End);
                for (int32 I = Region.First; I < Region.End; ++I) {
                    if (Data.Read({Row(I), EndedBeforeJoin})) {
                        Remaining[I] = 0;
                        ++Expirations;
                    }
                }
                UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy resumed_layers=%d previous_deaths=%d"), ActiveStacks, Expirations);
            }
            if (!bCheckedEligibility) {
                for (int32 I = Region.First; I < Region.End; ++I) {
                    const auto Exclusion = Data.Read({Row(I), Unavailable});
                    if (!Exclusion) continue;
                    if (*Exclusion != 1 || (bStarted && !Remaining[I])) return false;
                    if (bStarted) {
                        Remaining[I] = 0;
                        ++Expirations;
                    }
                    UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy observed_excluded=%d"), I);
                }
                bCheckedEligibility = true;
            }
            // A cell can lose its last recipient while the cast continues elsewhere.
            if (Expirations == Region.Num()) ActiveStacks = int32(Scheduled);
            if (ActiveStacks != Scheduled) return false;
            for (int32 I = Region.First; I < Region.End; ++I) {
                const int32 LayersExpected = bStarted ? Remaining[I] : 0;
                if (LayersExpected && LayersExpected != ActiveStacks) return false;
                if (Setup.Hosts == EHosts::Full) {
                    if (Data.Read({Row(I), Power}) || Data.Read({Row(I), Layers})) return false;
                    continue;
                }
                if (Presented[I] != LayersExpected) return false;
                const uint32 PowerExpected = FPlatformMath::AsUInt(Setup.Amount(I) * LayersExpected);
                if (Data.Read({Row(I), Power}) != PowerExpected || Data.Read({Row(I), Layers}) != LayersExpected) return false;
            }
            if (Stage == Expired && SeenStacks != 0) {
                if (bStarted) {
                    if (!bActive || Expirations != Region.Num() || MassCues != (bJoinedActive ? 0 : Setup.Limit - 1)) return false;
                    UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy observed_deaths=%d cancelled_stacks=%d"), Deaths, RemovedStacks);
                    if (bCaster) {
                        if (!bCorrected || Predicted != 3 || Confirmed != 2 || Cancelled != 1 || PlayerCues
                            || Link->Received().Denials != 1 || State.Read(Budget) != Setup.Limit - 3) return false;
                    } else if (PlayerCues != (bJoinedActive ? 0 : 2) || Predicted || Confirmed || Cancelled || Link->Received().Denials) return false;
                } else {
                    if (!Frame.bSnapshot || Link->Received().Cues || bCaster) return false;
                    SeenStacks = 0;
                }
            }
            if (Setup.Hosts != EHosts::Full) return FinishSample(Setup.bChain && !bChainVerified);
            if (References.Pending != INDEX_NONE && References.Pending != ActiveStacks) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy missed replicated layer=%d row=%d observed=%d"),
                    References.Pending, References.Next, References.Observed);
                return false;
            }
            References.Next = 0;
            References.Pending = ActiveStacks;
            return true;
        }
        const auto Replacement = Row(Region.First, 2);
        if (Data.Access(Row(Region.First)) != EAccess::Hidden || Data.Read({Replacement, Power})
            || Data.Read({Replacement, Layers}) != 0 || Data.Read({Replacement, PlayerBonus}) || Data.Read({Replacement, NpcBonus})
            || Data.Read({Replacement, ImpactHealth}) || Data.Read({Replacement, ImpactShield})) return false;
        if (Stage == Replaced) {
            if (!bRecover) {
                bRecover = true;
                return Link->RequestSnapshot();
            }
            return Frame.bSnapshot && Frame.Cues.IsEmpty() && Link->Submit({Self, Caster, Finish});
        }
        const int32 ExpectedSnapshots = bJoinedActive && Setup.ArrivalWindowMs ? 3 : 2;
        if (Stage != Complete || bFinished || State.NumPending() || Link->Received().Snapshots != ExpectedSnapshots) return false;
        if (Setup.bSplit && Setup.Hosts == EHosts::Full && World->IsNetMode(NM_Client)) {
            for (TActorIterator<AMythicAbilityNetworkReference> It(World); It; ++It) {
                if (!Region.Contains(It->Index)) return false;
            }
        }
        if (bContactsVerified != Setup.bContacts) return false;
        if (LoopStarts != LoopEnds || Presented.ContainsByPredicate([](int32 Value) { return Value != 0; })) return false;
        UE_LOG(LogAbilityStudy, Display, TEXT("AbilityStudy started_loops=%d stopped_loops=%d"), LoopStarts, LoopEnds);
        bFinished = true;
        Traffic.Report(false, bCaster, *Link);
        return true;
    }

    void Start(UMassAbilityLink &Channel, const FScenario &Setup) {
        Link = &Channel;
        Traffic.Begin(Channel);
        const FMassCueBinding Bindings[]{{EMassCueSource::Activate, Applied, GAS_EVENT_SKILL_BEGIN},
                                          {EMassCueSource::Execute, Faded, GAS_EVENT_SKILL_END},
                                          {EMassCueSource::Execute, Died, GAS_EVENT_DEATH},
                                          {EMassCueSource::Execute, KillingBlow, GAS_EVENT_DEATH},
                                          {EMassCueSource::Execute, Extra, GAS_HIT_TALENT},
                                          {EMassCueSource::WhileNonzero, Layers, GAS_EVENT_SKILL_BEGIN}};
        FText Error;
        if (!Channel.BindCues(Bindings, Error)) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy %s"), *Error.ToString());
            return;
        }
        Presented.SetNumZeroed(Setup.Count);
        if (Setup.bChain) Observed.SetNum(Setup.Region(false).Num());
        Channel.OnCues.AddLambda([this, &Setup](TConstArrayView<FMassPresentedCue> Items) { Play(Items, Setup); });
        Channel.OnFrame.AddLambda([this, &Setup](const FUpdate &Frame) {
            if (!Inspect(Frame, Setup)) {
                UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy mismatch rev=%llu phase=%lld rows=%d predicted=%d confirmed=%d cancelled=%d player=%d npc=%d expired=%d"),
                    Frame.Revision, Link->Replica().Read(Phase).Get(0), Link->Replica().Confirmed().Num(),
                    Predicted, Confirmed, Cancelled, PlayerCues, MassCues, Expirations);
            }
        });
        const auto *Stats = Channel.GetWorld()->GetGameInstance()->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
        if (!Forecasts.Initialize(Setup, Stats) || !Forecasts.Equip(Caster, PreviewSets)) {
            UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy forecast setup failed"));
            return;
        }
        const auto Predict = [this, &Setup](const FIntent &Input, FPreview &Preview) {
            const auto Available = Preview.Read(Budget);
            if (Input.Action != CastAction || Input.Instigator != Caster || Input.Target != Caster || !Available) return false;
            int32 Points = int32(*Available);
            // Without the server's equipment grant, the same command uses its base price.
            const int32 Cost = Setup.Price(EVariant(Input.Variant));
            if (!Cost || !Forecasts.Pay({Caster, Caster, PreviewSets.Command, 1}, PreviewSets, Points, Cost, true)) return false;
            Preview.Set(Budget, Points);
            Preview.Emit({Caster, Applied, 0, *Available - Points});
            if (Setup.bContacts) Preview.Emit({Caster, Extra});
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
        const bool bConfigured = Trial.Setup.bStream ? Link.RouteThroughStream() : !Trial.Setup.bRelay || Link.RouteThrough(*Relay);
        if (bConfigured) return true;
        UE_LOG(LogAbilityStudy, Error, TEXT("AbilityStudy failed to configure transport"));
        return false;
    }

    void Visit(APlayerController &Controller, AActor &Endpoint) {
        if (!Endpoint.HasActorBegunPlay()) return;
        auto *Link = Endpoint.FindComponentByClass<UMassAbilityLink>();
        if (!Link && Controller.HasAuthority()) {
            const auto *State = Controller.GetPlayerState<AMythicPlayerState>();
            if (!Controller.GetPawn() || !State || !State->GetPersistentEntityId().IsValid()) return;
            if (Trial.Stage && Trial.Setup.bSplit) {
                const auto *Body = FMythicMassViewers::Read(*Controller.GetWorld()).Find(Controller);
                if (!Body || !Body->bTracksBody || Body->bLoading) return;
            }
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
