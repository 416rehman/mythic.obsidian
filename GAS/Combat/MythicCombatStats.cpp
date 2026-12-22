#include "GAS/Combat/MythicCombatStats.h"

#include "GameplayEffect.h"

bool FMythicCombatStats::SetModifiers(UE::MassAbilities::FEffectHandle Source, const UGameplayEffect &Effect,
        TConstArrayView<float> Amounts, int32 Stacks) {
    using namespace UE::MassAbilities;
    TArray<FModifier, TInlineAllocator<4>> Next;
    if (Stacks > 0) {
        check(Amounts.Num() == Effect.Modifiers.Num());
        for (int32 I = 0; I < Amounts.Num(); ++I) {
            const auto &Mod = Effect.Modifiers[I];
            const auto Op = EModifierOp(Mod.ModifierOp.GetValue());
            float Amount;
            if (!ensureMsgf(StackMagnitude(Op, Amounts[I], Effect.bFactorInStackCount ? Stacks : 1, Amount),
                TEXT("%s adds up to an invalid %s"), *Effect.GetName(), *Mod.Attribute.GetName())) continue;
            Next.Add({Source, Mod.Attribute, Op, Amount});
        }
    }
    const auto IsOurs = [Source](const FModifier &Mod) { return Mod.Effect == Source; };
    int32 First = Modifiers.IndexOfByPredicate(IsOurs);
    if (First == INDEX_NONE) {
        Modifiers.Append(Next);
        return !Next.IsEmpty();
    }
    int32 Count = 1;
    while (Modifiers.IsValidIndex(First + Count) && IsOurs(Modifiers[First + Count])) ++Count;
    if (Count == Next.Num() && CompareItems(&Modifiers[First], Next.GetData(), Count)) return false;
    // The first override wins, so a refresh keeps its place.
    Modifiers.RemoveAt(First, Count, EAllowShrinking::No);
    Modifiers.Insert(Next, First);
    return true;
}
