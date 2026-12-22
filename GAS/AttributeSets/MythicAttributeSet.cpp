#include "MythicAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Combat/MythicCombatStats.h"
#include "GAS/MythicEffectProjection.h"
#include "GameplayEffect.h"
#include "GameplayEffectAggregator.h"
#include "MassAbilityStatSnapshot.h"
#include "Net/UnrealNetwork.h"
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

/** Capturing a stat makes the engine track it, so look for an effect that changes it first. */
bool HasEngineModifier(const UAbilitySystemComponent &System, const FGameplayAttribute &Attribute) {
    for (const auto &Effect : &System.GetActiveGameplayEffects()) {
        if (!Effect.Spec.Def || Effect.Spec.GetPeriod() > UGameplayEffect::NO_PERIOD) continue;
        if (Effect.Spec.Def->Modifiers.ContainsByPredicate([&](const auto &Mod) { return Mod.Attribute == Attribute; })) return true;
    }
    return false;
}

} // namespace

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
    const auto Limits = GetFixedLimits(Attribute);
    if (!Limits.Reason) return Evaluated;
    const auto *Reason = Limits.NonFiniteFallback && !FMath::IsFinite(Evaluated) ? TEXT("not finite") : Limits.Reason;
    return ApplyClampRule(Evaluated, Limits.Clamp(Evaluated), Reason, OutReason);
}

TSharedPtr<const UE::MassAbilities::FStatSnapshot> UMythicAttributeSet::CaptureCombatStat(
        UAbilitySystemComponent &System, const FGameplayAttribute &Attribute) {
    if (!Attribute.IsValid()) return {};
    if (!System.IsOwnerActorAuthoritative()) {
        // The server sends the finished number without the changes behind it.
        if (!System.HasAttributeSetForAttribute(Attribute)) return {};
        return MakeShared<UE::MassAbilities::FStatSnapshot>(System.GetNumericAttribute(Attribute));
    }
    if (const auto Stats = UMythicAbilitySystemComponent::PlayerStats(System)) {
        if (const auto *Rule = Stats->Find(Attribute)) return *Rule;
    }
    const UMythicAttributeSet *Owner = nullptr;
    const UClass *Type = Attribute.GetAttributeSetClass();
    for (const UAttributeSet *Set : System.GetSpawnedAttributes()) {
        if (Set && Set->IsA(Type)) {
            Owner = Cast<UMythicAttributeSet>(Set);
            break;
        }
    }
    // Batch updates can change a rule before Unreal broadcasts the new attribute value.
    const bool bReuse = Owner && !FScopedAggregatorOnDirtyBatch::GlobalBatchCount;
    if (bReuse) {
        if (const auto *Saved = Owner->CombatStats.Find(Attribute)) return *Saved;
    }
    if (!Owner && !System.HasAttributeSetForAttribute(Attribute)) return {};
    auto Result = ImportCombatStat(System, Attribute);
    if (bReuse && Result) Owner->CombatStats.Add(Attribute, Result);
    return Result;
}

TSharedPtr<const UE::MassAbilities::FStatSnapshot> UMythicAttributeSet::ImportCombatStat(
        UAbilitySystemComponent &System, const FGameplayAttribute &Attribute) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ImportStat);
    const auto *Character = Cast<UMythicAbilitySystemComponent>(&System);
    const auto *Stats = Character ? Character->Stats.Get() : nullptr;
    const auto *Own = Stats ? Stats->FindBase(Attribute) : nullptr;
    const float Base = Own ? Own->WithGear : System.GetNumericAttributeBase(Attribute);
    if (!FMath::IsFinite(Base)) return {};
    auto Result = MakeShared<UE::MassAbilities::FStatSnapshot>(Base);
    if (Stats && !Stats->AddTerms(Attribute, *Result)) return {};
    if (!HasEngineModifier(System, Attribute)) return Result;

    // Gathering updates qualification flags. Use a temporary copy so a nested cast cannot change an outer hit.
    FGameplayEffectAttributeCaptureSpec Spec(FGameplayEffectAttributeCaptureDefinition(
        Attribute, EGameplayEffectAttributeCaptureSource::Source, true));
    System.CaptureAttributeForGameplayEffect(Spec);
    TMap<EGameplayModEvaluationChannel, const TArray<FAggregatorMod> *> Channels;
    if (!Spec.AttemptGatherAttributeMods({}, Channels)) return {};

    const auto Condition = [](const FGameplayTagRequirements *Rules) {
        return Rules && !Rules->IsEmpty() ? MythicEffectTranslation::RequirementQuery(*Rules) : FGameplayTagQuery{};
    };
    Channels.KeySort([](auto A, auto B) { return A < B; });
    for (const auto &Channel : Channels) {
        for (int32 Op = 0; Op < EGameplayModOp::Max; ++Op) {
            for (const auto &Mod : Channel.Value[Op]) {
                // A recipient can satisfy a rule that was inactive on the caster.
                if (Mod.IsPredicted) continue;
                if (!Result->Add(uint8(Channel.Key), UE::MassAbilities::EModifierOp(Op), Mod.EvaluatedMagnitude,
                        Condition(Mod.SourceTagReqs), Condition(Mod.TargetTagReqs))) return {};
            }
        }
    }
    return Result;
}

bool UMythicAttributeSet::ReadCombatStat(UAbilitySystemComponent &System, const FGameplayAttribute &Attribute,
        const FGameplayTagContainer &Source, const FGameplayTagContainer &Target, float &Out, const float *Base) {
    const auto Rules = CaptureCombatStat(System, Attribute);
    return Rules && Rules->Evaluate(Source, Target, Out, Base);
}

void UMythicAttributeSet::PreAttributeChange(
    const FGameplayAttribute &Attribute, float &NewValue) {
    Super::PreAttributeChange(Attribute, NewValue);
    // A conditional modifier can change without changing the owner's displayed number.
    CombatStats.Remove(Attribute);
    // Stat previews can evaluate an attribute set without a character.
    const auto *Owner = Cast<AActor>(GetOuter()) ? GetOwningAbilitySystemComponent() : nullptr;
    if (Owner && !Owner->IsOwnerActorAuthoritative()) {
        // The server's changes live on Mass, so a client cannot rebuild the number from its own effects.
        NewValue = Attribute.GetNumericValue(this);
        return;
    }
    if (auto *System = StatOwner.Get()) {
        auto &Entry = System->Stats->Values.FindOrAdd(Attribute);
        Entry.Rule = ImportCombatStat(*System, Attribute);
        if (Entry.Rule) Entry.Rule->Evaluate({}, {}, NewValue);
    }

    NewValue = ClampCurrentValue(Attribute, NewValue, nullptr);
}

void UMythicAttributeSet::PublishReplicated(const FGameplayAttribute &Attribute, const FGameplayAttributeData &New,
        const FGameplayAttributeData &Old) {
    FOnAttributeChangeData Change;
    Change.Attribute = Attribute;
    Change.OldValue = Old.GetCurrentValue();
    Change.NewValue = New.GetCurrentValue();
    OnAttributeChanged.Broadcast(Attribute, Change.OldValue, Change.NewValue);
    if (auto *System = GetOwningAbilitySystemComponent()) {
        System->GetGameplayAttributeValueChangeDelegate(Attribute).Broadcast(Change);
    }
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
    if (const auto *System = StatOwner.Get()) NewValue = System->Stats->AcceptBase(Attribute, NewValue);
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

    UAbilitySystemComponent *AbilitySystem =
        GetOwningAbilitySystemComponent();
    // The server's clamped value arrives in the same bunch as the maximum.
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
        // Reapply the base so GAS evaluates active modifiers against the new maximum.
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
    CombatStats.Reset();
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
    if (auto *System = StatOwner.Get()) System->RefreshDerivedStats(&Attribute);
}
