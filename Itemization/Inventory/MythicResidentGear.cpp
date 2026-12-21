#include "Itemization/Inventory/MythicResidentGear.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Mythic.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Replication/MythicNpcReplication.h"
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
#include "Itemization/Inventory/MythicItemRoll.h"
#include "Itemization/Inventory/MythicNpcEquipment.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/MythicLootSettings.h"
#include "Settings/MythicPersistenceSettings.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

FMythicResidentGear::~FMythicResidentGear() {
    if (auto Rules = Outcomes.Pin()) Rules->Clear(Binding);
}

bool FMythicResidentGear::ReadItem(const FMythicInventorySlotEntry &Slot, int32 SavedIndex,
        const UMythicItemizationDataRegistrySubsystem &Definitions, const FMythicItemRoll *Issued) {
    if (!Slot.AppliesEquipmentEffects()) return true;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicResidentGear_ReadItem);
    auto *Item = Slot.SlottedItemInstance.Get();
    if (!Item && !Issued) return false;
    auto *Definition = Issued ? Issued->Definition.Get() : Item->GetItemDefinition();
    if (!Definition || !Slot.SlotDefinition) return false;
    const auto Id = Issued ? Issued->Id : Item->GetItemInstanceGuid();
    const bool bMainHand = Slot.SlotDefinition->SlotType == EInventorySlotType::MainHand;
    const auto *Template = UAttackFragment::FindPrimaryOnDefinition(Definition);
    const auto *Attack = Issued ? Template : UAttackFragment::FindPrimaryOnItem(Item);
    const auto *Condition = Issued ? UItemDefinition::GetFragment<UDurabilityFragment>(Definition)
        : Item->GetFragment<UDurabilityFragment>();
    if (Condition) {
        const bool bDurable = Condition->GetMaxDurability() > 0;
        const int32 Current = Issued ? Issued->Durability : Condition->GetCurrentDurability();
        const bool bBroken = Issued ? bDurable && Current <= 0 : Condition->IsBroken();
        if (bBroken) return true;
        if (bDurable && (!Attack || bMainHand)) {
            Durability.Add({Id, SavedIndex, Current, Current, Attack != nullptr});
        }
    }
    if (bMainHand && Attack && Template && (Issued || MythicWeaponAction::MatchesDefinition(Attack))
        && Template->ResolveRuntimeAttackContract()) {
        Weapon = Template;
        WeaponId = Id;
        UMythicItemInstance::AppendTypeTags(WeaponTags, ITEMIZATION_TYPE_EQUIPMENT_WEAPON, Definition,
            Issued ? Issued->Tags : Item->GetItemTags());
        Template->AppendActionFacets(WeaponTags);
    }
    const auto *Fragment = Item ? Item->GetFragment<UTalentFragment>() : nullptr;
    if (Issued || Fragment) {
        const auto &Rolled = Issued ? Issued->Talents : Fragment->TalentRuntimeReplicatedData.RolledTalents;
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
        if (const auto *Key = Rules->Slot(*Definition)) ImpactSlots.Add(Id, *Key);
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
    const bool bValid = Issued ? FMythicAppliedAffixState::Collect(*Issued, Definitions, Add)
        : FMythicAppliedAffixState::Collect(*Item, Definitions, Add, bDeferred);
    return bValid && !bDuplicate && !bDeferred;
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
        || !Registry.CommitEquipment(Id)) return false;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPrepareResidentGear);

    TArray<FMythicInventorySlotEntry> Layout;
    FMythicInventorySlotEntry::VisitProfile(*Profile, [&](const auto &Slot) { Layout.Add(Slot); });
    auto Gear = MakeShared<FMythicResidentGear>();
    Gear->Owner = Id;
    Gear->Revision = Revision;
    if (auto *Rules = FMythicCombatOutcomes::Find(&World)) Gear->Outcomes = Rules->AsShared();
    TArray<const FMythicItemRoll *> Issued;
    TArray<FMythicInventoryRestoreSlot> Staged;
    TSet<FGuid, DefaultKeyFuncs<FGuid>, TInlineSetAllocator<4>> Seen;
    if (Record->InventorySnapshot.IsEmpty()) {
        auto Possessions = Record->Possessions;
        if (!FMythicNpcEquipment::Issue(*Factory, Id, Possessions, Layout, Issued)) return false;
        for (int32 Slot = 0; Slot < Issued.Num(); ++Slot) {
            if (const auto *Item = Issued[Slot]) {
                bool bDuplicate = false;
                Seen.Add(Item->Id, &bDuplicate);
                if (bDuplicate || !Gear->ReadItem(Layout[Slot], Slot, *Definitions, Item)) return false;
            }
        }
        Record = Registry.FindMutableNpcInventory(Id);
        if (!Record || Record->bPossessionsClaimed || Registry.IsPermaDead(Id) || !Record->InventorySnapshot.IsEmpty()) return false;
        Record->Possessions = MoveTemp(Possessions);
    } else {
        FSerializedInventoryData Data;
        if (!Data.ReadResident(Record->InventorySnapshot, Id) || !Data.StageItems(Layout, Registry, Staged)) return false;
        for (const auto &Row : Staged) Layout[Row.TargetIndex].SlottedItemInstance = Row.Item.Get();
        for (const auto &Row : Staged) {
            auto *Item = Row.Item.Get();
            if (!Item) continue;
            const auto &Slot = Layout[Row.TargetIndex];
            bool bDuplicate = false;
            Seen.Add(Item->GetItemInstanceGuid(), &bDuplicate);
            if (bDuplicate || !Slot.AcceptsType(*Item) || !Slot.AllowsCopy(Layout, *Item)
                || !Gear->ReadItem(Slot, Row.SavedIndex, *Definitions)) return false;
        }
        Record = Registry.FindMutableNpcInventory(Id);
        if (!Record || Record->bPossessionsClaimed || Registry.IsPermaDead(Id)) return false;
    }
    if (!Gear->ImpactSlots.IsEmpty()) {
        if (auto Rules = Gear->Outcomes.Pin()) Rules->Equip(Gear->Binding, Id, Gear->ImpactSlots, {});
    }
    if (auto *Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>()) {
        FMythicAppearancePublicState Outfit;
        if (FMythicNpcEquipment::BuildOutfit(Identity, false, Layout, Outfit, Issued)) Views->SetOutfit(Entity, MoveTemp(Outfit));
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

bool FMythicResidentGear::Commit(UObject &Outer, const FMythicEntityId &Id, FMythicResidentRecord &Record) {
    if (Id != Owner) return false;
    if (!Record.InventorySnapshot.IsEmpty()) return Flush(Outer, Id, Record.InventorySnapshot);

    struct FPendingTalent {
        FTalentSpec *Target;
        FTalentSpec Saved;
    };

    const auto Find = [&](int32 Slot, FGuid Guid) -> FMythicItemRoll * {
        for (const auto &Entry : Record.Possessions) {
            if (Entry.Issued && Entry.Issued->Slot == Slot && Entry.Issued->Roll.Id == Guid) return &Entry.Issued->Roll;
        }
        return nullptr;
    };

    TArray<FPendingTalent> Pending;
    for (const auto &Talent : Talents) {
        if (!Talent.State.IsDirty()) continue;
        auto *Item = Find(Talent.Slot, Talent.Item);
        if (!Item || !Item->Talents.IsValidIndex(Talent.Index)) return false;
        auto &Update = Pending.Add_GetRef({&Item->Talents[Talent.Index], {}});
        if (!Talent.State.Save(Update.Saved)) return false;
    }
    for (const auto &Part : Durability) {
        if (Part.Remaining == Part.Saved) continue;
        auto *Item = Find(Part.Slot, Part.Item);
        if (!Item || Item->Durability != Part.Saved) return false;
    }
    for (auto &Part : Durability) {
        if (Part.Remaining == Part.Saved) continue;
        Find(Part.Slot, Part.Item)->Durability = Part.Remaining;
        Part.Saved = Part.Remaining;
    }
    for (auto &Update : Pending) Update.Target->Progress = MoveTemp(Update.Saved.Progress);
    for (auto &Talent : Talents) Talent.State.Saved();
    return true;
}

bool FMythicResidentGear::Flush(UObject &Outer, const FMythicEntityId &Id, TArray<uint8> &Snapshot) {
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
