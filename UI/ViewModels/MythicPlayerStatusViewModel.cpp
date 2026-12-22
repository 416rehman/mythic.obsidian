// Copyright Stellar Games. All Rights Reserved.

#include "MythicPlayerStatusViewModel.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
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

    if (const auto *Life = InASC->GetSet<UMythicAttributeSet_Life>()) {
        Life->OnHealthSampleChanged.AddWeakLambda(this, [this](float Before, float After) {
            CurHealth = After;
            SetHealthPercent(MaxHealthV > 0.f ? FMath::Clamp(After / MaxHealthV, 0.f, 1.f) : 0.f);
            if (After < Before) OnHealthDamaged.Broadcast((Before - After) / FMath::Max(1.f, MaxHealthV), HealthPercent);
        });
    }
    InASC->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Life::GetMaxHealthAttribute()).AddUObject(this, &UMythicPlayerStatusViewModel::HandleAttributeChanged);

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
            Entry.BadgeStatus = Rune->BadgeStatus;
            Entry.StartTimeSeconds = Item.ServerStartTimeSeconds + Offset;
            Entry.EndTimeSeconds = Item.ServerEndTimeSeconds > 0.0 ? Item.ServerEndTimeSeconds + Offset : 0.0;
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

void UMythicPlayerStatusViewModel::BuildStatusBadges(UAbilitySystemComponent *InASC) {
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

    if (const auto *Defense = InASC->GetSet<UMythicAttributeSet_Defense>()) {
        Defense->OnBuildupChanged.AddUObject(this, &ThisClass::RefreshBuildups, true);
    }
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
        Entry.bActive = Definition->GrantedStateTag.IsValid() && InASC->GetOwnedGameplayTags().HasTagExact(Definition->GrantedStateTag);
        Entry.Meter = Definition->Meter;
        StatusBadges.Add(Entry);

        if (Definition->GrantedStateTag.IsValid()) {
            BadgeBoundTags.Add(Definition->GrantedStateTag);
            InASC->RegisterGameplayTagEvent(Definition->GrantedStateTag, EGameplayTagEventType::AnyCountChange)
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
    const auto *Life = Component->GetSet<UMythicAttributeSet_Life>();
    const auto *Body = UMythicLifeComponent::FindHealthComponent(Component->GetAvatarActor());
    const auto Stamina = Body ? Body->GetStaminaSample() : FMassAbilityResourceSample{};
    const auto *Defense = Component->GetSet<UMythicAttributeSet_Defense>();
    const auto Health = Life ? Life->GetHealthSample() : FMassAbilityResourceSample{};
    const auto Shield = Defense ? Defense->GetShieldSample() : FMassAbilityResourceSample{};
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
    const auto *Defense = Component ? Component->GetSet<UMythicAttributeSet_Defense>() : nullptr;
    const auto *Meters = Defense ? Defense->GetMeters() : nullptr;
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
    const bool bActive = NewCount > 0 && ASC.IsValid() && ASC->GetOwnedGameplayTags().HasTagExact(Tag);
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

void UMythicPlayerStatusViewModel::HandleAttributeChanged(const FOnAttributeChangeData &Data) {
    const FGameplayAttribute &A = Data.Attribute;
    if (A == UMythicAttributeSet_Life::GetMaxHealthAttribute()) {
        MaxHealthV = Data.NewValue;
        SetHealthPercent(MaxHealthV > 0.0f ? FMath::Clamp(CurHealth / MaxHealthV, 0.0f, 1.0f) : 0.0f);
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
    if (const auto *Life = A->GetSet<UMythicAttributeSet_Life>()) Life->OnHealthSampleChanged.RemoveAll(this);
    A->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Life::GetMaxHealthAttribute()).RemoveAll(this);

    const FGameplayTag StatusTags[] = {GAS_STATE_INCOMBAT, GAS_STATE_EXHAUSTED};
    for (const FGameplayTag &Tag : StatusTags) {
        if (Tag.IsValid()) {
            A->RegisterGameplayTagEvent(Tag, EGameplayTagEventType::NewOrRemoved).RemoveAll(this);
        }
    }
    for (const FGameplayTag &Tag : BadgeBoundTags) {
        A->RegisterGameplayTagEvent(Tag, EGameplayTagEventType::AnyCountChange).RemoveAll(this);
    }
    if (const auto *Defense = A->GetSet<UMythicAttributeSet_Defense>()) Defense->OnBuildupChanged.RemoveAll(this);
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
