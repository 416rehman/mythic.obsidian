#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "GAS/Abilities/MythicGA_Triggered.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "MassAbilityReactionRuntime.h"
#include "Tests/GAS/MythicStatusStudy.h"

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
        if (Rule.EffectToApply || Rule.Condition.RequiredFacing != EMythicTriggerFacing::Any) {
            Error = FText::FromString(TEXT("Expected a status grant with no facing condition."));
            return false;
        }
        TArray<FMassAbilityParameter> Values{{GAS_STATE_HEALTH, 1.f}};
        const auto Parameter = [&](FGameplayTag Tag, float Default) {
            if (Tag.IsValid()) Values.Add({Tag, Default});
            return FMassAbilityAmount{Tag, Default};
        };
        FMassReactionSpec Spec;
        Spec.Listen = Rule.TriggerEvent;
        Spec.Response = Rule.StatusToApply;
        Spec.Target = Rule.Target == EMythicTriggerTarget::Self ? EMassReactionSubject::Owner : EMassReactionSubject::Other;
        Spec.EveryNth = Rule.EveryNthEvent;
        Spec.Chance = Parameter(Rule.ChanceParameter, Rule.Chance);
        Spec.Cooldown.Fixed = Rule.InternalCooldown;
        Spec.Magnitude = Parameter(Rule.MagnitudeParameter, Rule.Magnitude);
        Spec.Duration = Parameter(Rule.DurationParameter, Rule.Duration);
        Spec.Targeting.Radius = Parameter(Rule.RadiusParameter, Rule.Radius);
        Spec.Targeting.MaxTargets = Rule.MaxTargets;
        const auto &Gate = Rule.Condition;
        Spec.Owner = Gate.SourceQuery;
        Spec.TargetTags = Gate.TargetQuery;
        if (Gate.RequiredWorldTag.IsValid()) Spec.World = FGameplayTagQuery::MakeQuery_MatchTag(Gate.RequiredWorldTag);
        if (Gate.RequiredEventTag.IsValid()) Spec.Action = FGameplayTagQuery::MakeQuery_MatchTag(Gate.RequiredEventTag);
        Spec.Ranges = {{EMassReactionSubject::Owner, GAS_STATE_HEALTH, Gate.SourceHealthMin, Gate.SourceHealthMax},
            {Spec.Target, GAS_STATE_HEALTH, Gate.TargetHealthMin, Gate.TargetHealthMax}};
        if (!Program.Compile(Values, {}, Error)) return false;
        Owner.SetNum(Program.NumValues());
        if (!Program.Initialize({Owner, {}}, {}, Work)) return false;
        Other = Owner;
        Definition = Runtime.Define(Spec, Error);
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
            float SourceFraction, float OtherFraction, RollType &&Roll, AcceptType &&Accept) {
        if (!Program.SetBase({Owner, {}}, GAS_STATE_HEALTH, SourceFraction, Work)
            || !Program.SetBase({Other, {}}, GAS_STATE_HEALTH, OtherFraction, Work)) return EDelivery::Invalid;
        const auto Delivery = Runtime.Dispatch(Batch, Event, Tags, Owner, Other,
            [&](const auto &, uint64 Count) { return Roll(Count); }, Forward<AcceptType>(Accept), &Results);
        return Results.Num() == 1 ? Results[0].Delivery : Delivery;
    }
};

struct FTalent {
    UTalentDefinition *Definition;
    const UMythicGA_Triggered *Ability;

    static TArray<FTalent> Load() {
        auto &Assets = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
        Assets.SearchAllAssets(true);
        TArray<FAssetData> Definitions;
        Assets.GetAssetsByClass(UTalentDefinition::StaticClass()->GetClassPathName(), Definitions);
        Definitions.Sort([](const auto &A, const auto &B) { return A.PackageName.LexicalLess(B.PackageName); });
        TArray<FTalent> Result;
        Result.Reserve(Definitions.Num());
        for (const auto &Asset : Definitions) {
            auto *Def = Cast<UTalentDefinition>(Asset.GetAsset());
            const auto *Ability = Def ? Cast<UMythicGA_Triggered>(Def->AbilityDef.Ability.GetDefaultObject()) : nullptr;
            if (Ability) Result.Add({Def, Ability});
        }
        return Result;
    }
};
}

#endif
