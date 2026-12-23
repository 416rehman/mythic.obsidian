#include "MythicAttributeSet.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Combat/MythicCombatStats.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicStatComponent.h"
#include "GameplayEffect.h"
#include "MassAbilityStatSnapshot.h"
#include "UObject/UnrealType.h"

namespace {

FGameplayAttributeData *ResolveAttributeData(
    const FGameplayAttribute &Attribute, UAttributeSet &AttributeSet) {
    const FStructProperty *StructProperty =
        CastField<FStructProperty>(Attribute.GetUProperty());
    return StructProperty
        && StructProperty->Struct == FGameplayAttributeData::StaticStruct()
        ? StructProperty->ContainerPtrToValuePtr<FGameplayAttributeData>(
              &AttributeSet)
        : nullptr;
}

} // namespace

void UMythicAttributeSet::VitalChanged(EMythicVital Vital, bool bSample, TOptional<float> PreviousMaximum) {
    if (auto *System = Combat.Get()) System->RefreshVital(Vital, bSample, PreviousMaximum);
}

void UMythicAttributeSet::WriteBase(const FGameplayAttribute &Attribute, float Value) {
    if (ensureMsgf(Combat.IsValid(), TEXT("%s belongs to no character"), *GetName())) Combat->SetNumericAttributeBase(Attribute, Value);
}

void UMythicAttributeSet::GetAttributes(TArray<FGameplayAttribute> &OutAttributes) const {
    this->GetAttributesFromSetClass(this->GetClass(), OutAttributes);
}

TConstArrayView<FMythicBoundedAttributePair>
UMythicAttributeSet::GetBoundedAttributePairs() const {
    return {};
}

TConstArrayView<FGameplayAttribute>
UMythicAttributeSet::GetStateAttributes() const {
    return {};
}

bool UMythicAttributeSet::IsStateAttribute(
    const FGameplayAttribute &Attribute) const {
    return FindBoundedPairByCurrent(Attribute) != nullptr
        || GetStateAttributes().Contains(Attribute);
}

const FMythicBoundedAttributePair *
UMythicAttributeSet::FindBoundedPairByCurrent(
    const FGameplayAttribute &Attribute) const {
    for (const FMythicBoundedAttributePair &Pair :
         GetBoundedAttributePairs()) {
        if (Pair.CurrentAttribute == Attribute) {
            return &Pair;
        }
    }
    return nullptr;
}

const FMythicBoundedAttributePair *
UMythicAttributeSet::FindBoundedPairByMaximum(
    const FGameplayAttribute &Attribute) const {
    for (const FMythicBoundedAttributePair &Pair :
         GetBoundedAttributePairs()) {
        if (Pair.MaximumAttribute == Attribute) {
            return &Pair;
        }
    }
    return nullptr;
}

float UMythicAttributeSet::SanitizeFloor(const float Floor) {
    return FMath::IsFinite(Floor) ? Floor : 0.0f;
}

float UMythicAttributeSet::SanitizeMaximum(
    const FMythicBoundedAttributePair &Pair, const float Value) {
    const float MaximumFloor = SanitizeFloor(Pair.MaximumFloor);
    return FMath::IsFinite(Value)
        ? FMath::Max(Value, MaximumFloor)
        : MaximumFloor;
}

float UMythicAttributeSet::ReadEffectiveMaximum(
    const FMythicBoundedAttributePair &Pair) const {
    return SanitizeMaximum(
        Pair, Pair.MaximumAttribute.GetNumericValue(this));
}

float UMythicAttributeSet::ApplyClampRule(
    const float Value, const float Clamped, const TCHAR *Reason,
    FName *OutReason) {
    const bool bBothNaN = FMath::IsNaN(Value) && FMath::IsNaN(Clamped);
    if (OutReason && Clamped != Value && !bBothNaN) {
        *OutReason = FName(Reason);
    }
    return Clamped;
}

float UMythicAttributeSet::ClampCurrentValue(
    const FGameplayAttribute &Attribute, const float Evaluated,
    FName *OutReason) const {
    if (OutReason) {
        *OutReason = NAME_None;
    }

    if (const FMythicBoundedAttributePair *Pair =
            FindBoundedPairByMaximum(Attribute)) {
        const float MaximumFloor = SanitizeFloor(Pair->MaximumFloor);
        if (!FMath::IsFinite(Evaluated)) {
            return ApplyClampRule(Evaluated, MaximumFloor, TEXT("not finite"),
                                  OutReason);
        }
        return ApplyClampRule(Evaluated, SanitizeMaximum(*Pair, Evaluated),
                              MaximumFloor == 0.0f ? TEXT("non-negative")
                                                   : TEXT("floor"),
                              OutReason);
    }
    if (const FMythicBoundedAttributePair *Pair =
            FindBoundedPairByCurrent(Attribute)) {
        const float CurrentFloor = SanitizeFloor(Pair->CurrentFloor);
        const float Maximum =
            FMath::Max(ReadEffectiveMaximum(*Pair), CurrentFloor);
        if (!FMath::IsFinite(Evaluated)) {
            return ApplyClampRule(Evaluated, CurrentFloor, TEXT("not finite"),
                                  OutReason);
        }
        const float Clamped =
            FMath::Clamp(Evaluated, CurrentFloor, Maximum);
        if (Evaluated > Maximum) {
            if (OutReason) {
                *OutReason = FName(*FString::Printf(
                    TEXT("max %s"), *Pair->MaximumAttribute.GetName()));
            }
            return Clamped;
        }
        return ApplyClampRule(Evaluated, Clamped,
                              CurrentFloor == 0.0f ? TEXT("non-negative")
                                                   : TEXT("floor"),
                              OutReason);
    }
    const auto Limits = GetFixedLimits(Attribute);
    if (!Limits.Reason) return Evaluated;
    const auto *Reason = Limits.NonFiniteFallback && !FMath::IsFinite(Evaluated) ? TEXT("not finite") : Limits.Reason;
    return ApplyClampRule(Evaluated, Limits.Clamp(Evaluated), Reason, OutReason);
}

TSharedPtr<const UE::MassAbilities::FStatSnapshot> UMythicAttributeSet::CaptureCombatStat(
        UMythicCombatComponent &System, const FGameplayAttribute &Attribute) {
    if (const auto Stats = System.GetStats()) {
        const auto *Rule = Stats->Find(Attribute);
        return Rule ? *Rule : nullptr;
    }
    // The server sends the finished number without the changes behind it.
    if (!System.HasAttributeSetForAttribute(Attribute)) return {};
    return MakeShared<UE::MassAbilities::FStatSnapshot>(UMythicStatComponent::Read(&System, Attribute));
}

bool UMythicAttributeSet::ReadCombatStat(UMythicCombatComponent &System, const FGameplayAttribute &Attribute,
        const FGameplayTagContainer &Source, const FGameplayTagContainer &Target, float &Out, const float *Base) {
    const auto Rules = CaptureCombatStat(System, Attribute);
    return Rules && Rules->Evaluate(Source, Target, Out, Base);
}

void UMythicAttributeSet::PreAttributeChange(
    const FGameplayAttribute &Attribute, float &NewValue) {
    Super::PreAttributeChange(Attribute, NewValue);
    if (const auto *System = Combat.Get(); System && System->Stats) {
        if (const auto &Rule = System->Stats->Compile(Attribute)) Rule->Evaluate({}, {}, NewValue);
    }

    NewValue = ClampCurrentValue(Attribute, NewValue, nullptr);
}

float UMythicAttributeSet::ClampBaseValue(const FMythicBoundedAttributePair &Pair, float Value, float EffectiveMaximum) {
    const float Floor = SanitizeFloor(Pair.CurrentFloor);
    if (!FMath::IsFinite(Value)) return Floor;
    if (Pair.BaseOverflowPolicy == EMythicAttributeBaseOverflowPolicy::Preserve) return FMath::Max(Value, Floor);
    const float Maximum = FMath::Max(SanitizeMaximum(Pair, EffectiveMaximum), Floor);
    return FMath::Clamp(Value, Floor, Maximum);
}

void UMythicAttributeSet::PreAttributeBaseChange(
    const FGameplayAttribute &Attribute, float &NewValue) const {
    Super::PreAttributeBaseChange(Attribute, NewValue);
    NewValue = ClampBase(Attribute, NewValue);
    if (const auto *System = Combat.Get(); System && System->Stats) NewValue = System->Stats->AcceptBase(Attribute, NewValue);
}

float UMythicAttributeSet::GetHighestValue(const FGameplayAttribute &Attribute) {
    const auto *Class = Attribute.GetAttributeSetClass();
    const auto *Set = Class ? Cast<UMythicAttributeSet>(Class->GetDefaultObject()) : nullptr;
    return Set ? Set->GetFixedLimits(Attribute).Maximum : MAX_flt;
}

float UMythicAttributeSet::ClampBase(const FGameplayAttribute &Attribute, float Value) const {
    if (const auto *Pair = FindBoundedPairByMaximum(Attribute)) return SanitizeMaximum(*Pair, Value);
    if (const auto *Pair = FindBoundedPairByCurrent(Attribute)) {
        const float Maximum = Pair->BaseOverflowPolicy == EMythicAttributeBaseOverflowPolicy::Discard
            ? Pair->MaximumAttribute.GetNumericValue(this) : 0.f;
        return ClampBaseValue(*Pair, Value, Maximum);
    }
    const auto Limits = GetFixedLimits(Attribute);
    return Limits.bClampBase ? Limits.Clamp(Value) : Value;
}

void UMythicAttributeSet::ReconcileBoundedAttribute(
    const FMythicBoundedAttributePair &Pair,
    const bool bMaximumChanged) {
    if (!Pair.CurrentAttribute.IsValid()
        || !Pair.MaximumAttribute.IsValid()
        || Pair.CurrentAttribute == Pair.MaximumAttribute) {
        ensureMsgf(false,
                   TEXT("%s has an invalid bounded attribute pair."),
                   *GetClass()->GetPathName());
        return;
    }

    auto *AbilitySystem = Combat.Get();
    // Only the server works out stats.
    if (AbilitySystem && !AbilitySystem->IsOwnerActorAuthoritative()) return;

    const float CurrentFloor = SanitizeFloor(Pair.CurrentFloor);
    const float Maximum =
        FMath::Max(ReadEffectiveMaximum(Pair), CurrentFloor);
    const float Current = Pair.CurrentAttribute.GetNumericValue(this);
    const bool bCurrentInvalid = !FMath::IsFinite(Current)
        || Current < CurrentFloor - KINDA_SMALL_NUMBER
        || Current > Maximum + KINDA_SMALL_NUMBER;
    const bool bMustReevaluateDerivedCap = bMaximumChanged
        && Pair.BaseOverflowPolicy
               == EMythicAttributeBaseOverflowPolicy::Preserve;
    if (!bCurrentInvalid && !bMustReevaluateDerivedCap) {
        return;
    }

    if (AbilitySystem) {
        // Write the base again so live effects are counted against the new maximum.
        const float Base = AbilitySystem->GetNumericAttributeBase(Pair.CurrentAttribute);
        AbilitySystem->SetNumericAttributeBase(Pair.CurrentAttribute, ClampBaseValue(Pair, Base, Maximum));
    }
    else if (FGameplayAttributeData *Data =
                 ResolveAttributeData(Pair.CurrentAttribute, *this)) {
        if (Pair.BaseOverflowPolicy
            == EMythicAttributeBaseOverflowPolicy::Discard) {
            Data->SetBaseValue(ClampBaseValue(Pair, Data->GetBaseValue(), Maximum));
        }
        const float LocalValue = FMath::IsFinite(Current)
            ? FMath::Clamp(Current, CurrentFloor, Maximum)
            : CurrentFloor;
        Data->SetCurrentValue(LocalValue);
    }

    ensureMsgf(
        Pair.CurrentAttribute.GetNumericValue(this)
            <= Maximum + KINDA_SMALL_NUMBER,
        TEXT("%s failed to cap %s to %s (%g > %g)."),
        *GetClass()->GetPathName(),
        *Pair.CurrentAttribute.GetName(),
        *Pair.MaximumAttribute.GetName(),
        Pair.CurrentAttribute.GetNumericValue(this), Maximum);
}

void UMythicAttributeSet::ReconcileAllBoundedAttributes() {
    if (bReconcilingBoundedAttributes) {
        return;
    }

    TGuardValue<bool> ReentryGuard(bReconcilingBoundedAttributes, true);
    for (const FMythicBoundedAttributePair &Pair : GetBoundedAttributePairs()) {
        ReconcileBoundedAttribute(Pair, false);
    }
}

void UMythicAttributeSet::InitFromMetaDataTable(
    const UDataTable *DataTable) {
    Super::InitFromMetaDataTable(DataTable);
    ReconcileAllBoundedAttributes();
}

void UMythicAttributeSet::PostAttributeChange(const FGameplayAttribute &Attribute, float OldValue, float NewValue) {
    Super::PostAttributeChange(Attribute, OldValue, NewValue);
    auto *System = Combat.Get();
    // Everything below can tell a listener that reads this stat.
    if (System && System->Stats) System->PublishStat(Attribute, NewValue);

    if (!bReconcilingBoundedAttributes) {
        if (const FMythicBoundedAttributePair *Pair =
                FindBoundedPairByMaximum(Attribute)) {
            TGuardValue<bool> ReentryGuard(
                bReconcilingBoundedAttributes, true);
            ReconcileBoundedAttribute(*Pair, true);
        }
    }

    if (!System) return;
    System->NotifyAttributeChangedForPressure(Attribute);
    if (System->Stats) System->RefreshDerivedStats(&Attribute);
}
