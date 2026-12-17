#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "GAS/Abilities/MythicGA_Triggered.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "MassAbilities/Grants.h"
#include "Tests/GAS/MythicStatusStudy.h"

namespace MythicGrantStudy {
using namespace MythicStatusStudy;
using FKey = MythicCombat::FHitRollKey;

using UE::MassAbilities::EDelivery;
using UE::MassAbilities::FEventBatch;
using UE::MassAbilities::FGrantHandle;
using FGrantStore = UE::MassAbilities::TGrantStore<FMythicEntityId>;

inline UE::MassAbilities::FTrigger Trigger(const FMythicTriggerSpec &Spec) {
    return {static_cast<uint32>(FMath::Max(0, Spec.EveryNthEvent)), Spec.InternalCooldown, Spec.Chance};
}

struct FTalent {
    UTalentDefinition *Definition;
    const UMythicGA_Triggered *Ability;

    static TArray<FTalent> Load() {
        auto &Assets = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
        Assets.SearchAllAssets(true);
        TArray<FAssetData> Definitions;
        Assets.GetAssetsByClass(UTalentDefinition::StaticClass()->GetClassPathName(), Definitions);
        Definitions.Sort([](const auto &A, const auto &B) { return A.PackageName.LexicalLess(B.PackageName); });
        TArray<FTalent> Result;
        Result.Reserve(Definitions.Num());
        for (const auto &Asset : Definitions) {
            auto *Def = Cast<UTalentDefinition>(Asset.GetAsset());
            const auto *Ability = Def ? Cast<UMythicGA_Triggered>(Def->AbilityDef.Ability.GetDefaultObject()) : nullptr;
            if (Ability) Result.Add({Def, Ability});
        }
        return Result;
    }
};
}

#endif
