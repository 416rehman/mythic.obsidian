#include "GAS/Combat/MythicCombatStats.h"

#include "Algo/IsSorted.h"
#include "GameplayEffect.h"
#include "Mythic/Mythic.h"

using namespace UE::MassAbilities;

namespace {
static_assert(int32(EModifierOp::AddBase) == EGameplayModOp::AddBase);
static_assert(int32(EModifierOp::MultiplyAdditive) == EGameplayModOp::MultiplyAdditive);
static_assert(int32(EModifierOp::DivideAdditive) == EGameplayModOp::DivideAdditive);
static_assert(int32(EModifierOp::Override) == EGameplayModOp::Override);
static_assert(int32(EModifierOp::MultiplyCompound) == EGameplayModOp::MultiplyCompound);
static_assert(int32(EModifierOp::AddFinal) == EGameplayModOp::AddFinal);

bool RunsBefore(const FMythicPermanentStat &Left, const FMythicPermanentStat &Right) {
    if (Left.Layer != Right.Layer) return Left.Layer < Right.Layer;
    if (Left.SourceGuid != Right.SourceGuid) return Left.SourceGuid < Right.SourceGuid;
    return Left.ModifierOp.GetValue() < Right.ModifierOp.GetValue();
}
}

bool FMythicPermanentStat::Compose(float Start, TConstArrayView<FMythicPermanentStat> Rows, float &Out) {
    FModifierChannel Channel;
    const auto Add = [&](const auto &Row) { return Channel.Add(EModifierOp(Row.ModifierOp.GetValue()), Row.Magnitude); };
    if (Algo::IsSorted(Rows, RunsBefore)) {
        for (const auto &Row : Rows) if (!Add(Row)) return false;
    } else {
        TArray<FMythicPermanentStat> Ordered(Rows);
        Ordered.Sort(RunsBefore);
        for (const auto &Row : Ordered) if (!Add(Row)) return false;
    }
    return Channel.Evaluate(Start, Out);
}

bool FMythicCombatStats::Compose(const FGameplayAttribute &Attribute, TConstArrayView<FMythicPermanentStat> Rows,
        FLimit Limit, FBase &Base) const {
    FModifierChannel Rewards, Gear;
    for (const auto &Row : Rows) {
        if (Row.Attribute != Attribute) continue;
        auto &Layer = Row.Layer == EMythicPermanentStatLayer::Progression ? Rewards : Gear;
        if (!Layer.Add(EModifierOp(Row.ModifierOp.GetValue()), Row.Magnitude)) return false;
    }
    if (!Rewards.Evaluate(Base.Start, Base.BeforeGear) || !Gear.Evaluate(Base.BeforeGear, Base.WithGear)) return false;
    Base.WithGear = Limit(Attribute, Base.WithGear);
    return true;
}

bool FMythicCombatStats::SetPermanent(TArray<FMythicPermanentStat> &&Rows, FLimit Limit, TArray<FGameplayAttribute> &Changed,
        FString &Error) {
    TSet<FGuid> Sources;
    TSet<FGameplayAttribute> Touched;
    for (const auto &Row : Rows) {
        bool bDuplicate = false;
        Sources.Add(Row.SourceGuid, &bDuplicate);
        if (!Row.SourceGuid.IsValid() || bDuplicate || !Values.Contains(Row.Attribute)
            || Row.ModifierOp.GetValue() >= EGameplayModOp::Max || !FMath::IsFinite(Row.Magnitude)) {
            Error = FString::Printf(TEXT("Source %s cannot change %s by %g%s."), *Row.SourceGuid.ToString(), *Row.Attribute.GetName(),
                Row.Magnitude, bDuplicate ? TEXT(" because it is listed twice") : TEXT(""));
            return false;
        }
        Touched.Add(Row.Attribute);
    }
    for (const auto &Row : Permanent) Touched.Add(Row.Attribute);
    Rows.Sort(RunsBefore);

    TMap<FGameplayAttribute, FBase> Next;
    for (const auto &Attribute : Touched) {
        auto &Base = Next.Add(Attribute, Values.FindChecked(Attribute));
        if (!Compose(Attribute, Rows, Limit, Base)) {
            Error = FString::Printf(TEXT("The rewards and gear on %s add up to an invalid number."), *Attribute.GetName());
            return false;
        }
    }
    for (const auto &[Attribute, Base] : Next) {
        FBase &Current = Values.FindChecked(Attribute);
        if (Current.WithGear != Base.WithGear || Current.BeforeGear != Base.BeforeGear) Changed.Add(Attribute);
        Current = Base;
    }
    Permanent = MoveTemp(Rows);
    return true;
}

bool FMythicCombatStats::SetStart(const FGameplayAttribute &Attribute, float Value, FLimit Limit) {
    FBase &Current = Values.FindOrAdd(Attribute);
    FBase Next{Limit(Attribute, Value)};
    if (!Compose(Attribute, Permanent, Limit, Next)) return false;
    Current = Next;
    return true;
}

float FMythicCombatStats::AcceptBase(const FGameplayAttribute &Attribute, float Value) {
    FBase &Current = Values.FindOrAdd(Attribute);
    if (Value == Current.WithGear) return Value;
    if (!FMath::IsFinite(Value) || HasPermanent(Attribute)) {
        UE_LOG(Myth, Warning, TEXT("%s stays at %g. Rewards or gear control it, so %g was not stored."),
            *Attribute.GetName(), Current.WithGear, Value);
        return Current.WithGear;
    }
    Current = {Value, Value, Value};
    return Value;
}

const FMythicCombatStats::FRule &FMythicCombatStats::Compile(const FGameplayAttribute &Attribute) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_CompileStat);
    auto &Entry = Values.FindChecked(Attribute);
    Entry.Rule.Reset();
    if (!FMath::IsFinite(Entry.WithGear)) return Entry.Rule;
    auto Rule = MakeShared<FStatSnapshot>(Entry.WithGear);
    for (const auto &Row : Derived) {
        if (DerivedKeys[Row.Slot] == Attribute && Row.Amount && !Rule->Add(0, Row.Op, *Row.Amount)) return Entry.Rule;
    }
    for (const auto &Mod : Modifiers) {
        if (Mod.Attribute == Attribute && !Rule->Add(0, Mod.Op, Mod.Magnitude)) return Entry.Rule;
    }
    Entry.Rule = Rule;
    return Entry.Rule;
}

bool FMythicCombatStats::SetModifiers(UE::MassAbilities::FEffectHandle Source, const UGameplayEffect &Effect,
        TConstArrayView<float> Amounts, int32 Stacks) {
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
