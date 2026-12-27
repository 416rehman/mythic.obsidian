#include "Stats/MythicStatRules.h"

#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "Stats/MythicStatDefinition.h"
#include "Stats/MythicTags_Stats.h"
#include "System/MythicAssetManager.h"

TOptional<float> FMythicStatRules::FindSharedStart(const FMythicStat &Stat) {
    const auto &Values = UMythicValuesSettings::Get();
    if (Stat == STAT_POISE) return UMythicCombatSettings::Get().BasePoise;
    if (Stat == STAT_MAX_NOURISHMENT) return Values.NourishmentCapacity;
    if (Stat == STAT_MAX_HYDRATION) return Values.HydrationCapacity;
    if (Stat == STAT_MAX_WARMTH) return Values.WarmthCapacity;
    if (Stat == STAT_MAX_WETNESS) return Values.WetnessCapacity;
    if (Stat == STAT_NOURISHMENT_DECAY_RATE) return Values.bSurvivalNeedsEnabled ? Values.NourishmentDecayPerSecond : 0.f;
    if (Stat == STAT_HYDRATION_DECAY_RATE) return Values.bSurvivalNeedsEnabled ? Values.HydrationDecayPerSecond : 0.f;
    return {};
}

float FMythicStatRule::Limit(float Value, float Cap, FName *Reason) const {
    const auto Because = [&](const TCHAR *Text, float Result) {
        if (Reason && Result != Value) *Reason = Text;
        return Result;
    };
    const float Highest = LimitedBy.IsValid() ? FMath::Clamp(Cap, Minimum, Maximum) : Maximum;
    if (!FMath::IsFinite(Value)) return Because(TEXT("not finite"), FMath::Clamp(Default, Minimum, Highest));
    if (Value < Minimum) return Because(TEXT("minimum"), Minimum);
    if (Value <= Highest) return Value;
    if (Reason) *Reason = LimitedBy.IsValid() ? FName(TEXT("max ") + LimitedBy.GetName()) : FName(TEXT("maximum"));
    return Highest;
}

FMythicStatRules::FMythicStatRules(TConstArrayView<UMythicStatDefinition *> Definitions) {
    for (const auto *Row : Definitions) {
        if (Row->Source == EMythicStatSource::Balance) continue;
        auto &Rule = Rules.AddDefaulted_GetRef();
        Rule.Stat = Row->StatTag;
        Rule.LimitedBy = Row->LimitedBy;
        Rule.Default = FindSharedStart(Rule.Stat).Get(Row->DefaultValue);
        if (Row->bHasMinimum) Rule.Minimum = Row->Minimum;
        if (Row->bHasMaximum) Rule.Maximum = Row->Maximum;
        Rule.bLimitBase = Row->bLimitBase;
        Rule.bState = Row->Source == EMythicStatSource::Written;
    }
    // Assets can load in any order. The server sends stats by position.
    Rules.Sort([](const auto &Left, const auto &Right) { return Left.Stat.GetTagName().LexicalLess(Right.Stat.GetTagName()); });
    for (int32 I = 0; I < Rules.Num(); ++I) Slots.Add(Rules[I].Stat, I);
    for (const auto &Rule : Rules) {
        if (const auto *Maximum = Slots.Find(Rule.LimitedBy)) Rules[*Maximum].Limits.Add(Rule.Stat);
    }
}

const FMythicStatRules &FMythicStatRules::Get() {
    return UMythicAssetManager::Get().GetStatRules();
}

float FMythicStatRules::GetDefault(const FMythicStat &Stat) {
    const auto *Rule = Get().Find(Stat);
    return Rule ? Rule->Default : 0.f;
}

float FMythicStatRules::GetHighest(const FMythicStat &Stat) {
    const auto *Rule = Get().Find(Stat);
    return Rule ? Rule->Maximum : MAX_flt;
}
