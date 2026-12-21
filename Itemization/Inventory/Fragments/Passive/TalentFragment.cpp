
#include "TalentFragment.h"
#include "AbilitySystemComponent.h"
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
    return Handle.IsValid() ? TalentRuntimeReplicatedData.RolledTalents.FindByPredicate(
        [&](const auto &Talent) { return Talent.AbilitySpec.Handle == Handle; }) : nullptr;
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

void UTalentFragment::ReconcileTalents(bool bWorn) {
    auto &Talents = TalentRuntimeReplicatedData.RolledTalents;
    if (Talents.IsEmpty()) return;
    auto *Item = GetOwningItemInstance();
    auto *Owner = Item ? Item->GetInventoryOwner() : nullptr;
    if (!Owner || !Owner->HasAuthority()) return;
    auto *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Owner);
    if (!ASC) return;

    if (!bWorn) {
        for (auto &Talent : Talents) {
            const auto Handle = Talent.AbilitySpec.Handle;
            if (!Handle.IsValid()) continue;
            Talent.AbilitySpec = FGameplayAbilitySpec();
            ASC->ClearAbility(Handle);
        }
        return;
    }

    // Save data carries soft talent identities. Resolve them together and recheck the live slot after loading.
    if (bLoadingDefinitions) return;
    TArray<FSoftObjectPath> Missing;
    for (auto &Talent : Talents) {
        if (Talent.AbilitySpec.Handle.IsValid()) continue;
        const auto *Definition = Talent.TalentDef.Get();
        if (!Definition) {
            if (!Talent.TalentDef.IsNull()) Missing.AddUnique(Talent.TalentDef.ToSoftObjectPath());
            continue;
        }
        if (!Definition->AbilityDef.Ability) continue;
        // OnSpawn can query rolled parameters synchronously inside GiveAbility.
        Talent.AbilitySpec = FGameplayAbilitySpec(Definition->AbilityDef.Ability, 1, INDEX_NONE, this);
        if (!ASC->GiveAbility(Talent.AbilitySpec).IsValid()) {
            Talent.AbilitySpec = FGameplayAbilitySpec();
            UE_LOG(Myth, Error, TEXT("Failed to grant talent %s"), *Definition->GetName());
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
