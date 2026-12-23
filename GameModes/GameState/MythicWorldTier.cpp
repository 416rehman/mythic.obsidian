#include "GameModes/GameState/MythicWorldTier.h"

#include "Curves/RealCurve.h"
#include "Misc/DataValidation.h"

#define LOCTEXT_NAMESPACE "MythicWorldTier"

namespace {
float TierRate(const FCurveTableRowHandle &Row, int32 Tier) {
    const auto *Curve = Row.GetCurve(TEXT("World tier"));
    return Curve ? FMath::Max(0.f, Curve->Eval(Tier)) : 1.f;
}
}

FMythicWorldTierRates FMythicWorldTierCurves::At(int32 Tier) const {
    FMythicWorldTierRates Rates;
    Rates.EnemyHealth = TierRate(EnemyHealth, Tier);
    Rates.EnemyDamage = TierRate(EnemyDamage, Tier);
    Rates.Experience = TierRate(Experience, Tier);
    Rates.Gold = TierRate(Gold, Tier);
    Rates.LegendaryDrops = TierRate(LegendaryDrops, Tier);
    Rates.MythicDrops = TierRate(MythicDrops, Tier);
    Rates.ItemLevel = FMath::Max(1, FMath::RoundToInt(TierRate(ItemLevel, Tier)));
    return Rates;
}

#if WITH_EDITOR
bool FMythicWorldTierCurves::Validate(FDataValidationContext &Context, int32 MaxTier) const {
    struct FRow { const FCurveTableRowHandle &Handle; FText Name; bool bMayBeZero; };
    const FRow Rows[] = {
        {EnemyHealth, LOCTEXT("EnemyHealth", "Enemy Health"), false},
        {EnemyDamage, LOCTEXT("EnemyDamage", "Enemy Damage"), false},
        {Experience, LOCTEXT("Experience", "Experience"), false},
        {Gold, LOCTEXT("Gold", "Gold"), true},
        {LegendaryDrops, LOCTEXT("LegendaryDrops", "Legendary Drops"), true},
        {MythicDrops, LOCTEXT("MythicDrops", "Mythic Drops"), true},
        {ItemLevel, LOCTEXT("ItemLevel", "Item Level"), false},
    };
    bool bValid = true;
    for (const auto &Row : Rows) {
        if (Row.Handle.IsNull()) continue;
        const auto *Curve = Row.Handle.GetCurve(TEXT("World tier"), false);
        if (!Curve) {
            Context.AddError(FText::Format(LOCTEXT("MissingRow", "World Tier Curves, {0}: the table has no row named {1}. Pick an existing row or clear it."),
                Row.Name, FText::FromName(Row.Handle.RowName)));
            bValid = false;
            continue;
        }
        for (int32 Tier = 1; Tier <= MaxTier; ++Tier) {
            const float Value = Curve->Eval(Tier);
            if (Value > 0.f || (Row.bMayBeZero && Value == 0.f)) continue;
            Context.AddError(FText::Format(LOCTEXT("BadValue", "World Tier Curves, {0}: row {1} gives {2} at world tier {3}. Use {4}."),
                Row.Name, FText::FromName(Row.Handle.RowName), Value, Tier,
                Row.bMayBeZero ? LOCTEXT("ZeroOrMore", "zero or more") : LOCTEXT("AboveZero", "a value above zero")));
            bValid = false;
        }
    }
    return bValid;
}
#endif

#undef LOCTEXT_NAMESPACE
