#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"

#include "Itemization/Inventory/Fragments/Passive/YieldQualityFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/MythicLootSettings.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

const FPrimaryAssetType UMythicNpcKindDefinition::PrimaryAssetType(TEXT("MythicNpcKind"));

FPrimaryAssetId UMythicNpcKindDefinition::GetPrimaryAssetId() const {
    return Profile.SpeciesTag.IsValid()
        ? FPrimaryAssetId(PrimaryAssetType, Profile.SpeciesTag.GetTagName()) : FPrimaryAssetId();
}

void UMythicNpcKindDefinition::Validate(FGameplayTag RoleKind, TArray<FString>& Errors) const {
    const auto Reject = [&](const TCHAR* Reason) { Errors.Add(FString::Printf(TEXT("%s: %s"), *GetPathName(), Reason)); };
    const bool bRoles = Profile.SpeciesTag == RoleKind;
    if (!Profile.SpeciesTag.MatchesTag(TAG_NPC_KIND) || Profile.SpeciesTag == TAG_NPC_KIND || Profile.DisplayName.IsEmpty()) {
        Reject(TEXT("Select a registered kind and a localized name."));
    }
    if ((Profile.SpeciesId == 0) != bRoles) Reject(TEXT("Only the scheduled role kind uses index zero."));
    const auto& Pen = Husbandry;
    if (!FMath::IsFinite(Pen.FeedSecondsPerUnit) || !FMath::IsFinite(Pen.MaxFeedBankSeconds)
        || !FMath::IsFinite(Pen.ProduceIntervalSeconds) || !FMath::IsFinite(Pen.FarmingXPPerUnit)
        || Pen.FeedSecondsPerUnit < 0.f || Pen.MaxFeedBankSeconds < Pen.FeedSecondsPerUnit
        || Pen.MaxStoredUnitsPerAnimal <= 0 || Pen.ProduceIntervalSeconds < 0.f || Pen.FarmingXPPerUnit < 0.f
        || (Pen.FarmingXPPerUnit > 0.f && !Pen.Farming) || (Pen.ProduceIntervalSeconds > 0 && Pen.FeedSecondsPerUnit <= 0)
        || (Profile.Habitat != EMythicCreatureHabitat::Domestic && (!Pen.StockItem.IsNull() || Pen.FeedSecondsPerUnit > 0.f))) {
        Reject(TEXT("Use a domestic kind with finite production, a full feed serving and a Farming track for XP."));
    }
    if (Pen.ProduceIntervalSeconds > 0.f && (!Pen.Produce || Pen.Produce->StackSizeMax < Pen.MaxStoredUnitsPerAnimal
        || !UItemDefinition::GetFragment<UYieldQualityFragment>(Pen.Produce))) {
        Reject(TEXT("Choose graded produce with room in one stack for a full harvest."));
    }
    if (!Levels.IsValid()) Reject(TEXT("Choose a positive combat level range with minimum no higher than maximum."));
    if (bRoles && Profile.EmbodimentClass.IsNull()) Reject(TEXT("The role kind requires a body."));
    if ((bRoles || Profile.EmbodimentClass.IsNull()) && !Presentation.Provider.IsNull()) {
        Reject(TEXT("Only a single-mesh body can use a single-mesh provider."));
    }
    if (!bRoles && !Profile.EmbodimentClass.IsNull() && (!(Presentation.WalkSpeed > 0.f)
        || !(Presentation.RunSpeed >= Presentation.WalkSpeed) || !FMath::IsFinite(Presentation.RunSpeed)
        || !FMath::IsFinite(Presentation.MeshForwardYaw))) {
        Reject(TEXT("Single-mesh bodies need finite movement speeds and facing, with run at least as fast as walk."));
    }
    const auto& Loot = UMythicLootSettings::Get();
    if (Profile.HarvestYields.Num() > Loot.MaxSkinningRows) Reject(TEXT("Too many skinning rows for one carcass."));
    for (const auto& Yield : Profile.HarvestYields) {
        if (!Loot.CanSkin(Yield.Item, Yield.Quantity)) {
            Errors.Add(FString::Printf(TEXT("%s: %s requires a valid item type, one Yield Quality fragment and 1 to %d units."),
                *GetPathName(), *GetNameSafe(Yield.Item), Loot.MaxSkinningQuantity));
        }
    }
}
