// Copyright Stellar Games. All Rights Reserved.

#include "MythicPlayerStatusViewModel.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/MythicTags_GAS.h"
#include "GameFramework/Actor.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Progression/Runes/MythicRuneDefinition.h"

void UMythicPlayerStatusViewModel::InitializeForASC(UAbilitySystemComponent *InASC) {
    if (!InASC) {
        return;
    }
    Unbind();
    ASC = InASC;

    if (auto *MythicASC = Cast<UMythicAbilitySystemComponent>(InASC)) {
        MythicASC->OnVitalRateChanged.AddUObject(this, &ThisClass::HandleVitalRateChanged);
    }
    bProjectingVitals = true;
    ProjectVitals();

    SetInCombat(InASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT));
    SetExhausted(InASC->HasMatchingGameplayTag(GAS_STATE_EXHAUSTED));

    InASC->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Life::GetHealthAttribute()).AddUObject(this, &UMythicPlayerStatusViewModel::HandleAttributeChanged);
    InASC->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Life::GetMaxHealthAttribute()).AddUObject(this, &UMythicPlayerStatusViewModel::HandleAttributeChanged);
    InASC->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Utility::GetCurrentStaminaAttribute()).AddUObject(this, &UMythicPlayerStatusViewModel::HandleAttributeChanged);
    InASC->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Utility::GetMaxStaminaAttribute()).AddUObject(this, &UMythicPlayerStatusViewModel::HandleAttributeChanged);
    InASC->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Defense::GetShieldAttribute()).AddUObject(this, &UMythicPlayerStatusViewModel::HandleAttributeChanged);
    InASC->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Defense::GetMaxShieldAttribute()).AddUObject(this, &UMythicPlayerStatusViewModel::HandleAttributeChanged);

    const FGameplayTag StatusTags[] = {GAS_STATE_INCOMBAT, GAS_STATE_EXHAUSTED};
    for (const FGameplayTag &Tag : StatusTags) {
        if (Tag.IsValid()) {
            InASC->RegisterGameplayTagEvent(Tag, EGameplayTagEventType::NewOrRemoved).AddUObject(this, &UMythicPlayerStatusViewModel::HandleTagChanged);
        }
    }

    BuildStatusBadges(InASC);

    const AActor *OwnerActor = InASC->GetOwnerActor();
    BindToRunes(OwnerActor ? OwnerActor->FindComponentByClass<UMythicRuneComponent>() : nullptr);
}

void UMythicPlayerStatusViewModel::BindToRunes(UMythicRuneComponent *InRunes) {
    UnbindRunes();
    Runes = InRunes;
    if (InRunes) {
        InRunes->OnRunesChanged.AddUniqueDynamic(this, &UMythicPlayerStatusViewModel::HandleRuneBadgesDirty);
        InRunes->OnRuneHudStateChanged.AddUniqueDynamic(this, &UMythicPlayerStatusViewModel::HandleRuneBadgesDirty);
    }
    RebuildRuneBadges();
}

void UMythicPlayerStatusViewModel::UnbindRunes() {
    if (UMythicRuneComponent *R = Runes.Get()) {
        R->OnRunesChanged.RemoveDynamic(this, &UMythicPlayerStatusViewModel::HandleRuneBadgesDirty);
        R->OnRuneHudStateChanged.RemoveDynamic(this, &UMythicPlayerStatusViewModel::HandleRuneBadgesDirty);
    }
    Runes = nullptr;
}

void UMythicPlayerStatusViewModel::HandleRuneBadgesDirty() {
    RebuildRuneBadges();
}

void UMythicPlayerStatusViewModel::RebuildRuneBadges() {
    RuneBadges.Reset();
    if (const UMythicRuneComponent *R = Runes.Get()) {
        const UWorld *World = R->GetWorld();
        // Server clocks land as local world seconds so the view compares against the clock it already ticks with.
        const double Offset = World ? World->GetTimeSeconds() - R->GetServerWorldTimeSeconds() : 0.0;
        for (const FMythicRuneHudStateItem &Item : R->GetRuneHudStates()) {
            if (Item.State == EMythicRuneHudState::Hidden) {
                continue;
            }
            const UMythicRuneDefinition *Rune = R->GetRuneInSlot(Item.SlotIndex);
            if (!Rune) {
                continue;
            }
            FMythicRuneBadgeEntry &Entry = RuneBadges.AddDefaulted_GetRef();
            Entry.SlotIndex = Item.SlotIndex;
            Entry.Icon = Rune->GetHudIconOrIcon();
            Entry.Name = Rune->Name;
            Entry.State = Item.State;
            Entry.StartTimeSeconds = Item.ServerStartTimeSeconds + Offset;
            Entry.EndTimeSeconds = Item.ServerEndTimeSeconds > 0.0 ? Item.ServerEndTimeSeconds + Offset : 0.0;
            Entry.Stacks = Item.Stacks;
        }
        RuneBadges.Sort([](const FMythicRuneBadgeEntry &A, const FMythicRuneBadgeEntry &B) { return A.SlotIndex < B.SlotIndex; });
    }
    UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(RuneBadges);
}

void UMythicPlayerStatusViewModel::BuildStatusBadges(UAbilitySystemComponent *InASC) {
    StatusBadges.Reset();
    bProjectingBuildup = false;
    BadgeBoundTags.Reset();
    BadgeBoundAttributes.Reset();

    const UWorld *World = InASC ? InASC->GetWorld() : nullptr;
    const UGameInstance *GameInstance = World ? World->GetGameInstance() : nullptr;
    const UMythicStatusRegistry *Registry = GameInstance ? GameInstance->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    if (!Registry) {
        return;
    }

    TArray<UMythicStatusEffectDefinition *> Definitions = Registry->GetAllStatuses();
    // The registry returns map order, which is not stable between runs, and a badge row must not reshuffle.
    Definitions.Sort([](const UMythicStatusEffectDefinition &A, const UMythicStatusEffectDefinition &B) {
        return A.StatusType.ToString() < B.StatusType.ToString();
    });

    const auto *Defense = InASC->GetSet<UMythicAttributeSet_Defense>();
    const double Now = UMythicClockSubsystem::Now(*World);
    const float Threshold = UMythicAttributeSet_Defense::ComputeBuildupThreshold(0.f);
    for (const UMythicStatusEffectDefinition *Definition : Definitions) {
        if (!Definition || !Definition->StatusType.IsValid()) {
            continue;
        }
        FMythicStatusBadgeEntry Entry;
        Entry.StatusType = Definition->StatusType;
        Entry.GrantedStateTag = Definition->GrantedStateTag;
        Entry.DisplayName = Definition->DisplayName;
        Entry.Description = Definition->Description;
        Entry.Icon = Definition->Icon;
        Entry.DisplayColor = Definition->DisplayColor;
        Entry.bActive = Definition->GrantedStateTag.IsValid() && InASC->HasMatchingGameplayTag(Definition->GrantedStateTag);
        if (Defense && Definition->BuildupAttribute.IsValid()) {
            Entry.BuildupIndex = Defense->GetBuildupAttributes().IndexOfByKey(Definition->BuildupAttribute);
            if (Threshold > 0.f) Entry.BuildupFraction = FMath::Min(1.f, Defense->ReadBuildupAt(Entry.BuildupIndex, Now) / Threshold);
            bProjectingBuildup |= Entry.BuildupFraction > 0.f;
        }
        StatusBadges.Add(Entry);

        if (Definition->GrantedStateTag.IsValid()) {
            BadgeBoundTags.Add(Definition->GrantedStateTag);
            InASC->RegisterGameplayTagEvent(Definition->GrantedStateTag, EGameplayTagEventType::NewOrRemoved)
                 .AddUObject(this, &UMythicPlayerStatusViewModel::HandleBadgeTagChanged);
        }
        if (Definition->BuildupAttribute.IsValid()) {
            BadgeBoundAttributes.Add(Definition->BuildupAttribute);
            InASC->GetGameplayAttributeValueChangeDelegate(Definition->BuildupAttribute)
                 .AddUObject(this, &UMythicPlayerStatusViewModel::HandleBadgeAttributeChanged);
        }
    }

    UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(StatusBadges);
}

void UMythicPlayerStatusViewModel::HandleVitalRateChanged() {
    if (bProjectingVitals) return;
    bProjectingVitals = true;
    OnVitalProjectionStarted.Broadcast();
}

bool UMythicPlayerStatusViewModel::ProjectVitals() {
    if (!bProjectingVitals) return false;
    const auto *Component = ASC.Get();
    if (!Component) return false;
    const auto *Life = Component->GetSet<UMythicAttributeSet_Life>();
    const auto *Utility = Component->GetSet<UMythicAttributeSet_Utility>();
    const auto *Defense = Component->GetSet<UMythicAttributeSet_Defense>();
    bProjectingVitals = (Life && Life->GetVitalRate().PerSecond != 0.f)
        || (Utility && Utility->GetVitalRate().PerSecond != 0.f)
        || (Defense && Defense->GetVitalRate().PerSecond != 0.f);
    CurHealth = Life ? Life->GetHealth() : 0.f;
    MaxHealthV = Life ? Life->GetMaxHealth() : 0.f;
    CurStamina = Utility ? Utility->GetCurrentStamina() : 0.f;
    MaxStaminaV = Utility ? Utility->GetMaxStamina() : 0.f;
    CurShield = Defense ? Defense->GetShield() : 0.f;
    MaxShieldV = Defense ? Defense->GetMaxShield() : 0.f;
    SetHealthPercent(MaxHealthV > 0.f ? FMath::Clamp(CurHealth / MaxHealthV, 0.f, 1.f) : 0.f);
    SetStaminaPercent(MaxStaminaV > 0.f ? FMath::Clamp(CurStamina / MaxStaminaV, 0.f, 1.f) : 0.f);
    SetShieldPercent(MaxShieldV > 0.f ? FMath::Clamp(CurShield / MaxShieldV, 0.f, 1.f) : 0.f);
    return bProjectingVitals;
}

bool UMythicPlayerStatusViewModel::ProjectBuildups() {
    if (!bProjectingBuildup || GetDefault<UMythicCombatSettings>()->StatusBuildupDecayPerSecond <= 0.f) return false;
    const auto *Component = ASC.Get();
    const auto *Defense = Component ? Component->GetSet<UMythicAttributeSet_Defense>() : nullptr;
    const float Threshold = UMythicAttributeSet_Defense::ComputeBuildupThreshold(0.f);
    if (!Defense || !Component->GetWorld() || Threshold <= 0.f) return false;
    const double Now = UMythicClockSubsystem::Now(*Component->GetWorld());
    bProjectingBuildup = false;
    bool bChanged = false;
    for (auto &Entry : StatusBadges) {
        if (Entry.BuildupIndex == INDEX_NONE || Entry.BuildupFraction <= 0.f) continue;
        const float Fraction = FMath::Min(1.f, Defense->ReadBuildupAt(Entry.BuildupIndex, Now) / Threshold);
        bChanged |= Fraction != Entry.BuildupFraction;
        bProjectingBuildup |= Fraction > 0.f;
        Entry.BuildupFraction = Fraction;
    }
    if (bChanged) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(StatusBadges);
    }
    return bProjectingBuildup;
}

void UMythicPlayerStatusViewModel::HandleBadgeTagChanged(const FGameplayTag Tag, int32 NewCount) {
    bool bChanged = false;
    for (FMythicStatusBadgeEntry &Entry : StatusBadges) {
        if (Entry.GrantedStateTag == Tag && Entry.bActive != (NewCount > 0)) {
            Entry.bActive = NewCount > 0;
            bChanged = true;
        }
    }
    if (bChanged) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(StatusBadges);
    }
}

void UMythicPlayerStatusViewModel::HandleBadgeAttributeChanged(const FOnAttributeChangeData &Data) {
    const int32 Index = UMythicAttributeSet_Defense::GetBuildupAttributes().IndexOfByKey(Data.Attribute);
    const float Threshold = UMythicAttributeSet_Defense::ComputeBuildupThreshold(0.f);
    if (Index == INDEX_NONE || Threshold <= 0.f) return;

    // GAS can publish the new raw sample before PostGameplayEffectExecute stamps its new deadline.
    const float Fraction = FMath::Clamp(Data.NewValue / Threshold, 0.f, 1.f);
    for (auto &Entry : StatusBadges) {
        if (Entry.BuildupIndex == Index) {
            bProjectingBuildup |= Fraction > 0.f;
            Entry.BuildupFraction = Fraction;
            UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(StatusBadges);
            return;
        }
    }
}

void UMythicPlayerStatusViewModel::HandleAttributeChanged(const FOnAttributeChangeData &Data) {
    const FGameplayAttribute &A = Data.Attribute;
    if (A == UMythicAttributeSet_Life::GetHealthAttribute()) {
        const float Old = CurHealth;
        CurHealth = Data.NewValue;
        SetHealthPercent(MaxHealthV > 0.0f ? FMath::Clamp(CurHealth / MaxHealthV, 0.0f, 1.0f) : 0.0f);
        if (Data.NewValue < Old) {
            OnHealthDamaged.Broadcast((Old - Data.NewValue) / FMath::Max(1.0f, MaxHealthV), HealthPercent);
        }
    }
    else if (A == UMythicAttributeSet_Life::GetMaxHealthAttribute()) {
        MaxHealthV = Data.NewValue;
        SetHealthPercent(MaxHealthV > 0.0f ? FMath::Clamp(CurHealth / MaxHealthV, 0.0f, 1.0f) : 0.0f);
    }
    else if (A == UMythicAttributeSet_Utility::GetCurrentStaminaAttribute()) {
        CurStamina = Data.NewValue;
        SetStaminaPercent(MaxStaminaV > 0.0f ? FMath::Clamp(CurStamina / MaxStaminaV, 0.0f, 1.0f) : 0.0f);
    }
    else if (A == UMythicAttributeSet_Utility::GetMaxStaminaAttribute()) {
        MaxStaminaV = Data.NewValue;
        SetStaminaPercent(MaxStaminaV > 0.0f ? FMath::Clamp(CurStamina / MaxStaminaV, 0.0f, 1.0f) : 0.0f);
    }
    else if (A == UMythicAttributeSet_Defense::GetShieldAttribute()) {
        CurShield = Data.NewValue;
        SetShieldPercent(MaxShieldV > 0.0f ? FMath::Clamp(CurShield / MaxShieldV, 0.0f, 1.0f) : 0.0f);
    }
    else if (A == UMythicAttributeSet_Defense::GetMaxShieldAttribute()) {
        MaxShieldV = Data.NewValue;
        SetShieldPercent(MaxShieldV > 0.0f ? FMath::Clamp(CurShield / MaxShieldV, 0.0f, 1.0f) : 0.0f);
    }
}

void UMythicPlayerStatusViewModel::HandleTagChanged(const FGameplayTag Tag, int32 NewCount) {
    const bool bOn = NewCount > 0;
    if (Tag == GAS_STATE_INCOMBAT) {
        SetInCombat(bOn);
    }
    else if (Tag == GAS_STATE_EXHAUSTED) {
        SetExhausted(bOn);
    }
}

void UMythicPlayerStatusViewModel::Unbind() {
    UnbindRunes();
    UAbilitySystemComponent *A = ASC.Get();
    if (!A) {
        return;
    }
    if (auto *MythicASC = Cast<UMythicAbilitySystemComponent>(A)) MythicASC->OnVitalRateChanged.RemoveAll(this);
    A->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Life::GetHealthAttribute()).RemoveAll(this);
    A->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Life::GetMaxHealthAttribute()).RemoveAll(this);
    A->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Utility::GetCurrentStaminaAttribute()).RemoveAll(this);
    A->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Utility::GetMaxStaminaAttribute()).RemoveAll(this);
    A->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Defense::GetShieldAttribute()).RemoveAll(this);
    A->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Defense::GetMaxShieldAttribute()).RemoveAll(this);

    const FGameplayTag StatusTags[] = {GAS_STATE_INCOMBAT, GAS_STATE_EXHAUSTED};
    for (const FGameplayTag &Tag : StatusTags) {
        if (Tag.IsValid()) {
            A->RegisterGameplayTagEvent(Tag, EGameplayTagEventType::NewOrRemoved).RemoveAll(this);
        }
    }
    for (const FGameplayTag &Tag : BadgeBoundTags) {
        A->RegisterGameplayTagEvent(Tag, EGameplayTagEventType::NewOrRemoved).RemoveAll(this);
    }
    for (const FGameplayAttribute &Attribute : BadgeBoundAttributes) {
        A->GetGameplayAttributeValueChangeDelegate(Attribute).RemoveAll(this);
    }
    BadgeBoundTags.Reset();
    BadgeBoundAttributes.Reset();

    ASC = nullptr;
}

void UMythicPlayerStatusViewModel::BeginDestroy() {
    Unbind();
    Super::BeginDestroy();
}

void UMythicPlayerStatusViewModel::SetHealthPercent(float V) {
    if (UE_MVVM_SET_PROPERTY_VALUE(HealthPercent, V)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(HealthPercent);
    }
}
void UMythicPlayerStatusViewModel::SetStaminaPercent(float V) {
    if (UE_MVVM_SET_PROPERTY_VALUE(StaminaPercent, V)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(StaminaPercent);
    }
}
void UMythicPlayerStatusViewModel::SetShieldPercent(float V) {
    if (UE_MVVM_SET_PROPERTY_VALUE(ShieldPercent, V)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(ShieldPercent);
    }
}
void UMythicPlayerStatusViewModel::SetInCombat(bool V) {
    if (UE_MVVM_SET_PROPERTY_VALUE(bInCombat, V)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(bInCombat);
    }
}
void UMythicPlayerStatusViewModel::SetExhausted(bool V) {
    if (UE_MVVM_SET_PROPERTY_VALUE(bExhausted, V)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(bExhausted);
    }
}
