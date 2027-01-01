#include "World/LivingWorld/Roles/MythicNpcRoleDefinition.h"

#include "Itemization/Inventory/ItemDefinition.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Territory/MythicBiome.h"

const FPrimaryAssetType UMythicNpcRoleDefinition::PrimaryAssetType(TEXT("MythicNpcRole"));

FPrimaryAssetId UMythicNpcRoleDefinition::GetPrimaryAssetId() const {
    return Archetype.RoleTag.IsValid()
        ? FPrimaryAssetId(PrimaryAssetType, Archetype.RoleTag.GetTagName()) : FPrimaryAssetId();
}

void UMythicNpcRoleDefinition::Validate(TArray<FString>& Errors, bool bLoadItems) const {
    auto Reject = [&](const FString& Reason) {
        Errors.Add(FString::Printf(TEXT("%s: %s"), *GetPathName(), *Reason));
    };

    if (!Archetype.RoleTag.MatchesTag(TAG_NPC_ROLE) || Archetype.RoleTag == TAG_NPC_ROLE || Archetype.DisplayName.IsEmptyOrWhitespace()) {
        Reject(TEXT("Choose a registered NPC.Role child tag and a display name."));
    }
    if (DutyHours.bEnabled && (!FMath::IsWithinInclusive(DutyHours.StartHour, 0.f, 24.f)
        || !FMath::IsWithinInclusive(DutyHours.EndHour, 0.f, 24.f) || DutyHours.StartHour == DutyHours.EndHour
        || (DutyHours.StartHour == 24.f && DutyHours.EndHour == 0.f))) {
        Reject(TEXT("Choose a shift with a nonempty window between 0 and 24 hours."));
    }
    for (const auto& [Channel, Weight] : Responses) {
        if (Channel >= EMythicVentChannel::COUNT || !FMath::IsFinite(Weight) || FMath::Abs(Weight) > 1.f) {
            Reject(TEXT("Choose a valid response and a weight between -1 and 1."));
        }
    }
    if (Ties) Ties->Validate(GetPathName(), Errors);
    if (!Levels.IsValid()) Reject(TEXT("Choose a positive combat level range with minimum no higher than maximum."));
    if (AnchorPurpose != EMythicSpawnPointPurpose::Civilian && AnchorPurpose != EMythicSpawnPointPurpose::Guard
        && AnchorPurpose != EMythicSpawnPointPurpose::Enemy) {
        Reject(TEXT("Choose a civilian, guard or enemy anchor for this role."));
    }
    if (!Archetype.MinGroupSize || Archetype.MinGroupSize > Archetype.MaxGroupSize
        || (!Archetype.bAllowedAlone && Archetype.MinGroupSize <= 1)) {
        Reject(TEXT("Group sizes must be ordered and positive. A role that cannot travel alone needs companions."));
    }
    auto InvalidWeight = [](float Value) { return !FMath::IsFinite(Value) || Value < 0.f; };
    if (InvalidWeight(Archetype.BaseWeight) || InvalidWeight(Archetype.WealthFavor)
        || InvalidWeight(Archetype.WealthDisfavor) || InvalidWeight(Archetype.MilitaryFavor)
        || InvalidWeight(Archetype.DayWeight) || InvalidWeight(Archetype.NightWeight)
        || Archetype.EconomyWeights.Num() > static_cast<int32>(EMythicSettlementEconomy::COUNT)
        || Archetype.BiomeWeights.Num() > MythicBiomeCount
        || Archetype.EconomyWeights.ContainsByPredicate(InvalidWeight)
        || Archetype.BiomeWeights.ContainsByPredicate(InvalidWeight)) {
        Reject(TEXT("Weights must be finite and nonnegative, with at most one entry per economy and biome."));
    }

    TSet<FSoftObjectPath> Items;
    for (const auto& Rule : Possessions) {
        const FSoftObjectPath Path = Rule.Item.ToSoftObjectPath();
        if (!Path.IsValid() || Items.Contains(Path) || (bLoadItems && !Rule.Item.LoadSynchronous())
            || !FMath::IsFinite(Rule.Chance) || Rule.Chance <= 0.f || Rule.Chance > 1.f
            || Rule.MinQuantity <= 0 || Rule.MinQuantity > Rule.MaxQuantity) {
            Reject(FString::Printf(TEXT("Invalid possession %s. Choose a unique item, ")
                TEXT("set a positive probability up to one and order the positive quantities."), *Path.ToString()));
        }
        Items.Add(Path);
    }
    if (AnchorPurpose == EMythicSpawnPointPurpose::Enemy && Archetype.RequiredFactionTags.Num() != 1) {
        Reject(TEXT("An enemy role needs exactly one host faction for camps and ambushes."));
    }
}
