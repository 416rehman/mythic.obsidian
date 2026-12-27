#include "MythicShieldGrants.h"
#include "GAS/Effects/MythicEffect.h"

namespace MythicMassCombat {

bool FShieldGrants::Compile(FGameplayTag Balance, FGameplayTag Maximum, float Duration) {
    Shield = Balance;
    const FMassAbilityStat Layout[] = {{Shield, 0.f}, {Maximum, 0.f}};
    static_assert(UE_ARRAY_COUNT(Layout) == Count);
    FMassEffectSpec Grant;
    Grant.Lifetime = EMassEffectLifetime::Timed;
    Grant.Duration.Fixed = Duration;
    // A lowered ceiling can admit fewer points than the capacity supplied by a new grant.
    Grant.Modifiers = {{Shield, EMassAbilityOperation::AddFinal, 1.f, Shield, 0, 0, false, true},
                       {Maximum, EMassAbilityOperation::AddBase, 1.f, {}, 0, 0, true}};
    const auto Rules = MakeArrayView(&Grant, 1);
    FText Error;
    return Program.Compile(Layout, {}, Error, Rules) && Effects.Compile(Rules, Error);
}

const FShieldGrants::FGrant *FShieldGrants::Lookup(FParticipant Target, FGuid Id) const {
    if (const auto *Account = Accounts.Find(Target)) {
        for (int32 Index : Account->Grants) if (Links[Index].Id == Id) return &Links[Index];
    }
    return nullptr;
}

FGuid FShieldGrants::Find(FParticipant Target, FParticipant Source, FGuid Activation, FName Key) const {
    if (const auto *Account = Accounts.Find(Target)) {
        for (int32 Index : Account->Grants) {
            const auto &Grant = Links[Index];
            if (Grant.Source == Source && Grant.Activation == Activation && Grant.Key == Key) return Grant.Id;
        }
    }
    return {};
}

float FShieldGrants::Remaining(FParticipant Target, FGuid Id) {
    const auto *Grant = Lookup(Target, Id);
    if (!Grant) return 0.f;
    const auto Balances = Effects.GrantBalances(Grant->Effect);
    return Balances.IsEmpty() ? 0.f : Balances[0];
}

float FShieldGrants::Total(FParticipant Target) const {
    const auto *Account = Accounts.Find(Target);
    return Account ? Account->Values[Points].Current : 0.f;
}

float FShieldGrants::ExtraCapacity(FParticipant Target) const {
    const auto *Account = Accounts.Find(Target);
    return Account ? Account->Values[Capacity].Current : 0.f;
}

bool FShieldGrants::Resolve(const FEffectDelivery &Event, FAccount &Account) {
    FGameplayTag Signal;
    return Effects.Resolve(Event, Account.Rows(), {}, [](int32, float &) { return true; }, Signal);
}

FGuid FShieldGrants::Grant(FParticipant Target, FParticipant Source, FGuid Activation, FName Key, float Extra, float Added,
                            float Duration, FRemoved Removed) {
    if (!Target.IsValid() || !Source.IsValid() || !Activation.IsValid() || Key.IsNone() || !FMath::IsFinite(Added)
        || Added <= 0.f || Added > Extra || !FMath::IsFinite(Extra) || Duration <= 0.f || !FMath::IsFinite(Duration)) return {};
    auto &Account = Accounts.FindOrAdd(Target);
    if (Account.bClearing) return {};
    if (Account.Grants.IsEmpty()) {
        Account.Inputs.SetNum(Program.NumInputs());
        if (!Program.Initialize(Account.Rows(), {}, Work)) {
            Accounts.Remove(Target);
            return {};
        }
        Account.Removed = MoveTemp(Removed);
    }
    FModifierValue Supply[Count]{};
    Supply[Points].Current = Added;
    const int32 Index = Links.Add({FGuid::NewGuid(), Activation, Key, Source, {}});
    const FEffectRequest Request{0, Source, Target, uint64(Index), 1, Extra, Duration};
    if (Effects.Apply(Request, Supply) != EEffectResult::Applied) {
        Links.RemoveAt(Index);
        if (Account.Grants.IsEmpty()) Accounts.Remove(Target);
        return {};
    }
    FEffectDelivery Event;
    verify(Effects.Poll(Effects.GetTime(), Event));
    verify(Resolve(Event, Account));
    Links[Index].Effect = Event.Get().Effect.Handle;
    Account.Grants.Add(Index);
    return Links[Index].Id;
}

bool FShieldGrants::Remove(FParticipant Target, FGuid Id) {
    const auto *Grant = Lookup(Target, Id);
    if (!Grant || !Effects.Remove(Grant->Effect)) return false;
    Advance(Effects.GetTime());
    return true;
}

void FShieldGrants::Clear(FParticipant Target) {
    auto *Account = Accounts.Find(Target);
    if (!Account || Account->bClearing) return;
    // A removal callback must not put a new ward on a departing body.
    Account->bClearing = true;
    while (!Account->Grants.IsEmpty()) {
        if (!ensure(Remove(Target, Links[Account->Grants.Last()].Id))) {
            Account->bClearing = false;
            return;
        }
        Account = &Accounts.FindChecked(Target);
    }
    Accounts.Remove(Target);
}

void FShieldGrants::Advance(FTimespan Through) {
    FEffectDelivery Event;
    while (Effects.Poll(Through, Event)) {
        const auto &Effect = Event.Get().Effect;
        const auto Target = Effect.Spec.Target;
        const int32 Index = int32(Effect.Spec.Context);
        auto &Account = Accounts.FindChecked(Target);
        const float Before = Account.Values[Points].Current;
        verify(Resolve(Event, Account));
        const float Left = Before - Account.Values[Points].Current;
        const FGuid Id = Links[Index].Id;
        Links.RemoveAt(Index);
        Account.Grants.RemoveSingleSwap(Index, EAllowShrinking::No);
        // The listener can grant or remove more shields, including the last one on this target.
        const auto Removed = Account.Removed;
        if (Account.Grants.IsEmpty() && !Account.bClearing) Accounts.Remove(Target);
        Removed.ExecuteIfBound(Id, Left);
    }
}

void FShieldGrants::Settle(FParticipant Target, float Before, float After, bool bDamage,
                            TFunctionRef<void(FGuid, float)> Credit) {
    auto *Account = Accounts.Find(Target);
    if (!Account || Before <= After) return;
    // Capacity loss discards the ordinary reserve first. It never earns damage credit.
    const float Loss = (bDamage ? Before : Account->Values[Points].Current) - After;
    if (Loss <= 0.f || !ensure(Effects.SpendUpTo(Target, Shield, Loss, Account->Rows(), {}, Paid))) return;
    if (bDamage) {
        for (const auto &Receipt : Paid) Credit(Links[int32(Receipt.Context)].Id, Receipt.Amount);
    }
}

}
