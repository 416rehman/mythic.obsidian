#include "MythicAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Net/UnrealNetwork.h"
#include "UObject/UnrealType.h"
#include <cmath>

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

float FMythicVitalRate::Read(const UObject &Owner, float Current, float Maximum) const {
    if (PerSecond == 0.f) return Current;
    const auto *World = Owner.GetWorld();
    return World ? FMythicRateAttribute{Current, PerSecond}.Read(UMythicClockSubsystem::Now(*World) - WrittenAt, Maximum) : Current;
}

double FMythicVitalRate::SecondsUntilAffordabilityChanges(float Current, float Maximum, float Required) const {
    if (Required <= 0.f || Required > Maximum || !FMath::IsFinite(Required)) return 0.;
    if (PerSecond > 0.f && Current < Required) return (static_cast<double>(Required) - Current) / PerSecond;
    if (PerSecond < 0.f && Current >= Required) {
        // At equality the cost is still payable. The first lower value is the edge on a drain.
        return (static_cast<double>(std::nextafter(Required, 0.f)) - Current) / PerSecond;
    }
    return 0.;
}

void UMythicAttributeSet::OnRep_VitalRate() {
    if (auto *ASC = Cast<UMythicAbilitySystemComponent>(GetOwningAbilitySystemComponent())) ASC->OnVitalRateChanged.Broadcast();
}

void UMythicAttributeSet::VitalChanged(EMythicVital Vital, bool bSample, TOptional<float> PreviousMaximum) {
    if (auto *ASC = VitalOwner.Get()) ASC->RefreshVital(Vital, bSample, PreviousMaximum);
}

void UMythicAttributeSet::GetAttributes(TArray<FGameplayAttribute> &OutAttributes) const {
    this->GetAttributesFromSetClass(this->GetClass(), OutAttributes);
}

void UMythicAttributeSet::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    // Every DOREPLIFETIME in a derived set registers by FProperty::RepIndex, which the engine assigns lazily and
    // only from the replication path. A caller that reads lifetime props without going near that path - the
    // Gameplay Debugger does exactly this - finds every index still at 0, so the whole set collapses into one
    // entry, silently when the conditions agree and as an assert when they do not (#148).
    GetClass()->SetUpRuntimeReplicationData();

    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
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
    return Evaluated;
}

void UMythicAttributeSet::PreAttributeChange(
    const FGameplayAttribute &Attribute, float &NewValue) {
    Super::PreAttributeChange(Attribute, NewValue);

    NewValue = ClampCurrentValue(Attribute, NewValue, nullptr);
}

void UMythicAttributeSet::PreAttributeBaseChange(
    const FGameplayAttribute &Attribute, float &NewValue) const {
    Super::PreAttributeBaseChange(Attribute, NewValue);

    if (const FMythicBoundedAttributePair *Pair =
            FindBoundedPairByMaximum(Attribute)) {
        NewValue = SanitizeMaximum(*Pair, NewValue);
        return;
    }
    if (const FMythicBoundedAttributePair *Pair =
            FindBoundedPairByCurrent(Attribute)) {
        const float CurrentFloor = SanitizeFloor(Pair->CurrentFloor);
        if (!FMath::IsFinite(NewValue)) {
            NewValue = CurrentFloor;
        }
        else if (Pair->BaseOverflowPolicy
                 == EMythicAttributeBaseOverflowPolicy::Discard) {
            const float Maximum =
                FMath::Max(ReadEffectiveMaximum(*Pair), CurrentFloor);
            NewValue = FMath::Clamp(NewValue, CurrentFloor, Maximum);
        }
        else {
            NewValue = FMath::Max(NewValue, CurrentFloor);
        }
    }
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

    UAbilitySystemComponent *AbilitySystem =
        GetOwningAbilitySystemComponent();
    if (AbilitySystem && !AbilitySystem->IsOwnerActorAuthoritative()) {
        // The server owns this value, and the effect that raised its maximum
        // can arrive after it. Writing a clamp here would outlive that effect,
        // so only an aggregator re-evaluates the replicated base. Without one,
        // the server's clamped value arrives in the same bunch as the maximum.
        if (bMaximumChanged) {
            if (const FGameplayAttributeData *Data =
                    ResolveAttributeData(Pair.CurrentAttribute, *this)) {
                AbilitySystem->SetBaseAttributeValueFromReplication(
                    Pair.CurrentAttribute, *Data, *Data);
            }
        }
        return;
    }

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
        float BaseValue = AbilitySystem->GetNumericAttributeBase(
            Pair.CurrentAttribute);
        if (!FMath::IsFinite(BaseValue)) {
            BaseValue = CurrentFloor;
        }
        else if (Pair.BaseOverflowPolicy
                 == EMythicAttributeBaseOverflowPolicy::Discard) {
            BaseValue = FMath::Clamp(BaseValue, CurrentFloor, Maximum);
        }
        else {
            BaseValue = FMath::Max(BaseValue, CurrentFloor);
        }

        // Setting the authoritative base re-evaluates all active modifiers;
        // PreAttributeChange then clamps the effective value exactly once.
        AbilitySystem->SetNumericAttributeBase(
            Pair.CurrentAttribute, BaseValue);
    }
    else if (FGameplayAttributeData *Data =
                 ResolveAttributeData(Pair.CurrentAttribute, *this)) {
        if (Pair.BaseOverflowPolicy
            == EMythicAttributeBaseOverflowPolicy::Discard) {
            const float BaseValue = FMath::IsFinite(Data->GetBaseValue())
                ? FMath::Clamp(Data->GetBaseValue(), CurrentFloor,
                               Maximum)
                : CurrentFloor;
            Data->SetBaseValue(BaseValue);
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

    if (!bReconcilingBoundedAttributes) {
        if (const FMythicBoundedAttributePair *Pair =
                FindBoundedPairByMaximum(Attribute)) {
            TGuardValue<bool> ReentryGuard(
                bReconcilingBoundedAttributes, true);
            ReconcileBoundedAttribute(*Pair, true);
        }
    }

    if (const UMythicAbilitySystemComponent *MythicASC =
            Cast<UMythicAbilitySystemComponent>(GetOwningAbilitySystemComponent())) {
        MythicASC->NotifyAttributeChangedForPressure(Attribute);
    }

    this->OnAttributeChanged.Broadcast(Attribute, OldValue, NewValue);
}
