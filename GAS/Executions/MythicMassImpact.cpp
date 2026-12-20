#include "GAS/Executions/MythicMassImpact.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "MassAbilityExecution.h"
#include "Stats/MythicStatDefinition.h"

namespace MythicMassCombat {
bool FImpactExecution::Describe(const UMythicItemizationDataRegistrySubsystem &Registry, TArray<FMassAbilityParameter> &Profile,
        TArray<FMassEffectSpec> &Specs, FText &Error) {
    const FGameplayAttribute Attributes[]{UMythicAttributeSet_Defense::GetShieldAttribute(), UMythicAttributeSet_Life::GetHealthAttribute()};
    static_assert(UE_ARRAY_COUNT(Attributes) == FBalance::Count);
    Profile.SetNum(FBalance::Count);
    for (int32 I = 0; I < FBalance::Count; ++I) {
        const auto &Attribute = Attributes[I];
        const auto *Stat = Registry.FindStat(Attribute);
        const auto *Set = Attribute.GetAttributeSetClass()->GetDefaultObject<UMythicAttributeSet>();
        const auto *Pair = Set->FindBoundedPairByCurrent(Attribute);
        if (!Stat || !Pair) {
            Error = FText::FromString(FString::Printf(TEXT("Missing stat or bounds for %s."), *Attribute.GetName()));
            return false;
        }
        Profile[I].Key = Stat->StatTag;
        Profile[I].Minimum = {EMassAbilityLimitMode::Fixed, Pair->CurrentFloor, {}, true};
    }

    const auto Debit = [](FGameplayTag Key) {
        return FMassEffectOutput{Key, EMassAbilityOperation::AddBase, -1.f, {}, {}, true};
    };
    Specs.SetNum(EffectCount);
    Specs[ShieldFirst].Calculation = UMassAbilityConsumeInOrder::StaticClass();
    Specs[ShieldFirst].Outputs = {Debit(Profile[FBalance::Shield].Key), {Profile[FBalance::Health].Key}};
    Specs[Bypass].Outputs = {Debit(Profile[FBalance::Health].Key)};
    return true;
}

bool FImpactExecution::Compile(const UMythicItemizationDataRegistrySubsystem &Registry, FText &Error) {
    TArray<FMassAbilityParameter> Profile;
    TArray<FMassEffectSpec> Specs;
    return Describe(Registry, Profile, Specs, Error) && Program.Compile(Profile, {}, Error, Specs) && Effects.Compile(Specs, Error);
}

bool FImpactExecution::Pay(FBalance &Balance, FParticipant Source, FParticipant Target, uint64 Incident, bool bShield, float Total) {
    return Pay({Balance.Values, {}}, Source, Target, Incident, bShield, Total, nullptr);
}

bool FImpactExecution::Pay(FMassAbilityRows Rows, FParticipant Source, FParticipant Target, uint64 Incident,
        bool bShield, float Total, TArray<FEffectSpend> *Receipts) {
    if (Total <= 0.f) {
        if (Receipts) Receipts->Reset();
        return true;
    }
    const FEffectRequest Request{bShield ? ShieldFirst : Bypass, Source, Target, Incident, 1, Total};
    if (Effects.Apply(Request, Rows.Values) != EEffectResult::Applied) return false;
    FEffectDelivery Due;
    FGameplayTag Signal;
    if (!Effects.Poll(Effects.GetTime(), Due) || Due.Get().Change != EEffectChange::Executed) return false;
    const auto &Spec = Due.Get().Effect.Spec;
    return Spec.Context == Incident && Spec.Source == Source && Spec.Target == Target
        && Effects.Resolve(Due, Rows, {}, [](int32, float &) { return true; }, Signal, Receipts)
        && !Effects.Poll(Effects.GetTime(), Due);
}
}
