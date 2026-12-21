
#include "TalentFragment.h"
#include "GAS/Abilities/MythicGA_Triggered.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicLootSettings.h"
#include "System/MythicAssetManager.h"

#if WITH_EDITOR
bool UTalentFragment::IsValidFragment(FText &OutErrorMessage) const {
    auto TalentDef = this->TalentBuildData.TalentPool;

    UTalentPool *Pool = TalentDef.LoadSynchronous();
    if (!Pool) {
        OutErrorMessage = FText::FromString("Invalid Talent Pool");
        return false;
    }

    for (auto TDef : Pool->TalentDefs) {
        if (!TDef) {
            continue;
        }

        if (!TDef->HasAnyPayload()) {
            OutErrorMessage = FText::FromString(FString::Printf(
                TEXT("Talent '%s' does nothing: set AbilityDef.Ability."),
                *TDef->Name.ToString()));
            return false;
        }
        if (TDef->AbilityDef.Ability && !TDef->AbilityDef.IsValid(OutErrorMessage)) {
            return false;
        }

        if (const UMythicGameplayAbility *AbilityCDO =
                TDef->AbilityDef.Ability ? Cast<UMythicGameplayAbility>(TDef->AbilityDef.Ability->GetDefaultObject()) : nullptr) {
            if (AbilityCDO->GetActivationPolicy() != EMythicAbilityActivationPolicy::OnSpawn) {
                UE_LOG(Myth, Warning,
                       TEXT("UTalentFragment::IsValidFragment: talent ability '%s' ActivationPolicy is not OnSpawn — talents must be passive."),
                       *GetNameSafe(TDef->AbilityDef.Ability.Get()));
            }
        }
    }

    return Super::IsValidFragment(OutErrorMessage);
}
#endif
int32 UTalentFragment::ResolveTalentCount(int32 Rarity, const UMythicLootSettings *LootSettings) {
    if (LootSettings && LootSettings->TalentCountByRarity.IsValidIndex(Rarity)) {
        return LootSettings->TalentCountByRarity[Rarity];
    }
    if (Rarity >= Mythic) {
        return 2;
    }
    return Rarity >= Rare ? 1 : 0;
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
        if (Def && Def->HasAnyPayload() && IsTalentEligible(ItemRarity, Def->MinRarity)
            && IsTalentAllowedOnItem(Def->AllowedItemTypes, TypeProbe)) {
            EligibleIndexes.Add(i);
        }
    }

    const TArray<int32> PickedIndexes = SampleWithoutReplacement(EligibleIndexes, NumTalentsToRoll, Rng);

    for (int32 RandIdx : PickedIndexes) {
        auto *Selected = TalentPool->TalentDefs[RandIdx];
        Out.Emplace(Selected->AbilityDef, Selected, Rng);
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

FTalentSpec *UTalentFragment::FindTalent(FGameplayAbilitySpecHandle Handle) {
    const auto *Index = TalentRuntimeServerOnlyData.CustomAbilities.FindKey(Handle);
    auto &Talents = TalentRuntimeReplicatedData.RolledTalents;
    return Index && Talents.IsValidIndex(*Index) ? &Talents[*Index] : nullptr;
}

bool UTalentFragment::GetRolledAbilityValue(const FGameplayAbilitySpecHandle &Handle, const FGameplayTag &Parameter, float &OutValue) const {
    const auto *Talent = const_cast<UTalentFragment *>(this)->FindTalent(Handle);
    if (!Talent) return false;
    for (const auto &Roll : Talent->RolledAttributes) {
        if (Roll.Tag == Parameter) {
            OutValue = Roll.Value;
            return true;
        }
    }
    return false;
}

void UTalentFragment::RefreshWornTalents() {
    const auto *Item = GetOwningItemInstance();
    if (Item) ReconcileTalents(Item->CanApplyWornEffects());
}

int32 UTalentFragment::CountListeners(const UAbilitySystemComponent &Owner) const {
    return ListeningTo.Get() == &Owner ? Listeners.Num() : 0;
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
        for (const auto &[Event, Handle] : Events) {
            if (auto *Delegate = ASC->GenericGameplayEventCallbacks.Find(Event)) Delegate->Remove(Handle);
        }
    }
    Events.Reset();
    const auto Abilities = MoveTemp(TalentRuntimeServerOnlyData.CustomAbilities);
    if (ASC) {
        for (const auto &Pair : Abilities) ASC->ClearAbility(Pair.Value);
    }
}

void UTalentFragment::OnTalentEvent(const FGameplayEventData *Payload, FGameplayTag Event, uint64 Version) {
    auto *ASC = ListeningTo.Get();
    if (!ASC || Version != ListenerVersion) return;
    const auto IsBound = [&] { return ListenerVersion == Version && ListeningTo.Get() == ASC; };
    for (int32 I = 0; I < Listeners.Num(); ++I) {
        const auto &Listener = Listeners[I];
        const auto *Rules = CastChecked<UMythicGA_Triggered>(Listener.Definition->AbilityDef.Ability.GetDefaultObject());
        if (!Rules->Triggers.ContainsByPredicate([Event](const auto &Rule) { return Rule.TriggerEvent == Event; })) continue;
        // A reaction can break or remove its own item during dispatch.
        const int32 Index = Listener.Index;
        const auto State = Listener.State;
        State->Dispatch(*Rules, *ASC, Payload, Event, IsBound);
        if (!IsBound()) return;
        if (State->IsDirty() && State->Save(TalentRuntimeReplicatedData.RolledTalents[Index])) State->Saved();
    }
}

void UTalentFragment::Listen(UAbilitySystemComponent &Owner, FGuid ItemId) {
    if (bLoadingDefinitions) return;
    if (ListeningTo.Get() != &Owner) {
        StopListening();
        ListeningTo = &Owner;
    }
    auto &Talents = TalentRuntimeReplicatedData.RolledTalents;
    const uint64 Version = ListenerVersion;
    TArray<FSoftObjectPath> Missing;
    for (int32 Index = 0; Index < Talents.Num(); ++Index) {
        auto &Talent = Talents[Index];
        if (TalentRuntimeServerOnlyData.CustomAbilities.Contains(Index)
            || Listeners.ContainsByPredicate([Index](const auto &Listener) { return Listener.Index == Index; })) continue;
        auto *Definition = Talent.TalentDef.Get();
        if (!Definition) {
            if (!Talent.TalentDef.IsNull()) Missing.AddUnique(Talent.TalentDef.ToSoftObjectPath());
            continue;
        }
        const auto Ability = Definition->AbilityDef.Ability;
        if (!Ability) continue;
        const auto *Rules = Cast<UMythicGA_Triggered>(Ability.GetDefaultObject());
        if (!Rules || Rules->Triggers.ContainsByPredicate([](const auto &Rule) { return !Rule.CanApplyToMass(); })) {
            FGameplayAbilitySpec Grant(Ability, 1, INDEX_NONE, this);
            TalentRuntimeServerOnlyData.CustomAbilities.Add(Index, Grant.Handle);
            const auto Handle = Owner.GiveAbility(Grant);
            if (Version != ListenerVersion) return;
            if (!Handle.IsValid()) {
                TalentRuntimeServerOnlyData.CustomAbilities.Remove(Index);
                UE_LOG(Myth, Error, TEXT("Failed to grant custom talent %s"), *Definition->GetName());
            }
            continue;
        }
        auto State = MakeShared<FMythicTriggerState>();
        if (!State->Bind(*Rules, ItemId, &Talent)) {
            UE_LOG(Myth, Error, TEXT("Cannot restore talent %s on item %s."), *Definition->GetName(), *ItemId.ToString());
            continue;
        }
        Listeners.Add({Index, TStrongObjectPtr<UTalentDefinition>(Definition), MoveTemp(State)});
        for (const auto &Rule : Rules->Triggers) {
            const auto Tag = Rule.TriggerEvent;
            if (!Events.Contains(Tag)) {
                Events.Add(Tag, Owner.GenericGameplayEventCallbacks.FindOrAdd(Tag).AddUObject(
                    this, &UTalentFragment::OnTalentEvent, Tag, Version));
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
    if (auto *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Owner)) {
        Listen(*ASC, Item->GetItemInstanceGuid());
    }
}
