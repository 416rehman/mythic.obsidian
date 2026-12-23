#include "ConsumableEffectFragment.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "GAS/Effects/MythicVitalEffect.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicStatComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "UObject/UnrealType.h"

static const FAttributeBasedFloat *GetAttributeBasedFloat(const FGameplayEffectModifierMagnitude &Magnitude) {
    static FStructProperty *Prop = nullptr;
    if (!Prop) {
        Prop = CastField<FStructProperty>(FGameplayEffectModifierMagnitude::StaticStruct()->FindPropertyByName(TEXT("AttributeBasedMagnitude")));
    }
    if (Prop) {
        return Prop->ContainerPtrToValuePtr<FAttributeBasedFloat>(&Magnitude);
    }
    return nullptr;
}


FText FMythicEffectModifierDisplayData::GetAttributeDisplayName() const {
    if (!Attribute.IsValid()) {
        return FText::FromString(TEXT("Unknown"));
    }
    return FText::FromString(Attribute.GetName());
}

FText FMythicEffectModifierDisplayData::GetMagnitudeText() const {
    FString Sign = bIsPositive ? TEXT("+") : TEXT("");

    switch (MagnitudeSource) {
    case EMythicMagnitudeSource::AttributeBased: {
        if (FMath::IsNearlyEqual(BackingCoefficient, 1.0f)) {
            return FText::Format(NSLOCTEXT("Mythic", "PerAttr", "{0}1 per {1}"),
                                 FText::FromString(Sign), FText::FromString(BackingAttribute.GetName()));
        }
        if (BackingCoefficient > 1.0f) {
            return FText::Format(NSLOCTEXT("Mythic", "PerAttrMult", "{0}{1} per {2}"),
                                 FText::FromString(Sign), FText::AsNumber(static_cast<int32>(BackingCoefficient)),
                                 FText::FromString(BackingAttribute.GetName()));
        }
        int32 Divisor = FMath::RoundToInt(1.0f / BackingCoefficient);
        return FText::Format(NSLOCTEXT("Mythic", "PerAttrDiv", "{0}1 per {1} {2}"),
                             FText::FromString(Sign), FText::AsNumber(Divisor),
                             FText::FromString(BackingAttribute.GetName()));
    }
    case EMythicMagnitudeSource::Custom:
        return FText::FromString(TEXT("?"));
    default:
        if (bIsPercentage) {
            float DisplayValue = Magnitude;
            if (ModifierOp == EGameplayModOp::Multiplicitive ||
                ModifierOp == EGameplayModOp::MultiplyAdditive ||
                ModifierOp == EGameplayModOp::MultiplyCompound) {
                DisplayValue = (Magnitude - 1.0f) * 100.0f;
                Sign = DisplayValue >= 0 ? TEXT("+") : TEXT("");
            }
            else {
                DisplayValue = Magnitude * 100.0f;
            }
            return FText::FromString(FString::Printf(TEXT("%s%.0f%%"), *Sign, DisplayValue));
        }
        return FText::FromString(FString::Printf(TEXT("%s%.0f"), *Sign, Magnitude));
    }
}

FText FMythicEffectModifierDisplayData::GetFormattedText() const {
    return FText::Format(NSLOCTEXT("Mythic", "ModFmt", "{0} {1}"),
                         GetMagnitudeText(), GetAttributeDisplayName());
}

FText FMythicEffectModifierDisplayData::GetRichText() const {
    FString Tag = bIsPositive ? TEXT("Pos") : TEXT("Neg");
    return FText::FromString(FString::Printf(TEXT("<%s>%s %s</>"),
                                             *Tag, *GetMagnitudeText().ToString(), *GetAttributeDisplayName().ToString()));
}

FText FMythicEffectModifierDisplayData::GetMagnitudeText(UAbilitySystemComponent *ASC, bool bShowContext) const {
    if (MagnitudeSource != EMythicMagnitudeSource::AttributeBased || !ASC) {
        return GetMagnitudeText();
    }

    if (!ASC->HasAttributeSetForAttribute(BackingAttribute)) {
        return GetMagnitudeText();
    }

    float CalculatedMag = BackingCoefficient * UMythicStatComponent::Read(ASC, BackingAttribute);
    FString Sign = CalculatedMag >= 0 ? TEXT("+") : TEXT("");

    FText ContextText = FText::GetEmpty();
    if (bShowContext) {
        ContextText = FText::Format(NSLOCTEXT("Mythic", "ScalingContext", " <Context>({0} * {1})</>"),
                                    FText::AsNumber(BackingCoefficient),
                                    FText::FromString(BackingAttribute.GetName()));
    }

    if (bIsPercentage) {
        return FText::Format(NSLOCTEXT("Mythic", "CalcPercent", "{0}{1}%{2}"),
                             FText::FromString(Sign),
                             FText::AsNumber(static_cast<int32>(CalculatedMag * 100.0f)),
                             ContextText);
    }
    return FText::Format(NSLOCTEXT("Mythic", "CalcFlat", "{0}{1}{2}"),
                         FText::FromString(Sign),
                         FText::AsNumber(static_cast<int32>(CalculatedMag)),
                         ContextText);
}

FText FMythicEffectModifierDisplayData::GetRichText(UAbilitySystemComponent *ASC, bool bShowContext) const {
    FString Tag = bIsPositive ? TEXT("Pos") : TEXT("Neg");
    return FText::FromString(FString::Printf(TEXT("<%s>%s %s</>"),
                                             *Tag, *GetMagnitudeText(ASC, bShowContext).ToString(), *GetAttributeDisplayName().ToString()));
}


FText FMythicEffectDurationDisplayData::GetFormattedText() const {
    switch (DurationType) {
    case EGameplayEffectDurationType::Instant:
        return FText::GetEmpty();
    case EGameplayEffectDurationType::Infinite:
        return NSLOCTEXT("Mythic", "Perm", "permanent");
    case EGameplayEffectDurationType::HasDuration:
        if (DurationSource == EMythicMagnitudeSource::AttributeBased) {
            return FText::Format(NSLOCTEXT("Mythic", "DurAttr", "duration scales with {0}"),
                                 FText::FromString(DurationBackingAttribute.GetName()));
        }
        if (IsPeriodic()) {
            return FText::Format(NSLOCTEXT("Mythic", "Periodic", "every <Val>{0}s</> for <Val>{1}s</>"),
                                 FText::AsNumber(Period), FText::AsNumber(Duration));
        }
        return FText::Format(NSLOCTEXT("Mythic", "Timed", "for <Val>{0}s</>"), FText::AsNumber(Duration));
    default:
        return FText::GetEmpty();
    }
}

FText FMythicEffectDurationDisplayData::GetRichText() const {
    FText Dur = GetFormattedText();
    if (Dur.IsEmpty()) {
        return Dur;
    }
    return Dur;
}

FText FMythicEffectDurationDisplayData::GetFormattedText(UAbilitySystemComponent *ASC, bool bShowContext) const {
    if (DurationType != EGameplayEffectDurationType::HasDuration) {
        return GetFormattedText();
    }
    if (DurationSource != EMythicMagnitudeSource::AttributeBased || !ASC) {
        return GetFormattedText();
    }

    if (!ASC->HasAttributeSetForAttribute(DurationBackingAttribute)) {
        return GetFormattedText();
    }

    float CalcDuration = DurationBackingCoefficient * UMythicStatComponent::Read(ASC, DurationBackingAttribute);

    FText ContextText = FText::GetEmpty();
    if (bShowContext) {
        ContextText = FText::Format(NSLOCTEXT("Mythic", "ScalingContext", " <Context>({0} * {1})</>"),
                                    FText::AsNumber(DurationBackingCoefficient),
                                    FText::FromString(DurationBackingAttribute.GetName()));
    }

    if (IsPeriodic()) {
        return FText::Format(NSLOCTEXT("Mythic", "PeriodicCalc", "every <Val>{0}s</> for <Val>{1}s</>{2}"),
                             FText::AsNumber(Period), FText::AsNumber(static_cast<int32>(CalcDuration)),
                             ContextText);
    }
    return FText::Format(NSLOCTEXT("Mythic", "TimedCalc", "for <Val>{0}s</>{1}"),
                         FText::AsNumber(static_cast<int32>(CalcDuration)),
                         ContextText);
}

FText FMythicEffectDurationDisplayData::GetRichText(UAbilitySystemComponent *ASC, bool bShowContext) const {
    FText Dur = GetFormattedText(ASC, bShowContext);
    if (Dur.IsEmpty()) {
        return Dur;
    }
    return Dur;
}


FText FMythicEffectStackingDisplayData::GetFormattedText() const {
    if (!CanStack()) {
        return FText::GetEmpty();
    }
    if (StackLimitCount <= 0) {
        return NSLOCTEXT("Mythic", "StacksUnlim", "stacks infinitely");
    }
    return FText::Format(NSLOCTEXT("Mythic", "Stacks", "stacks {0}x"), FText::AsNumber(StackLimitCount));
}

FText FMythicEffectStackingDisplayData::GetRichText() const {
    FText St = GetFormattedText();
    if (St.IsEmpty()) {
        return St;
    }
    return FText::FromString(FString::Printf(TEXT("<img id=\"Stack\"/> <Stack>%s</>"), *St.ToString()));
}


FText FMythicEffectDisplayData::GetRichText() const {
    TArray<FString> Parts;

    for (const auto &Mod : Modifiers) {
        Parts.Add(Mod.GetRichText().ToString());
    }

    FString Result = FString::Join(Parts, TEXT(", "));

    FText Dur = Duration.GetRichText();
    if (!Dur.IsEmpty()) {
        Result += TEXT(" ") + Dur.ToString();
    }

    FText St = Stacking.GetRichText();
    if (!St.IsEmpty()) {
        Result += TEXT(" ") + St.ToString();
    }

    return FText::FromString(Result);
}

FText FMythicEffectDisplayData::GetRichText(UAbilitySystemComponent *ASC, bool bShowContext) const {
    TArray<FString> Parts;

    for (const auto &Mod : Modifiers) {
        Parts.Add(Mod.GetRichText(ASC, bShowContext).ToString());
    }

    FString Result = FString::Join(Parts, TEXT(", "));

    FText Dur = Duration.GetRichText(ASC, bShowContext);
    if (!Dur.IsEmpty()) {
        Result += TEXT(" ") + Dur.ToString();
    }

    FText St = Stacking.GetRichText();
    if (!St.IsEmpty()) {
        Result += TEXT(" ") + St.ToString();
    }

    return FText::FromString(Result);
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
struct FConsumableEffectView {
    const FConsumableEffectEntry &Entry;
    TConstArrayView<FMythicConsumableRoll> Rolls;

    float GetMagnitude(FGameplayTag Tag) const {
        const auto *Value = Entry.FindMagnitude(Tag, Rolls);
        return Value ? *Value : 0.f;
    }
};

FMythicEffectModifierDisplayData ParseModifier(
    const FGameplayModifierInfo &Modifier,
    const FConsumableEffectView &View) {
    FMythicEffectModifierDisplayData Data;
    Data.Attribute = Modifier.Attribute;
    Data.ModifierOp = Modifier.ModifierOp;

    Data.bIsPercentage = (Modifier.ModifierOp == EGameplayModOp::Multiplicitive ||
        Modifier.ModifierOp == EGameplayModOp::MultiplyAdditive ||
        Modifier.ModifierOp == EGameplayModOp::MultiplyCompound ||
        Modifier.ModifierOp == EGameplayModOp::Division);

    EGameplayEffectMagnitudeCalculation CalcType = Modifier.ModifierMagnitude.GetMagnitudeCalculationType();

    switch (CalcType) {
    case EGameplayEffectMagnitudeCalculation::ScalableFloat:
        Data.MagnitudeSource = EMythicMagnitudeSource::Static;
        Modifier.ModifierMagnitude.GetStaticMagnitudeIfPossible(View.Entry.EffectLevel, Data.Magnitude);
        break;

    case EGameplayEffectMagnitudeCalculation::SetByCaller: {
        Data.MagnitudeSource = EMythicMagnitudeSource::SetByCaller;
        const FSetByCallerFloat &SBC = Modifier.ModifierMagnitude.GetSetByCallerFloat();
        Data.SetByCallerTag = SBC.DataTag;
        Data.Magnitude = View.GetMagnitude(SBC.DataTag);
        break;
    }
    case EGameplayEffectMagnitudeCalculation::AttributeBased: {
        Data.MagnitudeSource = EMythicMagnitudeSource::AttributeBased;
        if (const FAttributeBasedFloat *ABF = GetAttributeBasedFloat(Modifier.ModifierMagnitude)) {
            Data.BackingAttribute = ABF->BackingAttribute.AttributeToCapture;
            Data.BackingCoefficient = ABF->Coefficient.GetValueAtLevel(View.Entry.EffectLevel);
        }
        break;
    }
    case EGameplayEffectMagnitudeCalculation::CustomCalculationClass:
        Data.MagnitudeSource = EMythicMagnitudeSource::Custom;
        break;
    }

    Data.bIsPositive = Data.bIsPercentage ? (Data.Magnitude >= 1.0f) : (Data.Magnitude >= 0.0f);
    if (Data.MagnitudeSource == EMythicMagnitudeSource::AttributeBased) {
        Data.bIsPositive = Data.BackingCoefficient >= 0.0f;
    }

    return Data;
}

FMythicEffectDurationDisplayData ParseDuration(const UGameplayEffect *GE, const FConsumableEffectView &View) {
    FMythicEffectDurationDisplayData Data;
    Data.DurationType = GE->DurationPolicy;
    Data.Period = GE->Period.GetValueAtLevel(View.Entry.EffectLevel);

    if (GE->DurationPolicy == EGameplayEffectDurationType::HasDuration) {
        EGameplayEffectMagnitudeCalculation CalcType = GE->DurationMagnitude.GetMagnitudeCalculationType();

        switch (CalcType) {
        case EGameplayEffectMagnitudeCalculation::ScalableFloat:
            Data.DurationSource = EMythicMagnitudeSource::Static;
            GE->DurationMagnitude.GetStaticMagnitudeIfPossible(View.Entry.EffectLevel, Data.Duration);
            break;
        case EGameplayEffectMagnitudeCalculation::SetByCaller: {
            Data.DurationSource = EMythicMagnitudeSource::SetByCaller;
            const FSetByCallerFloat &SBC = GE->DurationMagnitude.GetSetByCallerFloat();
            Data.Duration = View.GetMagnitude(SBC.DataTag);
            break;
        }
        case EGameplayEffectMagnitudeCalculation::AttributeBased: {
            Data.DurationSource = EMythicMagnitudeSource::AttributeBased;
            TArray<FGameplayEffectAttributeCaptureDefinition> CaptureDefs;
            GE->DurationMagnitude.GetAttributeCaptureDefinitions(CaptureDefs);
            if (CaptureDefs.Num() > 0) {
                Data.DurationBackingAttribute = CaptureDefs[0].AttributeToCapture;
            }
            break;
        }
        default:
            Data.DurationSource = EMythicMagnitudeSource::Custom;
            break;
        }
    }
    else if (GE->DurationPolicy == EGameplayEffectDurationType::Infinite) {
        Data.Duration = -1.0f;
    }

    return Data;
}

FMythicEffectStackingDisplayData ParseStacking(const UGameplayEffect *GE) {
    FMythicEffectStackingDisplayData Data;
    Data.StackingType = GE->GetStackingType();
    Data.StackLimitCount = GE->StackLimitCount;
    return Data;
}

FMythicEffectDisplayData DescribeConsumableEffect(const FConsumableEffectView &View) {
    const auto &Entry = View.Entry;
    FMythicEffectDisplayData Result;
    if (!Entry.GameplayEffectClass) {
        return Result;
    }

    const UGameplayEffect *GE = Entry.GameplayEffectClass.GetDefaultObject();

    if (!Entry.DisplayTextOverride.IsEmpty()) {
        return Result;
    }

    for (const FGameplayModifierInfo &Mod : GE->Modifiers) {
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

FMythicEffectDisplayData UConsumableEffectFragment::GetEffectDisplayData(TSubclassOf<UGameplayEffect> EffectClass) {
    FConsumableEffectEntry Entry;
    Entry.GameplayEffectClass = EffectClass;
    return GetEffectDisplayDataFromEntry(Entry);
}

FMythicEffectDisplayData UConsumableEffectFragment::GetPrimaryEffectDisplayData() const {
    const auto *Config = GetDefinitionConfig();
    if (!Config || Config->Effects.IsEmpty()) return {};
    return DescribeConsumableEffect({Config->Effects[0], Rolls});
}

TArray<FMythicEffectDisplayData> UConsumableEffectFragment::GetAllEffectDisplayData() const {
    TArray<FMythicEffectDisplayData> Result;
    if (const auto *Config = GetDefinitionConfig()) {
        Result.Reserve(Config->Effects.Num());
        for (const auto &Entry : Config->Effects) Result.Add(DescribeConsumableEffect({Entry, Rolls}));
    }
    return Result;
}

FText UConsumableEffectFragment::GetCombinedRichText() const {
    const auto *Config = GetDefinitionConfig();
    if (!Config) return FText::GetEmpty();
    auto *Owner = ParentItemInstance ? ParentItemInstance->GetInventoryOwner() : nullptr;
    auto *ASC = Owner ? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Owner) : nullptr;
    TArray<FText> Lines;
    Lines.Reserve(Config->Effects.Num());
    for (const auto &Entry : Config->Effects) {
        Lines.Add(Entry.DisplayTextOverride.IsEmpty()
            ? DescribeConsumableEffect({Entry, Rolls}).GetRichText(ASC)
            : Entry.DisplayTextOverride);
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
        const auto Problem = Effect.DurationPolicy != EGameplayEffectDurationType::HasDuration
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
