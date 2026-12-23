#include "GAS/MythicStatComponent.h"

#include "AbilitySystemComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Proficiencies.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"

namespace {
struct FStatOrder {
    TArray<FGameplayAttribute> Stats;
    TMap<FGameplayAttribute, int32> Slots;

    FStatOrder() {
        const TSubclassOf<UAttributeSet> Classes[] = {
            UMythicAttributeSet_Life::StaticClass(), UMythicAttributeSet_Offense::StaticClass(),
            UMythicAttributeSet_Defense::StaticClass(), UMythicAttributeSet_Utility::StaticClass(),
            UMythicAttributeSet_Proficiencies::StaticClass(), UMythicAttributeSet_Survival::StaticClass()
        };
        TArray<FGameplayAttribute> Declared;
        for (const auto &Class : Classes) {
            Declared.Reset();
            UAttributeSet::GetAttributesFromSetClass(Class, Declared);
            for (const auto &Stat : Declared) {
                // Incoming damage, healing and similar amounts are spent as they arrive.
                if (Stat.GetUProperty()->HasAnyPropertyFlags(CPF_Transient)) continue;
                Slots.Add(Stat, Stats.Add(Stat));
            }
        }
    }
};

const FStatOrder &StatOrder() {
    static const FStatOrder Order;
    return Order;
}
}

UMythicStatComponent::UMythicStatComponent() {
    SetIsReplicatedByDefault(true);
}

UMythicStatComponent *UMythicStatComponent::Find(const UAbilitySystemComponent *Character) {
    const auto *Owner = Character ? Character->GetOwner() : nullptr;
    return Owner ? Owner->FindComponentByClass<UMythicStatComponent>() : nullptr;
}

float UMythicStatComponent::Read(const UAbilitySystemComponent *Character, const FGameplayAttribute &Stat, float Missing) {
    const auto *Component = Find(Character);
    if (const auto *Found = Component ? Component->Find(Stat) : nullptr) return Found->Value;
    return Character && Character->HasAttributeSetForAttribute(Stat) ? Character->GetNumericAttribute(Stat) : Missing;
}

float UMythicStatComponent::GetStat(const UAbilitySystemComponent *Character, FGameplayAttribute Stat) {
    return Read(Character, Stat);
}

const FMythicStatValue *UMythicStatComponent::Find(const FGameplayAttribute &Stat) const {
    const auto *Slot = StatOrder().Slots.Find(Stat);
    return Slot && Stats.IsValidIndex(*Slot) ? &Stats[*Slot] : nullptr;
}

void UMythicStatComponent::Publish(const FGameplayAttribute &Stat, const FMythicStatValue &Next) {
    const auto *Slot = StatOrder().Slots.Find(Stat);
    if (!Slot) return;
    if (Stats.IsEmpty()) Stats.SetNum(StatOrder().Stats.Num());
    auto &Current = Stats[*Slot];
    if (Current == Next) return;
    const float Before = Current.Value;
    Current = Next;
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicStatComponent, Stats, this);
    OnStatChanged.Broadcast(Stat, Before, Next.Value);
}

void UMythicStatComponent::OnRep_Stats(const TArray<FMythicStatValue> &Previous) {
    const auto &Order = StatOrder().Stats;
    for (int32 Slot = 0; Slot < Stats.Num() && Order.IsValidIndex(Slot); ++Slot) {
        const auto Before = Previous.IsValidIndex(Slot) ? Previous[Slot] : FMythicStatValue();
        if (Before != Stats[Slot]) OnStatChanged.Broadcast(Order[Slot], Before.Value, Stats[Slot].Value);
    }
}

void UMythicStatComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    Params.Condition = COND_OwnerOnly;
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicStatComponent, Stats, Params);
}
