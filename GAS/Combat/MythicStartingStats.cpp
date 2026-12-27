#include "GAS/Combat/MythicStartingStats.h"

#include "GAS/MythicEffectProjection.h"
#include "GAS/Effects/MythicEffect.h"

#define LOCTEXT_NAMESPACE "MythicStartingStats"

using namespace UE::MassAbilities;

namespace {
/** A stat in a loop reads another one in it and is read by one. Drop the rest until nothing changes. */
int32 FindLoop(TConstArrayView<FMythicDerivedStat> Derived) {
    TSet<int32> Open;
    for (const auto &Row : Derived) Open.Add(Row.Slot);
    const auto CanLoop = [&](int32 Slot) {
        bool bReads = false;
        bool bRead = false;
        for (const auto &Row : Derived) {
            const auto &Reads = Row.Calculation.Reads;
            bReads |= Row.Slot == Slot && Reads.ContainsByPredicate([&](int32 Read) { return Open.Contains(Read); });
            bRead |= Open.Contains(Row.Slot) && Reads.Contains(Slot);
        }
        return bReads && bRead;
    };
    for (bool bSettled = true; bSettled;) {
        bSettled = false;
        for (auto It = Open.CreateIterator(); It; ++It) {
            if (CanLoop(*It)) continue;
            It.RemoveCurrent();
            bSettled = true;
        }
    }
    return Derived.IndexOfByPredicate([&](const auto &Row) { return Open.Contains(Row.Slot); });
}
}

void FMythicStartingStats::Read(TConstArrayView<TSubclassOf<UMythicEffect>> Effects, TArray<FMythicStat> &Keys,
        TArray<FText> &Errors) {
    const auto Reject = [&](const UMythicEffect &Effect, int32 Modifier, const FText &Why) {
        Errors.Add(FText::Format(LOCTEXT("Modifier", "{0}, modifier {1} ({2}): {3}"), FText::FromString(Effect.GetClass()->GetName()),
            Modifier, FText::FromString(Effect.Modifiers[Modifier].Stat.GetName()), Why));
    };
    for (int32 E = 0; E < Effects.Num(); ++E) {
        const auto *Effect = Effects[E].GetDefaultObject();
        if (!Effect) {
            Errors.Add(FText::Format(LOCTEXT("Missing", "Default effect {0} is empty. Choose an effect or remove the entry."), E));
            continue;
        }
        const bool bStart = Effect->Lifetime == EMassEffectLifetime::Instant;
        auto Why = MythicEffectTranslation::UnsupportedStart(*Effect);
        if (!Why.IsEmpty()) {
            Errors.Add(FText::Format(LOCTEXT("Effect", "{0}: {1}"), FText::FromString(Effect->GetClass()->GetName()), Why));
            continue;
        }
        for (int32 I = 0; I < Effect->Modifiers.Num(); ++I) {
            const auto &Mod = Effect->Modifiers[I];
            Why = MythicEffectTranslation::UnsupportedModifier(Mod);
            if (!Why.IsEmpty()) {
                Reject(*Effect, I, Why);
                continue;
            }
            const int32 Slot = Keys.AddUnique(Mod.Stat);
            if (bStart) {
                float Value = 0.f;
                if (Mod.Operation != EMassAbilityOperation::Override
                    || !Mod.Amount.ReadNumber(1.f, Value) || !FMath::IsFinite(Value)) {
                    Reject(*Effect, I, LOCTEXT("Start", "Set its operation to Override and its amount to Number. An instant effect gives the starting value."));
                } else if (Bases.Contains(Mod.Stat)) {
                    Reject(*Effect, I, LOCTEXT("Twice", "This stat already has a starting value. Keep one of them."));
                } else {
                    Bases.Add(Mod.Stat, Value);
                }
                continue;
            }
            FModifierCalculation Calculation;
            const auto *Source = Mod.Amount.Source == EMythicEffectAmountSource::Calculated ? Mod.Amount.Calculation.GetDefaultObject() : nullptr;
            if (Source && Source->Bind(Mod, Keys, Calculation)) {
                Derived.Add({Effect, I, Slot, EModifierOp(Mod.Operation), MoveTemp(Calculation)});
            } else {
                Reject(*Effect, I, LOCTEXT("Derived", "An infinite effect works a stat out from others. Use a stat contribution calculation with Multiply Additive and rows for this stat in Combat Settings, or a level growth calculation with Add Base."));
            }
        }
    }
    for (int32 Loop; (Loop = FindLoop(Derived)) != INDEX_NONE;) {
        Reject(*Derived[Loop].Effect, Derived[Loop].Modifier, LOCTEXT("Loop", "This stat ends up depending on itself. Remove one of the stats it reads."));
        Derived.RemoveAt(Loop);
    }
}

#undef LOCTEXT_NAMESPACE
