// Copyright Stellar Games. All Rights Reserved.

#include "MythicPlayerStatusViewModel.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicTagComponent.h"
#include "GameFramework/Actor.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Progression/Runes/MythicRuneDefinition.h"

void UMythicPlayerStatusViewModel::InitializeForASC(UMythicCombatComponent *InASC) {
    if (!InASC) {
        return;
    }
    Unbind();
    ASC = InASC;

    InASC->OnVitalRateChanged.AddUObject(this, &ThisClass::HandleVitalRateChanged);
    bProjectingVitals = true;
    ProjectVitals();

    SetInCombat(UMythicTagComponent::Has(InASC, GAS_STATE_INCOMBAT));
    SetExhausted(UMythicTagComponent::Has(InASC, GAS_STATE_EXHAUSTED));

    InASC->OnHealthSampleChanged.AddWeakLambda(this, [this](float Before, float After) {
        if (const auto *Component = ASC.Get()) MaxHealthV = Component->GetHealthSample().Maximum;
        CurHealth = After;
        SetHealthPercent(MaxHealthV > 0.f ? FMath::Clamp(After / MaxHealthV, 0.f, 1.f) : 0.f);
        // Lowering a maximum can clamp a full bar without a hit.
        const float Loss = FMath::Min(Before, MaxHealthV) - After;
        if (Loss > 0.f) OnHealthDamaged.Broadcast(Loss / FMath::Max(1.f, MaxHealthV), HealthPercent);
    });

    const FGameplayTag StatusTags[] = {GAS_STATE_INCOMBAT, GAS_STATE_EXHAUSTED};
    for (const FGameplayTag &Tag : StatusTags) {
        if (Tag.IsValid()) {
            UMythicTagComponent::OnHeld(*InASC, Tag).AddUObject(this, &UMythicPlayerStatusViewModel::HandleTagChanged);
        }
    }

    BuildStatusBadges(InASC);

    const AActor *OwnerActor = InASC->GetOwner();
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

void FMythicRuneBadgeEntry::SetWindow(double ServerStart, double ServerEnd, double Offset) {
    bTimed = ServerEnd > 0.0;
    StartTimeSeconds = bTimed ? ServerStart + Offset : 0.0;
    EndTimeSeconds = bTimed ? ServerEnd + Offset : 0.0;
}

float FMythicRuneBadgeEntry::ProgressAt(double LocalTime) const {
    if (!bTimed) return State == EMythicRuneHudState::Active ? 1.f : 0.f;
    const double Span = EndTimeSeconds - StartTimeSeconds;
    const float Remaining = Span > 0.0 ? static_cast<float>(FMath::Clamp((EndTimeSeconds - LocalTime) / Span, 0.0, 1.0)) : 0.f;
    return State == EMythicRuneHudState::Cooldown ? 1.f - Remaining : Remaining;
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
            Entry.BadgeStatus = Rune->BadgeStatus;
            Entry.SetWindow(Item.ServerStartTimeSeconds, Item.ServerEndTimeSeconds, Offset);
            Entry.Stacks = Item.Stacks;
        }
        RuneBadges.Sort([](const FMythicRuneBadgeEntry &A, const FMythicRuneBadgeEntry &B) { return A.SlotIndex < B.SlotIndex; });
    }
    UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(RuneBadges);
}

bool UMythicPlayerStatusViewModel::ShouldShowStatus(const FMythicStatusBadgeEntry &Status, int32 VisibleSlots) const {
    if (Status.BuildupFraction > 0.f) return true;
    return Status.bActive && !RuneBadges.ContainsByPredicate([&](const FMythicRuneBadgeEntry &Rune) {
        return Rune.State == EMythicRuneHudState::Active && Rune.SlotIndex < VisibleSlots
            && Rune.BadgeStatus.IsValid() && Rune.BadgeStatus == Status.StatusType;
    });
}

void UMythicPlayerStatusViewModel::BuildStatusBadges(UMythicCombatComponent *InASC) {
    StatusBadges.Reset();
    bProjectingBuildup = false;
    BadgeBoundTags.Reset();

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

    InASC->OnBuildupChanged.AddUObject(this, &ThisClass::RefreshBuildups, true);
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
        Entry.bActive = Definition->GrantedStateTag.IsValid() && UMythicTagComponent::Read(InASC).HasTagExact(Definition->GrantedStateTag);
        Entry.Meter = Definition->Meter;
        StatusBadges.Add(Entry);

        if (Definition->GrantedStateTag.IsValid()) {
            BadgeBoundTags.Add(Definition->GrantedStateTag);
            UMythicTagComponent::OnSources(*InASC, Definition->GrantedStateTag)
                 .AddUObject(this, &UMythicPlayerStatusViewModel::HandleBadgeTagChanged);
        }
    }
    RefreshBuildups(true);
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
    const auto *Body = UMythicLifeComponent::FindHealthComponent(Component->GetAvatarActor());
    const auto Stamina = Body ? Body->GetStaminaSample() : FMassAbilityResourceSample{};
    const auto Health = Component->GetHealthSample();
    const auto Shield = Component->GetShieldSample();
    bProjectingVitals = Health.PerSecond != 0.f || Stamina.PerSecond != 0.f || Shield.PerSecond != 0.f;
    const double Now = bProjectingVitals ? UMythicClockSubsystem::Now(*Component->GetWorld()) : 0.;
    CurHealth = Health.Read(Now);
    MaxHealthV = Health.Maximum;
    CurStamina = Stamina.Read(Now);
    MaxStaminaV = Stamina.Maximum;
    CurShield = Shield.Read(Now);
    MaxShieldV = Shield.Maximum;
    SetHealthPercent(MaxHealthV > 0.f ? FMath::Clamp(CurHealth / MaxHealthV, 0.f, 1.f) : 0.f);
    SetStaminaPercent(MaxStaminaV > 0.f ? FMath::Clamp(CurStamina / MaxStaminaV, 0.f, 1.f) : 0.f);
    SetShieldPercent(MaxShieldV > 0.f ? FMath::Clamp(CurShield / MaxShieldV, 0.f, 1.f) : 0.f);
    return bProjectingVitals;
}

bool UMythicPlayerStatusViewModel::ProjectBuildups() {
    if (!bProjectingBuildup) return false;
    RefreshBuildups(false);
    return bProjectingBuildup;
}

void UMythicPlayerStatusViewModel::RefreshBuildups(bool bIncludeEmpty) {
    const auto *Component = ASC.Get();
    const auto *Meters = Component ? Component->GetMeters() : nullptr;
    bProjectingBuildup = false;
    const auto *World = Component ? Component->GetWorld() : nullptr;
    const double Now = World ? UMythicClockSubsystem::Now(*World) : 0.;
    bool bChanged = bIncludeEmpty;
    for (auto &Entry : StatusBadges) {
        if (Entry.Meter >= EMythicStatusMeter::None || (!bIncludeEmpty && Entry.BuildupFraction <= 0.f)) continue;
        const auto Sample = Meters && World ? Meters->Samples[static_cast<int32>(Entry.Meter)] : FMassAbilityResourceSample{};
        const float Fraction = Sample.Maximum > 0.f ? Sample.Read(Now) / Sample.Maximum : 0.f;
        bChanged |= Fraction != Entry.BuildupFraction;
        bProjectingBuildup |= Fraction > 0.f && Sample.PerSecond < 0.f;
        Entry.BuildupFraction = Fraction;
    }
    if (bChanged) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(StatusBadges);
    }
}

void UMythicPlayerStatusViewModel::HandleBadgeTagChanged(const FGameplayTag Tag, int32 NewCount) {
    // A child such as stagger also changes the stun count. Show only the conditions actually granted.
    const bool bActive = NewCount > 0 && UMythicTagComponent::Read(ASC.Get()).HasTagExact(Tag);
    bool bChanged = false;
    for (FMythicStatusBadgeEntry &Entry : StatusBadges) {
        if (Entry.GrantedStateTag == Tag && Entry.bActive != bActive) {
            Entry.bActive = bActive;
            bChanged = true;
        }
    }
    if (bChanged) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(StatusBadges);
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
    UMythicCombatComponent *A = ASC.Get();
    if (!A) {
        return;
    }
    A->OnVitalRateChanged.RemoveAll(this);
    A->OnHealthSampleChanged.RemoveAll(this);

    const FGameplayTag StatusTags[] = {GAS_STATE_INCOMBAT, GAS_STATE_EXHAUSTED};
    for (const FGameplayTag &Tag : StatusTags) {
        if (Tag.IsValid()) {
            UMythicTagComponent::OnHeld(*A, Tag).RemoveAll(this);
        }
    }
    for (const FGameplayTag &Tag : BadgeBoundTags) {
        UMythicTagComponent::OnSources(*A, Tag).RemoveAll(this);
    }
    A->OnBuildupChanged.RemoveAll(this);
    BadgeBoundTags.Reset();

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
