#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/MythicEffectProjection.h"
#include "MassAbilityReactionRuntime.h"
#include "Tests/GAS/MythicStatusStudy.h"
#include "Tests/GAS/MythicTalentTestAssets.h"

namespace MythicGrantStudy {
using namespace MythicStatusStudy;
using FKey = MythicCombat::FHitRollKey;

using UE::MassAbilities::EDelivery;

struct FStatusReaction {
    FMassAbilityProgram Program;
    FMassAbilityWorkspace Work;
    UE::MassAbilities::FReactionRuntime Runtime{Program};
    UE::MassAbilities::FReactionGrant Grant;
    UE::MassAbilities::FReactionBatch Batch;
    TArray<UE::MassAbilities::FModifierValue> Owner;
    TArray<UE::MassAbilities::FModifierValue> Other;
    TArray<UE::MassAbilities::FReactionResult> Results;
    int32 Definition = INDEX_NONE;

    bool Bind(const FMythicTriggerSpec &Rule, FText &Error) {
        FMythicReactionProjection Projected;
        if (!Projected.Translate(Rule, Error)) return false;
        return Bind(Projected, Error);
    }

    bool Bind(const FMythicReactionProjection &Projected, FText &Error) {
        if (!Program.Compile(Projected.Parameters, {}, Error)) return false;
        Owner.SetNum(Program.NumValues());
        if (!Program.Initialize({Owner, {}}, {}, Work)) return false;
        Other = Owner;
        Definition = Runtime.Define(Projected.Reaction, Error);
        return Definition != INDEX_NONE;
    }

    bool Give(const FMassSubjects &Group, int32 Source, FGuid Id, int32 Events) {
        if (!Group.Matches(Source) || !Runtime.Restart(Batch)) return false;
        Batch.Reserve(Events, Events);
        Grant = Runtime.Give(Participant(Group, Source), Id, Definition);
        return Grant.Handle.IsValid();
    }

    template<typename RollType, typename AcceptType>
    EDelivery Deliver(const UE::MassAbilities::FReactionEvent &Event, const FMassAbilityContext &Tags,
            float SourceFraction, float OtherFraction, RollType &&Roll, AcceptType &&Accept,
            const TMap<FGameplayTag, float> *Measurements = nullptr) {
        if (!Program.SetBase({Owner, {}}, GAS_MEASURE_HEALTH_FRACTION, SourceFraction, Work)
            || !Program.SetBase({Other, {}}, GAS_MEASURE_HEALTH_FRACTION, OtherFraction, Work)) return EDelivery::Invalid;
        const auto Delivery = Runtime.Dispatch(Batch, Event, Tags, Owner, Other,
            [&](const auto &, uint64 Count) { return Roll(Count); }, Forward<AcceptType>(Accept), &Results, nullptr, {Measurements});
        return Results.Num() == 1 ? Results[0].Delivery : Delivery;
    }
};
}

#endif
