#include "GAS/MythicStatComponent.h"

#include "GAS/MythicCombatComponent.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"
#include "Stats/MythicStatRules.h"

UMythicStatComponent::UMythicStatComponent() {
    SetIsReplicatedByDefault(true);
}

UMythicStatComponent *UMythicStatComponent::Find(const UMythicCombatComponent *Character) {
    const auto *Owner = Character ? Character->GetOwner() : nullptr;
    return Owner ? Owner->FindComponentByClass<UMythicStatComponent>() : nullptr;
}

float UMythicStatComponent::Read(const UMythicCombatComponent *Character, const FMythicStat &Stat, float Missing) {
    const auto *Component = Find(Character);
    if (const auto *Found = Component ? Component->Find(Stat) : nullptr) return Found->Value;
    return Character && Character->HasStat(Stat) ? Character->GetStat(Stat) : Missing;
}

float UMythicStatComponent::GetStat(const UMythicCombatComponent *Character, FMythicStat Stat) {
    return Read(Character, Stat);
}

const FMythicStatValue *UMythicStatComponent::Find(const FMythicStat &Stat) const {
    const int32 Slot = FMythicStatRules::Get().FindSlot(Stat);
    return Stats.IsValidIndex(Slot) ? &Stats[Slot] : nullptr;
}

void UMythicStatComponent::Publish(const FMythicStat &Stat, const FMythicStatValue &Next) {
    const auto &Rules = FMythicStatRules::Get();
    const int32 Slot = Rules.FindSlot(Stat);
    if (Slot == INDEX_NONE) return;
    if (Stats.IsEmpty()) Stats.SetNum(Rules.GetAll().Num());
    auto &Current = Stats[Slot];
    if (Current == Next) return;
    const float Before = Current.Value;
    Current = Next;
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicStatComponent, Stats, this);
    OnStatChanged.Broadcast(Stat, Before, Next.Value);
}

void UMythicStatComponent::OnRep_Stats(const TArray<FMythicStatValue> &Previous) {
    const auto Rules = FMythicStatRules::Get().GetAll();
    for (int32 Slot = 0; Slot < Stats.Num() && Rules.IsValidIndex(Slot); ++Slot) {
        const auto Before = Previous.IsValidIndex(Slot) ? Previous[Slot] : FMythicStatValue();
        if (Before != Stats[Slot]) OnStatChanged.Broadcast(Rules[Slot].Stat, Before.Value, Stats[Slot].Value);
    }
}

void UMythicStatComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    Params.Condition = COND_OwnerOnly;
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicStatComponent, Stats, Params);
}
