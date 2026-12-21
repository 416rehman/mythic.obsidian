#include "Itemization/Inventory/MythicResidentGear.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Mythic.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Replication/MythicNpcReplication.h"
#include "GAS/Abilities/MythicWeaponAttackAbility.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "Itemization/MythicTags_Inventory.h"
#include "GAS/Combat/MythicCombatOutcomes.h"
#include "GAS/Abilities/MythicGA_Triggered.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/MythicNpcEquipment.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/MythicLootSettings.h"
#include "Settings/MythicPersistenceSettings.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

FMythicResidentGear::~FMythicResidentGear() {
    if (auto Rules = Outcomes.Pin()) Rules->Clear(Binding);
}

bool FMythicResidentGear::ReadItem(UMythicItemInstance &Item, const FMythicInventorySlotEntry &Slot, int32 SavedIndex,
        const UMythicItemizationDataRegistrySubsystem &Definitions) {
    if (!Slot.AppliesEquipmentEffects()) return true;
    const auto Id = Item.GetItemInstanceGuid();
    const bool bMainHand = Slot.SlotDefinition->SlotType == EInventorySlotType::MainHand;
    const auto *Attack = UAttackFragment::FindPrimaryOnItem(&Item);
    if (const auto *Part = Item.GetFragment<UDurabilityFragment>()) {
        if (Part->IsBroken()) return true;
        if (Part->GetMaxDurability() > 0 && (!Attack || bMainHand)) {
            const int32 Current = Part->GetCurrentDurability();
            Durability.Add({Id, SavedIndex, Current, Current, Attack != nullptr});
        }
    }
    if (bMainHand && Attack) {
        const auto *Template = UAttackFragment::FindPrimaryOnDefinition(Item.GetItemDefinition());
        if (Template && Template->AttackConfig.TriggerAbility && MythicWeaponAction::MatchesDefinition(Attack)
            && Template->ResolveRuntimeAttackContract()) {
            Weapon = Template;
            WeaponId = Id;
            Item.AppendTypeTags(WeaponTags, ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
            Template->AppendActionFacets(WeaponTags);
        }
    }
    if (const auto *Fragment = Item.GetFragment<UTalentFragment>()) {
        const auto &Rolled = Fragment->TalentRuntimeReplicatedData.RolledTalents;
        for (int32 Index = 0; Index < Rolled.Num(); ++Index) {
            const auto &Copy = Rolled[Index];
            const auto *Def = Copy.TalentDef.Get();
            if (!Def) return false;
            const auto *Ability = Cast<UMythicGA_Triggered>(Def->AbilityDef.Ability.GetDefaultObject());
            if (!Ability || Ability->Triggers.ContainsByPredicate([](const auto &Rule) { return !Rule.CanApplyToMass(); })) {
                UE_LOG(Myth, Error, TEXT("Cannot apply talent %s on Mass. Check its trigger and status."), *GetNameSafe(Def));
                continue;
            }
            auto &Entry = Talents.AddDefaulted_GetRef();
            Entry.Item = Id;
            Entry.Slot = SavedIndex;
            Entry.Index = Index;
            Entry.Ability = Ability;
            if (!Entry.State.Bind(*Ability, Id, &Copy)) {
                UE_LOG(Myth, Error, TEXT("Cannot restore talent %s on item %s."), *GetNameSafe(Def), *Id.ToString());
                Talents.RemoveAt(Talents.Num() - 1, 1, EAllowShrinking::No);
                continue;
            }
            const auto Value = [&](FGameplayTag Tag, float Default) {
                const auto *Roll = Copy.RolledAttributes.FindByPredicate([&](const auto &Part) { return Part.Tag == Tag; });
                return Tag.IsValid() && Roll ? Roll->Value : Default;
            };
            for (const auto &Rule : Ability->Triggers) {
                Entry.Rolls.Add({Value(Rule.ChanceParameter, Rule.Chance), Value(Rule.RadiusParameter, Rule.Radius),
                    Value(Rule.DurationParameter, Rule.Duration)});
            }
        }
    }
    if (auto Rules = Outcomes.Pin()) {
        if (const auto *Key = Rules->Slot(*Item.GetItemDefinition())) ImpactSlots.Add(Id, *Key);
    }

    bool bDuplicate = false;
    bool bDeferred = false;
    const auto Add = [&](FMythicAppliedAffixState &&Roll) {
        if (Stats.Candidates.Contains(Roll.RollGuid)) {
            bDuplicate = true;
            return;
        }
        bHasActions |= Roll.Application.Scope == EMythicAffixApplicationScope::Action;
        Roll.SourceItem.Reset();
        const FGuid Guid = Roll.RollGuid;
        Stats.Candidates.Add(Guid, MoveTemp(Roll));
    };
    return FMythicAppliedAffixState::Collect(Item, Definitions, Add, bDeferred) && !bDuplicate && !bDeferred;
}

bool FMythicResidentGear::Acquire(UWorld &World, UMythicPersistentNPCRegistry &Registry, FMassEntityHandle Entity,
        const FMythicIdentityFragment &Identity, TSharedPtr<FMythicResidentGear> &Out) {
    const auto Id = Identity.GetEntityId();
    Out.Reset();
    auto *Record = Registry.FindMutableNpcInventory(Id);
    if (!Record || Record->bPossessionsClaimed || (Record->Possessions.IsEmpty() && Record->InventorySnapshot.IsEmpty())) return true;
    auto *Game = World.GetGameInstance();
    const auto *Definitions = UGameInstance::GetSubsystem<UMythicItemizationDataRegistrySubsystem>(Game);
    if (!Definitions) return false;
    const uint64 Revision = Definitions->GetSemanticDataRevision();
    if (Record->Gear && Record->Gear->Revision == Revision) {
        Out = Record->Gear;
        return true;
    }
    const auto *Profile = UMythicLootSettings::Get().NpcInventory.Get();
    const auto *Items = UGameInstance::GetSubsystem<UItemizationSubsystem>(Game);
    auto *Factory = UGameInstance::GetSubsystem<UMythicItemFactorySubsystem>(Game);
    if (!Profile || !Factory || !Items || !Items->AreItemCreationClosuresPrewarmed()
        || !Registry.FlushEquipment(Id)) return false;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPrepareResidentGear);

    TArray<FMythicInventorySlotEntry> Layout;
    FMythicInventorySlotEntry::VisitProfile(*Profile, [&](const auto &Slot) { Layout.Add(Slot); });
    TArray<FMythicInventoryRestoreSlot> Staged;
    FSerializedInventoryData Data;
    const bool bNew = Record->InventorySnapshot.IsEmpty();
    if (bNew) {
        if (!FMythicNpcEquipment::Issue(*Factory, Registry, Id, Record->Possessions, Layout, Staged)) return false;
    } else {
        if (!Data.ReadResident(Record->InventorySnapshot, Id) || !Data.StageItems(Layout, Registry, Staged)) return false;
        for (const auto &Row : Staged) Layout[Row.TargetIndex].SlottedItemInstance = Row.Item.Get();
    }
    auto Gear = MakeShared<FMythicResidentGear>();
    Gear->Owner = Id;
    Gear->Revision = Revision;
    if (auto *Rules = FMythicCombatOutcomes::Find(&World)) Gear->Outcomes = Rules->AsShared();
    TSet<FGuid> Seen;
    for (const auto &Row : Staged) {
        auto *Item = Row.Item.Get();
        if (!Item) continue;
        const auto &Slot = Layout[Row.TargetIndex];
        bool bDuplicate = false;
        Seen.Add(Item->GetItemInstanceGuid(), &bDuplicate);
        if (bDuplicate || !Slot.AcceptsType(*Item) || !Slot.AllowsCopy(Layout, *Item)
            || !Gear->ReadItem(*Item, Slot, Row.SavedIndex, *Definitions)) return false;
    }
    Record = Registry.FindMutableNpcInventory(Id);
    if (!Record || Record->bPossessionsClaimed || Registry.IsPermaDead(Id)) return false;
    if (bNew) {
        TArray<uint8> Snapshot;
        if (!Record->InventorySnapshot.IsEmpty() || !Data.WriteResident(Layout, Id, Snapshot)
            || !Registry.StoreResidentInventory(Id, MoveTemp(Snapshot))) return false;
    }
    if (!Gear->ImpactSlots.IsEmpty()) {
        if (auto Rules = Gear->Outcomes.Pin()) Rules->Equip(Gear->Binding, Id, Gear->ImpactSlots, {});
    }
    if (auto *Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>()) {
        FMythicAppearancePublicState Outfit;
        if (FMythicNpcEquipment::BuildOutfit(Identity, false, Layout, Outfit)) Views->SetOutfit(Entity, MoveTemp(Outfit));
    }
    Record->Gear = Gear;
    Out = MoveTemp(Gear);
    return true;
}

bool FMythicResidentGear::Wear(bool bWeapon, int32 Amount) {
    if (Amount <= 0) return false;
    bool bBroken = false;
    for (auto &Part : Durability) {
        if (Part.bWeapon != bWeapon || Part.Remaining <= 0) continue;
        Part.Remaining = FMath::Max(0, Part.Remaining - Amount);
        if (Part.Remaining > 0) continue;
        bBroken = true;
        if (Part.Item == WeaponId) {
            Weapon.Reset();
            WeaponId.Invalidate();
            WeaponTags.Reset();
        }
        ImpactSlots.Remove(Part.Item);
        for (auto &Talent : Talents) {
            if (Talent.Item == Part.Item) Talent.bBroken = true;
        }
        for (auto It = Stats.Candidates.CreateIterator(); It; ++It) {
            if (It.Value().SourceItemGuid == Part.Item) It.RemoveCurrent();
        }
    }
    if (bBroken) {
        Kind = {};
        if (auto Rules = Outcomes.Pin()) Rules->Equip(Binding, Owner, ImpactSlots, {});
    }
    return bBroken;
}

bool FMythicResidentGear::Flush(UObject &Outer, const FMythicEntityId &Id, TArray<uint8> &Snapshot) {
    if (Id != Owner) return false;
    TArray<int32, TInlineAllocator<4>> Changes;
    for (const auto &Part : Durability) {
        if (Part.Remaining != Part.Saved) Changes.Add(Part.Slot);
    }
    for (const auto &Talent : Talents) {
        if (Talent.State.IsDirty()) Changes.AddUnique(Talent.Slot);
    }
    if (Changes.IsEmpty()) return true;
    FSerializedInventoryData Data;
    if (!Data.ReadResident(Snapshot, Id)) return false;
    for (const int32 Index : Changes) {
        if (!Data.Slots.IsValidIndex(Index)) return false;
        auto &Slot = Data.Slots[Index];
        TStrongObjectPtr<UMythicItemInstance> Item;
        if (!Slot.bHasItem || !Slot.ItemData.Stage(&Outer, Index, Item)) return false;
        for (const auto &Part : Durability) {
            if (Part.Slot != Index || Part.Remaining == Part.Saved) continue;
            if (Item->GetItemInstanceGuid() != Part.Item) return false;
            auto *Condition = const_cast<UDurabilityFragment *>(Item->GetFragment<UDurabilityFragment>());
            if (!Condition || Condition->GetCurrentDurability() != Part.Saved) return false;
            Condition->ApplyWear(Part.Saved - Part.Remaining);
            if (Condition->GetCurrentDurability() != Part.Remaining) return false;
        }
        for (const auto &Talent : Talents) {
            if (Talent.Slot != Index || !Talent.State.IsDirty()) continue;
            auto *Fragment = const_cast<UTalentFragment *>(Item->GetFragment<UTalentFragment>());
            if (!Fragment || Item->GetItemInstanceGuid() != Talent.Item) return false;
            auto &Copies = Fragment->TalentRuntimeReplicatedData.RolledTalents;
            if (!Copies.IsValidIndex(Talent.Index) || !Talent.State.Save(Copies[Talent.Index])) return false;
        }
        if (!Slot.ItemData.Capture(*Item)) return false;
    }
    TArray<uint8> Bytes;
    if (!Data.WriteSnapshot(Bytes) || Bytes.Num() > UMythicPersistenceSettings::Get().MaxResidentInventoryBytes) return false;
    Snapshot = MoveTemp(Bytes);
    for (auto &Part : Durability) Part.Saved = Part.Remaining;
    for (auto &Talent : Talents) Talent.State.Saved();
    return true;
}
