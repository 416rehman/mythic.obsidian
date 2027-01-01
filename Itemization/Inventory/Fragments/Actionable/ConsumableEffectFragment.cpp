#include "ConsumableEffectFragment.h"

#include "GAS/Effects/MythicVitalEffect.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/Effects/MythicEffect.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"

bool FConsumableEffectConfig::IsValid() const {
    if (Effects.IsEmpty()) return false;
    for (const auto &Entry : Effects) {
        if (!Entry.GameplayEffectClass || !FMath::IsFinite(Entry.EffectLevel) || Entry.EffectLevel <= 0.f) return false;
        for (const auto &Pair : Entry.SetByCallerMagnitudes) {
            if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value)) return false;
        }
    }
    return true;
}

const FConsumableEffectConfig *UConsumableEffectFragment::GetDefinitionConfig() const {
    if (!ParentItemInstance) return Cast<UItemDefinition>(GetOuter()) ? &ConsumableEffectConfig : nullptr;
    auto *Definition = ParentItemInstance->GetItemDefinition();
    const auto *Template = Definition ? UItemDefinition::GetFragment<UConsumableEffectFragment>(Definition) : nullptr;
    return Template && Template->GetClass() == GetClass() ? &Template->ConsumableEffectConfig : nullptr;
}

bool UConsumableEffectFragment::SetRolledMagnitude(FGameplayTag Tag, float Magnitude) {
    if (!Tag.IsValid() || !FMath::IsFinite(Magnitude) || !ParentItemInstance || ParentItemInstance->GetInventoryComponent()) return false;
    int32 Index = 0;
    while (Index < Rolls.Num() && Rolls[Index].Tag.GetTagName().LexicalLess(Tag.GetTagName())) ++Index;
    if (!Rolls.IsValidIndex(Index) || Rolls[Index].Tag != Tag) {
        Rolls.InsertDefaulted(Index);
        Rolls[Index].Tag = Tag;
    }
    Rolls[Index].Magnitude = Magnitude;
    return true;
}

bool UConsumableEffectFragment::HasValidInstanceData() const {
    // A second effect list on a physical stack would bypass the definition.
    const auto &Local = ConsumableEffectConfig;
    if (!Local.Effects.IsEmpty() || Local.bHealing || Local.bUtility || !Local.QuickUseVariant.IsNone() || Local.QuickUsePriority != 0) return false;
    for (int32 Index = 0; Index < Rolls.Num(); ++Index) {
        const auto &Roll = Rolls[Index];
        if (!Roll.Tag.IsValid() || !FMath::IsFinite(Roll.Magnitude)) return false;
        if (Index && !Rolls[Index - 1].Tag.GetTagName().LexicalLess(Roll.Tag.GetTagName())) return false;
    }
    return true;
}

bool UConsumableEffectFragment::CanBeStackedWith(const UItemFragment *Other) const {
    const auto *Fragment = Cast<UConsumableEffectFragment>(Other);
    const auto *Config = GetDefinitionConfig();
    return Fragment && Config && Config == Fragment->GetDefinitionConfig() && Rolls == Fragment->Rolls;
}

void UConsumableEffectFragment::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(ThisClass, Rolls, COND_InitialOrOwner);
}

const float *FConsumableEffectEntry::FindMagnitude(FGameplayTag Tag, TConstArrayView<FMythicConsumableRoll> Rolls) const {
    for (const auto &Roll : Rolls) {
        if (Roll.Tag == Tag) return &Roll.Magnitude;
    }
    return SetByCallerMagnitudes.Find(Tag);
}

namespace {
FMythicEffectDisplayData DescribeConsumableEffect(const FConsumableEffectEntry &Entry, TConstArrayView<FMythicConsumableRoll> Rolls) {
    FMythicEffectDisplayData Result;
    const auto *Effect = Entry.GameplayEffectClass.GetDefaultObject();
    if (!Effect) return Result;
    Result.DisplayTextOverride = Entry.DisplayTextOverride;
    const auto Read = [&](const FMythicEffectAmount &Amount, float &Out) {
        if (Amount.ReadNumber(Entry.EffectLevel, Out)) return FMath::IsFinite(Out);
        if (Amount.Source != EMythicEffectAmountSource::Supplied) return false;
        const auto *Supplied = Entry.FindMagnitude(Amount.GetSuppliedTag(), Rolls);
        if (!Supplied || !FMath::IsFinite(*Supplied)) return false;
        Out = *Supplied;
        return true;
    };
    Result.Modifiers.Reserve(Effect->Modifiers.Num());
    for (const auto &Modifier : Effect->Modifiers) {
        auto &Value = Result.Modifiers.AddDefaulted_GetRef();
        Value.Attribute = Modifier.Stat;
        Value.ModifierOp = Modifier.Operation;
        Value.bHasMagnitude = Read(Modifier.Amount, Value.Magnitude);
    }
    Result.Duration.DurationType = Effect->Lifetime;
    Result.Duration.Period = Effect->Period;
    if (Effect->Lifetime == EMassEffectLifetime::Timed) {
        Result.Duration.bHasDuration = Read(Effect->Duration, Result.Duration.Duration);
    }
    Result.Stacking.StackingType = Effect->Stacking;
    Result.Stacking.StackLimit = Effect->StackLimit;
    return Result;
}
}

FMythicEffectDisplayData UConsumableEffectFragment::GetPrimaryEffectDisplayData() const {
    const auto *Config = GetDefinitionConfig();
    if (!Config || Config->Effects.IsEmpty()) return {};
    return DescribeConsumableEffect(Config->Effects[0], Rolls);
}

TArray<FMythicEffectDisplayData> UConsumableEffectFragment::GetAllEffectDisplayData() const {
    TArray<FMythicEffectDisplayData> Result;
    if (const auto *Config = GetDefinitionConfig()) {
        Result.Reserve(Config->Effects.Num());
        for (const auto &Entry : Config->Effects) Result.Add(DescribeConsumableEffect(Entry, Rolls));
    }
    return Result;
}

#if WITH_EDITOR
bool UConsumableEffectFragment::IsValidFragment(FText &OutErrorMessage) const {
    if (!ConsumableEffectConfig.IsValid()) {
        OutErrorMessage = NSLOCTEXT("Mythic", "ConsumableEffectPayload",
            "Add at least one effect. Each needs a class, a positive level, valid tags and finite values.");
        return false;
    }
    const auto Supplied = [Any = 1.f](FGameplayTag) { return &Any; };
    for (int32 I = 0; I < ConsumableEffectConfig.Effects.Num(); ++I) {
        const auto &Entry = ConsumableEffectConfig.Effects[I];
        const auto &Effect = *Entry.GameplayEffectClass.GetDefaultObject();
        if (FMythicVitalEffect::Bind(Effect, Entry.EffectLevel, Supplied)) continue;
        const auto Problem = Effect.Lifetime != EMassEffectLifetime::Timed
            ? NSLOCTEXT("Mythic", "ConsumableEffectTime", "Give it a duration. Only healing or food can be instant.")
            : MythicEffectTranslation::UnsupportedHold(Effect, false);
        if (Problem.IsEmpty()) continue;
        OutErrorMessage = FText::Format(NSLOCTEXT("Mythic", "ConsumableEffectProblem", "Effect {0} ({1}): {2}"), I,
            FText::FromString(Entry.GameplayEffectClass->GetName()), Problem);
        return false;
    }
    return Super::IsValidFragment(OutErrorMessage);
}
#endif
