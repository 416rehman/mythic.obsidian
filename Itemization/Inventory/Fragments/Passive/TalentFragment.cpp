
#include "TalentFragment.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/MythicLootSettings.h"
#include "System/MythicAssetManager.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicTags_GAS.h"

#if WITH_EDITOR
bool UTalentFragment::IsValidFragment(FText &OutErrorMessage) const {
    auto TalentDef = this->TalentBuildData.TalentPool;

    UTalentPool *Pool = TalentDef.LoadSynchronous();
    if (!Pool) {
        OutErrorMessage = FText::FromString("Invalid Talent Pool");
        return false;
    }

    for (const auto *Definition : Pool->TalentDefs) {
        if (!Definition || !Definition->HasSharedRules()) {
            OutErrorMessage = FText::FromString(FString::Printf(
                TEXT("Check the trigger event and status on each rule in %s."), *GetNameSafe(Definition)));
            return false;
        }
        if (!Definition->AbilityDef.IsValid(OutErrorMessage)) return false;
    }

    return Super::IsValidFragment(OutErrorMessage);
}
#endif
int32 UTalentFragment::ResolveTalentCount(int32 Rarity, const UMythicLootSettings *LootSettings) {
    if (Rarity < Legendary) return 0;
    if (LootSettings && LootSettings->TalentCountByRarity.IsValidIndex(Rarity)) {
        return FMath::Max(0, LootSettings->TalentCountByRarity[Rarity]);
    }
    return Rarity >= Mythic ? 2 : 1;
}

void UTalentFragment::ReconcileRarity(EItemRarity Rarity, TArray<FTalentSpec> &Powers) {
    if (Rarity < Legendary) {
        Powers.RemoveAll([](const FTalentSpec &Power) { return Power.IsIntrinsic(); });
    }
}

TArray<int32> UTalentFragment::SampleWithoutReplacement(const TArray<int32> &EligibleIndexes, int32 NumToPick, FRandomStream &Rng) {
    TArray<int32> Picked;
    const int32 ClampedQty = FMath::Clamp(NumToPick, 0, EligibleIndexes.Num());
    if (ClampedQty <= 0) {
        return Picked;
    }
    TArray<int32> Available = EligibleIndexes;
    Picked.Reserve(ClampedQty);
    for (int32 i = 0; i < ClampedQty && Available.Num() > 0; i++) {
        const int32 Pos = Rng.RandRange(0, Available.Num() - 1);
        Picked.Add(Available[Pos]);
        Available.RemoveAtSwap(Pos);
    }
    return Picked;
}

bool UTalentFragment::RollTalents(EItemRarity ItemRarity, const FGameplayTagContainer &TypeProbe, FRandomStream &Rng,
        TArray<FTalentSpec> &Out) const {
    ReconcileRarity(ItemRarity, Out);
    const int32 NumTalentsToRoll = ResolveTalentCount(ItemRarity, GetDefault<UMythicLootSettings>());
    if (NumTalentsToRoll <= 0) return true;
    auto *TalentPool = TalentBuildData.TalentPool.Get();
    if (!TalentPool) return false;
    TArray<int32> EligibleIndexes;
    EligibleIndexes.Reserve(TalentPool->TalentDefs.Num());
    for (int32 i = 0; i < TalentPool->TalentDefs.Num(); i++) {
        const UTalentDefinition *Def = TalentPool->TalentDefs[i];
        // A talent that grants nothing must not be eligible. Filtering it after the draw lets it consume a slot,
        // so an item silently ends up with fewer talents than its rarity promised.
        if (Def && Def->HasSharedRules() && IsTalentEligible(ItemRarity, Def->MinRarity)
            && IsTalentAllowedOnItem(Def->AllowedItemTypes, TypeProbe)) {
            EligibleIndexes.Add(i);
        }
    }

    const TArray<int32> PickedIndexes = SampleWithoutReplacement(EligibleIndexes, NumTalentsToRoll, Rng);

    for (int32 RandIdx : PickedIndexes) {
        Out.Emplace(*TalentPool->TalentDefs[RandIdx], Rng);
    }
    return true;
}

void UTalentFragment::OnInstanced(UMythicItemInstance *ItemInstance) {
    Super::OnInstanced(ItemInstance);
    const auto *Owner = ItemInstance ? ItemInstance->GetOwningActor() : nullptr;
    if (Owner && Owner->HasAuthority() && ItemInstance->GetItemDefinition()) {
        FGameplayTagContainer Probe;
        ItemInstance->GetTypeProbe(Probe);
        FRandomStream Random(GetTypeHash(ItemInstance->GetItemInstanceGuid()));
        if (RollTalents(ItemInstance->GetItemDefinition()->Rarity, Probe, Random, TalentRuntimeReplicatedData.RolledTalents)) {
            RefreshWornTalents();
        }
    }
}

void UTalentFragment::OnItemActivated(UMythicItemInstance *ItemInstance) {
    Super::OnItemActivated(ItemInstance);
    RefreshWornTalents();
}

void UTalentFragment::OnItemDeactivated(UMythicItemInstance *ItemInstance) {
    Super::OnItemDeactivated(ItemInstance);
    // The equipment transaction removes grants before detaching the old slot.
    ReconcileTalents(false);
}

bool UTalentFragment::CanBeStackedWith(const UItemFragment *Other) const {
    return false;
}

void UTalentFragment::ReconcileCombinations(const USocketsFragment &Sockets) {
    auto &Copies = TalentRuntimeReplicatedData.RolledTalents;
    const auto *Item = GetOwningItemInstance();
    if (!Item) return;
    // Keep unchanged counters, cooldowns and rolls when an unrelated socket changes.
    TArray<const FMythicSocketCombination *, TInlineAllocator<4>> Active;
    for (const auto &Recipe : Sockets.GetCombinations()) {
        if (Recipe.Effect && Recipe.Ingredients.Num() >= 2 && Recipe.Missing(Sockets) == 0) Active.Add(&Recipe);
    }
    Copies.RemoveAll([&](const FTalentSpec &Copy) {
        if (!Copy.bCombination) return false;
        const int32 Index = Active.IndexOfByPredicate([&Copy](const auto *Rule) {
            return Copy.TalentDef.Get() == Rule->Effect.Get();
        });
        if (Index == INDEX_NONE) return true;
        Active.RemoveAt(Index, 1, EAllowShrinking::No);
        return false;
    });
    for (const auto *Rule : Active) Copies.Add(Rule->Roll(Item->GetItemInstanceGuid()));
}

void UTalentFragment::ChangeSocketTalents(const USocketsFragment &Sockets, FGuid Well, TConstArrayView<FTalentSpec> Grants) {
    auto &Copies = TalentRuntimeReplicatedData.RolledTalents;
    if (Grants.IsEmpty() && Sockets.GetCombinations().IsEmpty() && !FTalentSpec::ContainsSocket(Copies, Well)) return;
    StopListening();
    Copies.RemoveAll([Well](const auto &Copy) { return Copy.SourceSocketGuid == Well; });
    for (const auto &Power : Grants) {
        auto &Added = Copies.Add_GetRef(Power);
        Added.SourceSocketGuid = Well;
        Added.bIsLocked = true;
    }
    ReconcileCombinations(Sockets);
    // Keep the original roll and event counters intact. Multiple displacers still silence only the first native power.
    if (auto *First = Copies.FindByPredicate([](const auto &Copy) { return Copy.IsIntrinsic(); })) {
        First->bSuppressed = Copies.ContainsByPredicate([](const auto &Copy) {
            return Copy.SourceSocketGuid.IsValid() && Copy.bDisplacesFirst;
        });
    }
    RefreshWornTalents();
}

void UTalentFragment::RefreshWornTalents() {
    const auto *Item = GetOwningItemInstance();
    if (Item) ReconcileTalents(Item->CanApplyWornEffects());
}

int32 UTalentFragment::CountListeners(const UMythicCombatComponent &Owner) const {
    return ListeningTo.Get() == &Owner ? Listeners.Num() : 0;
}

bool UTalentFragment::StoreDamage(float &Wound, TArray<FMythicTalentBurst> &Bursts) {
    bool bChanged = false;
    for (const auto &Listener : Listeners) {
        const auto &Definition = *Listener.Definition.Get();
        if (Wound <= 0.f || !Definition.Reservoir.IsValid()) continue;
        if (Listener.State->Absorb(Definition, Wound)) Bursts.Emplace(Definition);
        if (Listener.State->IsDirty() && Listener.State->Save(TalentRuntimeReplicatedData.RolledTalents[Listener.Index])) {
            Listener.State->Saved();
            bChanged = true;
        }
    }
    return bChanged;
}

bool UTalentFragment::CanArchiveTalents() const {
    return !Listeners.ContainsByPredicate([](const auto &Listener) {
        return !Listener.State.IsUnique() || Listener.State->IsDirty();
    });
}

void UTalentFragment::StopListening() {
    ++ListenerVersion;
    auto *ASC = ListeningTo.Get();
    ListeningTo.Reset();
    Listeners.Reset();
    if (ASC) {
        ASC->WornTalents.Remove(this);
        for (const auto &[Event, Handle] : Events) {
            UMythicEventComponent::On(*ASC, Event).Remove(Handle);
        }
    }
    Events.Reset();
}

void UTalentFragment::NotifyMeterChanged() {
    if (auto *Item = GetOwningItemInstance()) {
        if (auto *Inventory = Item->GetInventoryComponent()) Inventory->NotifyItemInstanceUpdated(Item->GetSlot(), false);
    }
}

void UTalentFragment::OnTalentEvent(const FMythicEventData *Payload, FGameplayTag Event, uint64 Version) {
    auto *ASC = ListeningTo.Get();
    if (!ASC || Version != ListenerVersion) return;
    const auto IsBound = [&] { return ListenerVersion == Version && ListeningTo.Get() == ASC; };
    for (int32 I = 0; I < Listeners.Num(); ++I) {
        const auto &Listener = Listeners[I];
        if (!Listener.State->ListensFor(Event)) continue;
        // A reaction can break or remove its own item during dispatch.
        const int32 Index = Listener.Index;
        const auto State = Listener.State;
        const auto InUse = [&](const UTalentDefinition *Power) {
            for (auto Weak : ASC->GetWornTalents()) {
                const auto *Fragment = Weak.Get();
                if (Fragment && Fragment->Listeners.ContainsByPredicate([Power](const auto &Other) {
                    return Other.Definition.Get() == Power || Other.State->Borrowed() == Power;
                })) return true;
            }
            return false;
        };
        State->Dispatch(*Listener.Definition.Get(), *ASC, Payload, Event, IsBound, InUse);
        if (!IsBound()) return;
        if (State->IsDirty() && State->Save(TalentRuntimeReplicatedData.RolledTalents[Index])) {
            State->Saved();
            if (Event == GAS_EVENT_KILL && Listener.Definition->Draw.KillsPerDraw) NotifyMeterChanged();
            if (!IsBound()) return;
        }
    }
}

void UTalentFragment::Listen(UMythicCombatComponent &Owner, FGuid ItemId) {
    if (bLoadingDefinitions) return;
    if (ListeningTo.Get() != &Owner) {
        StopListening();
        ListeningTo = &Owner;
    }
    const auto &Talents = TalentRuntimeReplicatedData.RolledTalents;
    const uint64 Version = ListenerVersion;
    TArray<FSoftObjectPath> Missing;
    for (int32 Index = 0; Index < Talents.Num(); ++Index) {
        const auto &Talent = Talents[Index];
        if (Talent.bSuppressed) continue;
        if (Listeners.ContainsByPredicate([Index](const auto &Listener) { return Listener.Index == Index; })) continue;
        auto *Definition = Talent.TalentDef.Get();
        if (!Definition) {
            if (!Talent.TalentDef.IsNull()) Missing.AddUnique(Talent.TalentDef.ToSoftObjectPath());
            continue;
        }
        auto State = MakeShared<FMythicTriggerState>();
        FGameplayTagContainer Probe;
        if (Definition->Draw.KillsPerDraw) GetOwningItemInstance()->GetTypeProbe(Probe);
        if (!State->Bind(*Definition, ItemId, Talent, Talents, &Probe)) {
            UE_LOG(Myth, Error, TEXT("Cannot restore talent %s on item %s."), *Definition->GetName(), *ItemId.ToString());
            continue;
        }
        Listeners.Add({Index, TStrongObjectPtr<UTalentDefinition>(Definition), MoveTemp(State)});
        Owner.WornTalents.AddUnique(this);
        const auto Subscribe = [&](FGameplayTag Tag) {
            if (!Events.Contains(Tag)) {
                Events.Add(Tag, UMythicEventComponent::On(Owner, Tag).AddUObject(
                    this, &UTalentFragment::OnTalentEvent, Tag, Version));
            }
        };
        for (const auto &Rule : Definition->Triggers) Subscribe(Rule.TriggerEvent);
        if (Definition->Draw.KillsPerDraw) {
            Subscribe(GAS_EVENT_KILL);
            for (const auto &Power : Definition->Draw.Choices) {
                for (const auto &Rule : Power->Triggers) Subscribe(Rule.TriggerEvent);
            }
        }
    }
    if (!Missing.IsEmpty()) {
        bLoadingDefinitions = true;
        UMythicAssetManager::LoadAsync(this, Missing, [this](const TArray<UObject *> &Loaded) {
            bLoadingDefinitions = false;
            if (!Loaded.Contains(nullptr)) RefreshWornTalents();
        });
    }
}

void UTalentFragment::ReconcileTalents(bool bWorn) {
    if (!bWorn) {
        StopListening();
        return;
    }
    if (TalentRuntimeReplicatedData.RolledTalents.IsEmpty()) return;
    auto *Item = GetOwningItemInstance();
    auto *Owner = Item ? Item->GetInventoryOwner() : nullptr;
    if (!Owner || !Owner->HasAuthority()) return;
    if (auto *ASC = UMythicCombatComponent::Find(Owner)) {
        Listen(*ASC, Item->GetItemInstanceGuid());
    }
}
