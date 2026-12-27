#include "Itemization/Inventory/MythicItemBenefit.h"

#include "GAS/Effects/MythicVitalEffect.h"
#include "GAS/Effects/MythicEffect.h"
#include "Itemization/Inventory/Fragments/Actionable/ConsumableEffectFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"

FMythicItemBenefit FMythicItemBenefit::Read(const UItemDefinition *Definition, TConstArrayView<FMythicConsumableRoll> Rolls) {
    FMythicItemBenefit Use;
    const auto *Consumable = UItemDefinition::GetFragment<UConsumableEffectFragment>(Definition);
    if (!Consumable) return Use;
    for (const auto &Entry : Consumable->ConsumableEffectConfig.Effects) {
        const auto *Effect = Entry.GameplayEffectClass.GetDefaultObject();
        if (!Effect) continue;
        const auto Grant = FMythicVitalEffect::Bind(*Effect, Entry.EffectLevel, [&](FGameplayTag Tag) { return Entry.FindMagnitude(Tag, Rolls); });
        if (Grant) (Grant->Heals() ? Use.Health : Use.Nourishment) += Grant->Total();
    }
    return Use;
}
