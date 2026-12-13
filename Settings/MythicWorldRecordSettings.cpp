#include "Settings/MythicWorldRecordSettings.h"

#include "World/LivingWorld/MythicTags_LivingWorld.h"

const TSharedPtr<const UMythicWorldRecordSettings::FRuleTable> &UMythicWorldRecordSettings::GetRules() const {
    check(IsInGameThread());
    if (!CompiledRules) {
        auto Table = MakeShared<FRuleTable>();
        Table->Reserve(RecordRules.Num());
        for (const auto &Rule : RecordRules) {
            if (!ensure(Rule.Tag.IsValid() && !Table->Contains(Rule.Tag)
                && FMath::IsFinite(Rule.Significance) && Rule.Significance >= 0.f && Rule.Significance <= 1.f
                && FMath::IsFinite(Rule.WitnessRadius) && Rule.WitnessRadius >= 0.f)) {
                continue;
            }
            FMythicResolvedRecordRule Resolved{{}, Rule.Significance, Rule.WitnessRadius, Rule.Retention, Rule.bRequiresRuling};
            for (const auto &[Axis, Weight] : Rule.Axes) {
                const int32 Index = static_cast<int32>(Axis);
                if (ensure(Index < MoralAxisCount && FMath::IsFinite(Weight))) {
                    Resolved.Vector.AxisValues[Index] = FMath::Clamp(Weight, -1.0f, 1.0f);
                }
            }
            Table->Add(Rule.Tag, Resolved);
        }
        CompiledRules = Table;
    }
    return CompiledRules;
}

void UMythicWorldRecordSettings::PostReloadConfig(FProperty *PropertyThatWasLoaded) {
    CompiledRules.Reset();
    Super::PostReloadConfig(PropertyThatWasLoaded);
}

#if WITH_EDITOR
void UMythicWorldRecordSettings::PostEditChangeProperty(FPropertyChangedEvent &Event) {
    CompiledRules.Reset();
    Super::PostEditChangeProperty(Event);
}
#endif

FMythicMoralAction UMythicWorldRecordSettings::MoralVector(FGameplayTag Tag) const {
    const auto *Rule = GetRules()->Find(Tag);
    return Rule ? Rule->Vector : FMythicMoralAction{};
}

FMythicMoralAction FMythicMoralSignature::MakeKillActionMoralVector() {
    return GetDefault<UMythicWorldRecordSettings>()->MoralVector(TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL);
}

FMythicMoralAction FMythicMoralSignature::MakeMercyActionMoralVector() {
    return GetDefault<UMythicWorldRecordSettings>()->MoralVector(TAG_LIVINGWORLD_ACTION_MERCY_TEND);
}

FMythicMoralAction FMythicMoralSignature::MakeTrespassActionMoralVector() {
    return GetDefault<UMythicWorldRecordSettings>()->MoralVector(TAG_LIVINGWORLD_ACTION_PROPERTY_TRESPASS);
}

FMythicMoralAction FMythicMoralSignature::MakeTheftActionMoralVector() {
    return GetDefault<UMythicWorldRecordSettings>()->MoralVector(TAG_LIVINGWORLD_ACTION_THEFT_STEAL);
}
