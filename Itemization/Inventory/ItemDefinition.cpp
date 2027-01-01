#include "ItemDefinition.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Engine/DataTable.h"
#include "Itemization/MythicLootSettings.h"
#include "UObject/UnrealType.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "Fragments/ItemFragment.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Mythic/Mythic.h"
#include "Misc/DataValidation.h"
#include "System/MythicAssetManager.h"

UItemDefinition::UItemDefinition() {
    ItemType = ITEMIZATION_TYPE_MISC;
    Rarity = Common;
    StackSizeMax = 1;
}

UItemDefinition *UItemDefinition::FindLoaded(FName Name) {
    const FPrimaryAssetId Id(UMythicAssetManager::ItemDefinitionType, Name);
    return Cast<UItemDefinition>(UMythicAssetManager::Get().GetPrimaryAssetPath(Id).ResolveObject());
}

FLinearColor UItemDefinition::GetRarityColor(EItemRarity InRarity) {
    const UDataTable *Table = UMythicLootSettings::Get().RarityRepresentations.Get();
    if (!Table || !Table->GetRowStruct()) return FLinearColor::White;
    const FByteProperty *Tier = FindFProperty<FByteProperty>(StaticClass(), GET_MEMBER_NAME_CHECKED(UItemDefinition, Rarity));
    if (!Tier || !Tier->Enum) return FLinearColor::White;
    const FName Key = Tier->Enum->GetNameByValue(InRarity);
    const uint8 *Row = Table->FindRowUnchecked(Key);
    if (!Row) return FLinearColor::White;

    // The designer's row carries one sRGB colour. Its generated field name includes a mutable Blueprint GUID.
    for (TFieldIterator<FStructProperty> Field(Table->GetRowStruct()); Field; ++Field) {
        if (Field->Struct == TBaseStructure<FColor>::Get()) {
            return FLinearColor::FromSRGBColor(*Field->ContainerPtrToValuePtr<FColor>(Row));
        }
    }
    return FLinearColor::White;
}

#if WITH_EDITOR
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "UObject/ObjectSaveContext.h"
#include "Fragments/Actionable/AttackFragment.h"
#include "Fragments/Actionable/ConsumableActionFragment.h"
#include "Fragments/Passive/AffixesFragment.h"

namespace {
bool IsSupportedWeaponClassTag(const FGameplayTag ItemType) {
    return ItemType == ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SWORD
        || ItemType == ITEMIZATION_TYPE_EQUIPMENT_WEAPON_AXE
        || ItemType == ITEMIZATION_TYPE_EQUIPMENT_WEAPON_DAGGERS
        || ItemType == ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SICKLE
        || ItemType == ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SPEAR
        || ItemType == ITEMIZATION_TYPE_EQUIPMENT_WEAPON_HAMMER;
}
}

template <typename T>
void UItemDefinition::EnsureFragment() {
    for (const auto &Frag : Fragments) {
        if (Frag && Frag->IsA<T>()) {
            return;
        }
    }
    T *NewFragment = NewObject<T>(this, T::StaticClass(), NAME_None, RF_Transactional);
    Fragments.Add(NewFragment);
}

void UItemDefinition::Weapon() {
    if (!IsSupportedWeaponClassTag(ItemType)) {
        UE_LOG(
            Myth, Error,
            TEXT("ItemDefinition::Weapon refused to author %s: choose one exact supported weapon-class ItemType before configuring its fragments."),
            *GetPathName());
        return;
    }
    Modify();
    if (!UAttackFragment::FindPrimaryOnDefinition(this))
        Fragments.Add(NewObject<UAttackFragment>(this,UAttackFragment::StaticClass(),NAME_None,RF_Transactional));
    EnsureFragment<UAffixesFragment>();
    PostEditChange();
    MarkPackageDirty();
}

void UItemDefinition::Tool() {
    Modify();
    ItemType = ITEMIZATION_TYPE_EQUIPMENT_TOOL;
    if (!UAttackFragment::FindPrimaryOnDefinition(this))
        Fragments.Add(NewObject<UAttackFragment>(this,UAttackFragment::StaticClass(),NAME_None,RF_Transactional));
    PostEditChange();
    MarkPackageDirty();
}

void UItemDefinition::Gear() {
    Modify();
    ItemType = ITEMIZATION_TYPE_EQUIPMENT_GEAR;
    EnsureFragment<UAffixesFragment>();
    PostEditChange();
    MarkPackageDirty();
}

void UItemDefinition::Accessory() {
    Modify();
    ItemType = ITEMIZATION_TYPE_EQUIPMENT_ACCESSORY;
    EnsureFragment<UAffixesFragment>();
    PostEditChange();
    MarkPackageDirty();
}

void UItemDefinition::Artifact() {
    Modify();
    ItemType = ITEMIZATION_TYPE_EQUIPMENT_ARTIFACT;
    EnsureFragment<UAffixesFragment>();
    PostEditChange();
    MarkPackageDirty();
}

void UItemDefinition::Consumable() {
    Modify();
    ItemType = ITEMIZATION_TYPE_CONSUMABLE;
    EnsureFragment<UConsumableActionFragment>();
    PostEditChange();
    MarkPackageDirty();
}

void UItemDefinition::Learning() {
    Modify();
    ItemType = ITEMIZATION_TYPE_LEARNING;
    EnsureFragment<UConsumableActionFragment>();
    PostEditChange();
    MarkPackageDirty();
}

void UItemDefinition::Farming() {
    Modify();
    ItemType = ITEMIZATION_TYPE_FARMING;
    PostEditChange();
    MarkPackageDirty();
}

void UItemDefinition::Mining() {
    Modify();
    ItemType = ITEMIZATION_TYPE_MINING;
    PostEditChange();
    MarkPackageDirty();
}

void UItemDefinition::Placable() {
    Modify();
    ItemType = ITEMIZATION_TYPE_PLACABLE;
    PostEditChange();
    MarkPackageDirty();
}

void UItemDefinition::Exploration() {
    Modify();
    ItemType = ITEMIZATION_TYPE_EXPLORATION;
    PostEditChange();
    MarkPackageDirty();
}

void UItemDefinition::Misc() {
    Modify();
    ItemType = ITEMIZATION_TYPE_MISC;
    PostEditChange();
    MarkPackageDirty();
}

void UItemDefinition::PostLoad() {
    Super::PostLoad();
    Fragments.RemoveAll([](const TObjectPtr<UItemFragment> &Fragment) {
        return Fragment == nullptr;
    });
}

void UItemDefinition::PreSave(FObjectPreSaveContext SaveContext) {
    Super::PreSave(SaveContext);
    Fragments.RemoveAll([](const TObjectPtr<UItemFragment> &Fragment) {
        return Fragment == nullptr;
    });
}

EDataValidationResult UItemDefinition::IsDataValid(FDataValidationContext &Context) const {
    EDataValidationResult Result = Super::IsDataValid(Context);

    if (!OriginalDyes.IsEmpty()) {
        const auto *Catalog = UMythicAppearanceCatalog::Get();
        const auto *Gear = Catalog ? Catalog->FindGear(this) : nullptr;
        if (!Gear || !Catalog->ValidateItemChanges(*Gear, OriginalDyes)
            || OriginalDyes.ContainsByPredicate([](const auto &Dye) { return Dye.Palette.IsNone(); })) {
            Context.AddError(NSLOCTEXT("ItemDefinition", "InvalidOriginalDye",
                "Choose one original colour per channel from the palettes supported by every fit of this item."));
            Result = EDataValidationResult::Invalid;
        }
    }

    FText WeaponActionError;
    if (!MythicWeaponAction::ValidateDefinition(this,&WeaponActionError)) {
        Context.AddError(WeaponActionError); Result=EDataValidationResult::Invalid;
    }
    int32 AttackFragmentCount = 0;
    int32 AffixesFragmentCount = 0;

    for (int32 Index = 0; Index < Fragments.Num(); ++Index) {
        if (!Fragments[Index]) {
            Context.AddError(FText::Format(
                NSLOCTEXT("ItemDefinition", "NullFragmentError", "Null fragment at index {0}"),
                FText::AsNumber(Index)));
            Result = EDataValidationResult::Invalid;
            continue;
        }

        FText FragmentError;
        if (!Fragments[Index]->IsValidFragment(FragmentError)) {
            Context.AddError(FText::Format(
                NSLOCTEXT(
                    "ItemDefinition", "InvalidFragmentError",
                    "Fragment {0} ({1}) at '{2}' is invalid: {3}"),
                FText::AsNumber(Index),
                FText::FromString(Fragments[Index]->GetClass()->GetName()),
                FText::FromString(Fragments[Index]->GetPathName()),
                FragmentError.IsEmpty()
                    ? NSLOCTEXT("ItemDefinition", "MissingFragmentDiagnostic", "No diagnostic was provided")
                    : FragmentError));
            Result = EDataValidationResult::Invalid;
        }
        Result = CombineDataValidationResults(Result, Fragments[Index]->IsDataValid(Context));
        if (const auto* Attack=Cast<UAttackFragment>(Fragments[Index]); Attack && !Attack->IsSecondaryAttack()) ++AttackFragmentCount;
        AffixesFragmentCount += Cast<UAffixesFragment>(Fragments[Index]) ? 1 : 0;
    }

    if (AttackFragmentCount > 1 || AffixesFragmentCount > 1) {
        Context.AddError(NSLOCTEXT(
            "ItemDefinition", "DuplicateAuthorityFragmentError",
            "An Item Definition may contain at most one Attack Fragment and one Affixes Fragment."));
        Result = EDataValidationResult::Invalid;
    }
    if (ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON)
        && (AttackFragmentCount != 1 || AffixesFragmentCount != 1)) {
        Context.AddError(NSLOCTEXT(
            "ItemDefinition", "InvalidWeaponFragmentShapeError",
            "Every weapon requires exactly one action-only Attack Fragment and one typed Affixes Fragment."));
        Result = EDataValidationResult::Invalid;
    }
    if (ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON)
        && !IsSupportedWeaponClassTag(ItemType)) {
        Context.AddError(FText::Format(
            NSLOCTEXT(
                "ItemDefinition", "MissingExactWeaponClassError",
                "Weapon ItemType '{0}' is not an exact supported weapon class. Choose Sword, Axe, Daggers, Sickle, Spear, or Hammer; the generic Weapon parent cannot drive class-specific combat projection."),
            FText::FromString(ItemType.ToString())));
        Result = EDataValidationResult::Invalid;
    }

    const auto* Mesh = WorldMesh.LoadSynchronous();
    if (!Mesh) {
        Context.AddError(NSLOCTEXT("ItemDefinition", "MissingWorldMesh", "Choose a WorldMesh. Without one, the item is invisible on the ground."));
        Result = EDataValidationResult::Invalid;
    }
    else {
        for (const auto& Slot : Mesh->GetStaticMaterials()) {
            const auto* Material = Slot.MaterialInterface ? Slot.MaterialInterface->GetMaterial() : nullptr;
            if (Material && Material->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes)) continue;
            Context.AddError(FText::Format(NSLOCTEXT("ItemDefinition", "UnsharedMaterial",
                "The WorldMesh {0} loses its material {1} in the packaged game. Turn on Used with Instanced Static Meshes in that material."),
                FText::FromName(Mesh->GetFName()), FText::FromString(GetNameSafe(Material))));
            Result = EDataValidationResult::Invalid;
        }
    }

    if (ItemType.IsValid()) {
        const FGameplayTag ParentTag = ITEMIZATION_TYPE;
        if (!ItemType.MatchesTag(ParentTag)) {
            Context.AddError(FText::Format(
                NSLOCTEXT("ItemDefinition", "InvalidItemTypeError", "ItemType '{0}' is not a child of 'Itemization.Type'"),
                FText::FromString(ItemType.ToString())));
            Result = EDataValidationResult::Invalid;
        }
    }
    else {
        Context.AddError(NSLOCTEXT("ItemDefinition", "MissingItemTypeError", "ItemType is not set"));
        Result = EDataValidationResult::Invalid;
    }

    return Result;
}
#endif
