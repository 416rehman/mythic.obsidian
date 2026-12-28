#include "ConsumableEffectFragment.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Effects/MythicVitalEffect.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/Effects/MythicEffect.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Stats/MythicStatDefinition.h"
#include "Stats/MythicTags_Stats.h"

FText FMythicEffectModifierDisplayData::GetAttributeDisplayName() const {
    if (!StatName.IsEmpty()) return StatName;
    if (!Attribute.IsValid()) return {};
    return FText::FromString(FName::NameToDisplayString(Attribute.GetName(), false));
}

FText FMythicEffectModifierDisplayData::GetMagnitudeText() const {
    if (MagnitudeSource == EMythicEffectAmountSource::Calculated) return FText::FromString(TEXT("?"));
    if (ModifierOp == EMassAbilityOperation::Override) return FText::AsNumber(Magnitude);
    const FNumberFormattingOptions Signed = FNumberFormattingOptions().SetAlwaysSign(true);
    if (!bIsPercentage) return FText::AsNumber(Magnitude, &Signed);
    const bool bDivide = ModifierOp == EMassAbilityOperation::DivideAdditive;
    if (bDivide && Magnitude == 0.f) return FText::GetEmpty();
    const float Factor = bDivide ? 1.f / Magnitude : Magnitude;
    return FText::AsPercent(Factor - 1.f, &Signed);
}

FText FMythicEffectModifierDisplayData::GetFormattedText() const {
    return FText::Format(NSLOCTEXT("Mythic", "ModFmt", "{0} {1}"),
                         GetMagnitudeText(), GetAttributeDisplayName());
}

FText FMythicEffectModifierDisplayData::GetRichText() const {
    const FText Pattern = bIsPositive
        ? NSLOCTEXT("Mythic", "EffectGain", "<Pos>{0}</> {1}")
        : NSLOCTEXT("Mythic", "EffectLoss", "<Neg>{0}</> {1}");
    return FText::Format(Pattern, GetMagnitudeText(), GetAttributeDisplayName());
}

FText FMythicEffectDurationDisplayData::GetFormattedText() const {
    switch (DurationType) {
    case EMassEffectLifetime::Instant:
        return FText::GetEmpty();
    case EMassEffectLifetime::Infinite:
        return NSLOCTEXT("Mythic", "Perm", "permanent");
    case EMassEffectLifetime::Timed:
        if (!IsPeriodic()) {
            return FText::Format(NSLOCTEXT("Mythic", "EffectTime", "for <Val>{0}\u00a0s</>"), FText::AsNumber(Duration));
        }
        if (Period == 1.f) {
            return FText::Format(NSLOCTEXT("Mythic", "EffectPerSecond", "per second for <Val>{0}\u00a0s</>"), FText::AsNumber(Duration));
        }
        return FText::Format(NSLOCTEXT("Mythic", "EffectPeriod", "every <Val>{0}\u00a0s</> for <Val>{1}\u00a0s</>"),
                             FText::AsNumber(Period), FText::AsNumber(Duration));
    default:
        return FText::GetEmpty();
    }
}

FText FMythicEffectStackingDisplayData::GetFormattedText() const {
    if (!CanStack()) return {};
    if (StackLimit <= 0) return NSLOCTEXT("Mythic", "UnlimitedStacks", "No stack limit");
    return FText::Format(NSLOCTEXT("Mythic", "EffectStacks", "Up to {0} stacks"), FText::AsNumber(StackLimit));
}

FText FMythicEffectStackingDisplayData::GetRichText() const {
    if (!CanStack()) return {};
    return FText::Format(NSLOCTEXT("Mythic", "StackNote", "<Stack>{0}</>"), GetFormattedText());
}

FText FMythicEffectDisplayData::GetRichText() const {
    TArray<FText> Parts;
    Parts.Reserve(Modifiers.Num());
    for (const auto &Mod : Modifiers) Parts.Add(Mod.GetRichText());
    if (Parts.IsEmpty()) return {};

    FText Result = FText::Join(NSLOCTEXT("Mythic", "EffectSeparator", ", "), Parts);
    const FText Time = Duration.GetFormattedText();
    if (!Time.IsEmpty()) Result = FText::Format(NSLOCTEXT("Mythic", "EffectWithTime", "{0} {1}"), Result, Time);
    if (Stacking.CanStack()) Result = FText::Join(FText::FromString(TEXT("\n")), Result, Stacking.GetRichText());
    return Result;
}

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
const FMythicStatRegistry *FindEffectStats(const UWorld *World) {
    const auto *Game = World ? World->GetGameInstance() : nullptr;
    const auto *Items = Game ? Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>() : nullptr;
    return Items ? &Items->GetStatRegistry() : nullptr;
}

struct FConsumableEffectView {
    const FConsumableEffectEntry &Entry;
    TConstArrayView<FMythicConsumableRoll> Rolls;
    const FMythicStatRegistry *Stats = nullptr;

    float Read(const FMythicEffectAmount &Amount) const {
        float Value = 0.f;
        if (Amount.ReadNumber(Entry.EffectLevel, Value)) return Value;
        const auto *Supplied = Entry.FindMagnitude(Amount.GetSuppliedTag(), Rolls);
        return Supplied ? *Supplied : 0.f;
    }
};

FMythicEffectModifierDisplayData ParseModifier(const FMythicEffectModifier &Modifier, const FConsumableEffectView &View) {
    FMythicEffectModifierDisplayData Data;
    Data.Attribute = Modifier.Stat;
    if (View.Stats) {
        const FMythicStat Target = Modifier.Stat == STAT_NOURISHMENT_CHANGE ? FMythicStat(STAT_NOURISHMENT) : Modifier.Stat;
        if (const auto *Stat = View.Stats->FindStat(Target)) Data.StatName = Stat->DisplayName;
    }
    Data.ModifierOp = Modifier.Operation;
    Data.MagnitudeSource = Modifier.Amount.Source;
    Data.Magnitude = View.Read(Modifier.Amount);
    Data.bIsPercentage = Modifier.Operation == EMassAbilityOperation::MultiplyAdditive
        || Modifier.Operation == EMassAbilityOperation::MultiplyCompound
        || Modifier.Operation == EMassAbilityOperation::DivideAdditive;
    Data.bIsPositive = Modifier.Operation == EMassAbilityOperation::DivideAdditive
        ? Data.Magnitude <= 1.f : Data.Magnitude >= (Data.bIsPercentage ? 1.f : 0.f);
    return Data;
}

FMythicEffectDurationDisplayData ParseDuration(const UMythicEffect *GE, const FConsumableEffectView &View) {
    FMythicEffectDurationDisplayData Data;
    Data.DurationType = GE->Lifetime;
    Data.Period = GE->Period;
    if (GE->Lifetime == EMassEffectLifetime::Timed) Data.Duration = View.Read(GE->Duration);
    else if (GE->Lifetime == EMassEffectLifetime::Infinite) Data.Duration = -1.f;
    return Data;
}

FMythicEffectStackingDisplayData ParseStacking(const UMythicEffect *GE) {
    FMythicEffectStackingDisplayData Data;
    Data.StackingType = GE->Stacking;
    Data.StackLimit = GE->StackLimit;
    return Data;
}

FMythicEffectDisplayData DescribeConsumableEffect(const FConsumableEffectView &View) {
    const auto &Entry = View.Entry;
    FMythicEffectDisplayData Result;
    if (!Entry.GameplayEffectClass) {
        return Result;
    }

    const UMythicEffect *GE = Entry.GameplayEffectClass.GetDefaultObject();

    if (!Entry.DisplayTextOverride.IsEmpty()) {
        return Result;
    }

    for (const FMythicEffectModifier &Mod : GE->Modifiers) {
        Result.Modifiers.Add(ParseModifier(Mod, View));
    }

    Result.Duration = ParseDuration(GE, View);
    Result.Stacking = ParseStacking(GE);

    return Result;
}
}

FMythicEffectDisplayData UConsumableEffectFragment::GetEffectDisplayDataFromEntry(const FConsumableEffectEntry &Entry) {
    return DescribeConsumableEffect({Entry, {}});
}

FMythicEffectDisplayData UConsumableEffectFragment::GetEffectDisplayData(TSubclassOf<UMythicEffect> EffectClass) {
    FConsumableEffectEntry Entry;
    Entry.GameplayEffectClass = EffectClass;
    return GetEffectDisplayDataFromEntry(Entry);
}

FMythicEffectDisplayData UConsumableEffectFragment::GetPrimaryEffectDisplayData() const {
    const auto *Config = GetDefinitionConfig();
    if (!Config || Config->Effects.IsEmpty()) return {};
    return DescribeConsumableEffect({Config->Effects[0], Rolls, FindEffectStats(GetWorld())});
}

TArray<FMythicEffectDisplayData> UConsumableEffectFragment::GetAllEffectDisplayData() const {
    TArray<FMythicEffectDisplayData> Result;
    if (const auto *Config = GetDefinitionConfig()) {
        const auto *Stats = FindEffectStats(GetWorld());
        Result.Reserve(Config->Effects.Num());
        for (const auto &Entry : Config->Effects) Result.Add(DescribeConsumableEffect({Entry, Rolls, Stats}));
    }
    return Result;
}

FText UConsumableEffectFragment::GetCombinedRichText() const {
    const auto *Config = GetDefinitionConfig();
    if (!Config) return FText::GetEmpty();
    const auto *Stats = FindEffectStats(GetWorld());
    TArray<FText> Lines;
    Lines.Reserve(Config->Effects.Num());
    for (const auto &Entry : Config->Effects) {
        const FText Line = Entry.DisplayTextOverride.IsEmpty()
            ? DescribeConsumableEffect({Entry, Rolls, Stats}).GetRichText()
            : Entry.DisplayTextOverride;
        if (!Line.IsEmpty()) Lines.Add(Line);
    }
    return FText::Join(FText::FromString(TEXT("\n")), Lines);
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
