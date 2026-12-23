#include "GAS/MythicTagComponent.h"

#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"
#include "Settings/MythicCombatSettings.h"

UMythicTagComponent::UMythicTagComponent() {
    SetIsReplicatedByDefault(true);
}

void UMythicTagComponent::OnRegister() {
    Super::OnRegister();
    System = GetOwner()->FindComponentByClass<UMythicCombatComponent>();
    if (System) System->CharacterTags = this;
}

UMythicTagComponent *UMythicTagComponent::Find(const UMythicCombatComponent *Character) {
    return Character ? Character->CharacterTags : nullptr;
}

UMythicTagComponent &UMythicTagComponent::Get(const UMythicCombatComponent &Character) {
    checkf(Character.CharacterTags, TEXT("%s needs a tag component beside its combat component"), *GetNameSafe(Character.GetOwner()));
    return *Character.CharacterTags;
}

const FGameplayTagContainer &UMythicTagComponent::Read(const UMythicCombatComponent *Character) {
    const auto *Component = Find(Character);
    return Component ? Component->Tags : FGameplayTagContainer::EmptyContainer;
}

int32 UMythicTagComponent::Count(const UMythicCombatComponent &Character, const FGameplayTag &Tag) {
    const auto *Component = Find(&Character);
    return Component ? Component->CountSources(Tag) : 0;
}

void UMythicTagComponent::Add(UMythicCombatComponent &Character, const FGameplayTagContainer &Added) {
    Get(Character).ChangeAll(Added, 1);
}

void UMythicTagComponent::Remove(UMythicCombatComponent &Character, const FGameplayTagContainer &Removed) {
    Get(Character).ChangeAll(Removed, -1);
}

void UMythicTagComponent::Set(UMythicCombatComponent &Character, const FGameplayTag &Tag, bool bHeld) {
    if (Tag.IsValid()) Get(Character).SetHeld(Tag, bHeld);
}

FOnGameplayEffectTagCountChanged &UMythicTagComponent::OnHeld(UMythicCombatComponent &Character, const FGameplayTag &Tag) {
    return Get(Character).Watch(Tag).Held;
}

FOnGameplayEffectTagCountChanged &UMythicTagComponent::OnSources(UMythicCombatComponent &Character, const FGameplayTag &Tag) {
    return Get(Character).Watch(Tag).Sources;
}

FOnGameplayEffectTagCountChanged &UMythicTagComponent::OnAny(UMythicCombatComponent &Character) {
    return Get(Character).AnyHeld;
}

UMythicTagComponent::FWatch &UMythicTagComponent::Watch(const FGameplayTag &Tag) {
    auto &Entry = Watches.FindOrAdd(Tag);
    if (!Entry) Entry = MakeShared<FWatch>();
    return *Entry;
}

int32 UMythicTagComponent::CountSources(const FGameplayTag &Tag) const {
    int32 Total = 0;
    for (const auto &Entry : Held) if (Entry.Tag.MatchesTag(Tag)) Total += Entry.Sources;
    return Total;
}

void UMythicTagComponent::ReadControl(const FGameplayTag &State, FMythicControlMagnitudes &Out) const {
    for (const auto &Entry : Held) {
        if (Entry.Tag.MatchesTag(State)) Out.AddFactor(Out.bBonus ? Entry.Bonus : Entry.Reduction);
    }
}

UMythicTagComponent::FChange UMythicTagComponent::Change(const FGameplayTag &Tag, int32 Delta) {
    int32 Index = Held.IndexOfByKey(Tag);
    if (Index == INDEX_NONE) {
        if (Delta <= 0) return {Tag};
        Index = Held.Add({Tag});
        Tags.AddTag(Tag);
    }
    auto &Entry = Held[Index];
    Delta = FMath::Max(Delta, -Entry.Sources);
    Entry.Sources += Delta;
    if (!Entry.Sources) {
        Held.RemoveAtSwap(Index, 1, EAllowShrinking::No);
        Tags.RemoveTag(Tag);
    }
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicTagComponent, Held, this);
    return {Tag, Delta};
}

void UMythicTagComponent::ChangeAll(const FGameplayTagContainer &Changed, int32 Delta) {
    TArray<FChange, TInlineAllocator<4>> Changes;
    for (const auto &Tag : Changed) {
        if (const auto Made = Change(Tag, Delta); Made.Delta) Changes.Add(Made);
    }
    Queue(Changes);
    Notify();
}

void UMythicTagComponent::ChangeStatus(const FGameplayTagContainer &Granted, int32 Delta, const FMythicVitalSchedule &Schedule,
        const FGameplayEffectSpec *Spec) {
    const auto *Amount = Spec ? Spec->SetByCallerTagMagnitudes.Find(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE) : nullptr;
    const auto &Settings = *GetDefault<UMythicCombatSettings>();
    TArray<FChange, TInlineAllocator<4>> Changes;
    for (const auto &Tag : Granted) {
        Changes.Add(Change(Tag, Delta));
        auto *Entry = Held.FindByKey(Tag);
        if (!Entry || (!Amount && Entry->Reduction < 0.f)) continue;
        FMythicControlMagnitudes Reduction{false, Settings.MaxControlReduction, Settings.MinControlMultiplier};
        FMythicControlMagnitudes Bonus{true, Settings.MaxControlReduction, Settings.MinControlMultiplier};
        if (Delta > 0) {
            Reduction.AddFactor(Entry->Reduction);
            Bonus.AddFactor(Entry->Bonus);
            if (Amount) {
                Reduction.Add(*Amount);
                Bonus.Add(*Amount);
            }
        } else {
            // A zero factor cannot be divided out. Fold the remaining groups in application order.
            Schedule.VisitStatuses(*System, [&](const FMythicTimedStatus &Group) {
                const auto &Active = *Group.Spec.Data;
                if (!Active.Def->GetGrantedTags().HasTagExact(Tag)) return;
                const float Strength = Active.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, false, -1.f);
                Reduction.Add(Strength);
                Bonus.Add(Strength);
            });
        }
        Entry->Reduction = Reduction.bAuthored ? Reduction.Combined : -1.f;
        Entry->Bonus = Bonus.bAuthored ? Bonus.Combined : -1.f;
        MARK_PROPERTY_DIRTY_FROM_NAME(UMythicTagComponent, Held, this);
    }
    Queue(Changes);
    Notify();
}

void UMythicTagComponent::SetHeld(const FGameplayTag &Tag, bool bHeld) {
    const auto *Entry = Held.FindByKey(Tag);
    const int32 Before = Entry ? Entry->Sources : 0;
    const int32 Next = bHeld ? 1 : 0;
    if (Before == Next) return;
    const auto Changed = Change(Tag, Next - Before);
    Queue(MakeArrayView(&Changed, 1));
    Notify();
}

void UMythicTagComponent::Queue(TConstArrayView<FChange> Changes) {
    for (const auto &[Tag, Watch] : Watches) {
        int32 Delta = 0;
        bool bChanged = false;
        for (const auto &Changed : Changes) {
            if (!Changed.Tag.MatchesTag(Tag)) continue;
            Delta += Changed.Delta;
            bChanged = true;
        }
        if (!bChanged) continue;
        const int32 Sources = CountSources(Tag);
        Notices.Add({Watch, Tag, Sources, (Sources > 0) != (Sources > Delta)});
    }
    for (const auto &Changed : Changes) {
        const auto *Entry = Held.FindByKey(Changed.Tag);
        const int32 Sources = Entry ? Entry->Sources : 0;
        if ((Sources > 0) != (Sources > Changed.Delta)) Notices.Add({nullptr, Changed.Tag, Sources, true});
    }
}

void UMythicTagComponent::Notify() {
    if (bNotifying) return;
    TGuardValue<bool> Guard(bNotifying, true);
    // A listener can change more tags and add to the list.
    for (int32 I = 0; I < Notices.Num(); ++I) {
        const auto Notice = Notices[I];
        if (!Notice.Watch) {
            AnyHeld.Broadcast(Notice.Tag, Notice.Sources);
            continue;
        }
        if (Notice.bHeldChanged) Notice.Watch->Held.Broadcast(Notice.Tag, Notice.Sources);
        Notice.Watch->Sources.Broadcast(Notice.Tag, Notice.Sources);
    }
    Notices.Reset();
}

void UMythicTagComponent::OnRep_Held(const TArray<FMythicHeldTag> &Previous) {
    TArray<FChange, TInlineAllocator<8>> Changes;
    for (const auto &Old : Previous) {
        if (!Held.FindByKey(Old.Tag)) Changes.Add({Old.Tag, -Old.Sources});
    }
    Tags.Reset();
    for (const auto &Entry : Held) {
        Tags.AddTag(Entry.Tag);
        const auto *Old = Previous.FindByKey(Entry.Tag);
        if (!Old || *Old != Entry) Changes.Add({Entry.Tag, Entry.Sources - (Old ? Old->Sources : 0)});
    }
    Queue(Changes);
    Notify();
}

void UMythicTagComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    Params.Condition = COND_OwnerOnly;
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicTagComponent, Held, Params);
}
