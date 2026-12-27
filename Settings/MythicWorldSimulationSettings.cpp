#include "Settings/MythicWorldSimulationSettings.h"

#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Vendor/MythicEconomyPricing.h"
#include "Mythic.h"
#include "System/MythicAssetManager.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

#if WITH_EDITOR
#include "GAS/Effects/MythicEffect.h"
#include "GAS/MythicEffectProjection.h"
#include "Misc/DataValidation.h"
#include "Settings/MythicClockSettings.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#endif

void UMythicWorldSimulationSettings::GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const {
    if (!FactionSettings.IsNull()) {
        OutPaths.Add(FactionSettings.ToSoftObjectPath());
    }
    if (!TerritorySettings.IsNull()) {
        OutPaths.Add(TerritorySettings.ToSoftObjectPath());
    }
    if (!SettlementSettings.IsNull()) {
        OutPaths.Add(SettlementSettings.ToSoftObjectPath());
    }
}

#if WITH_EDITOR
EDataValidationResult UMythicWorldSimulationSettings::IsDataValid(FDataValidationContext &Context) const {
    EDataValidationResult Result = Super::IsDataValid(Context);
    const auto Kinds = MythicNpcSpawner::LoadKinds(MythicNpcSpawner::EAudit::LoadAssets);
    const auto Roles = MythicNpcSpawner::LoadRoles(FactionSettings.LoadSynchronous(), Kinds.RoleKind, MythicNpcSpawner::EAudit::LoadAssets);
    Context.AddMessage(EMessageSeverity::Info, FText::FromString(Roles.Report()));
    for (const FString &Error : Roles.Errors) {
        Context.AddError(FText::FromString(Error));
    }
    TArray<FText> Problems;
    Bodies.FindProblems(Problems);
    Cemetery.FindProblems(Problems);
    Farming.FindProblems(Problems);
    Demographics.FindProblems(Problems);
    FindInfluenceProblems(Problems);
    for (const FText &Problem : Problems) {
        Context.AddError(Problem);
    }
    if (!Roles.Errors.IsEmpty() || !Problems.IsEmpty()) {
        Result = EDataValidationResult::Invalid;
    }
    return Result == EDataValidationResult::Invalid ? Result : EDataValidationResult::Valid;
}
#endif

#if WITH_EDITOR
void UMythicWorldSimulationSettings::FindInfluenceProblems(TArray<FText> &Problems) const {
    const auto Report = [&Problems](FGameplayTag Tag, const FText &Problem) {
        Problems.Add(FText::Format(NSLOCTEXT("MythicInfluence", "Rule", "Influences, {0}: {1}"), FText::FromString(Tag.ToString()), Problem));
    };
    const auto &Cadences = GetDefault<UMythicClockSettings>()->Cadences;
    const int32 Exposure = GetDefault<UMythicClockSettings>()->FindCadence(ExposureCadenceId);
    TSet<FGameplayTag> Seen;
    for (const auto &Rule : Influences) {
        bool bAgain = false;
        Seen.Add(Rule.Tag, &bAgain);
        if (bAgain || !Rule.Tag.IsValid()) Report(Rule.Tag, NSLOCTEXT("MythicInfluence", "Once", "Every row needs a tag of its own."));
        if (Rule.Status.IsValid() && (!Cadences.IsValidIndex(Exposure) || Rule.StatusSeconds <= Cadences[Exposure].IntervalSeconds)) {
            Report(Rule.Tag, NSLOCTEXT("MythicInfluence", "Short", "Status Seconds must be longer than the interval of the Exposure cadence, or the status stops between two passes."));
        }
        const TSubclassOf<UMythicEffect> Effect = Rule.Effect.LoadSynchronous();
        if (Rule.Effect.IsNull()) continue;
        const auto Unsupported = Effect ? MythicEffectTranslation::UnsupportedHold(*Effect.GetDefaultObject(), true)
            : NSLOCTEXT("MythicInfluence", "Missing", "Its effect no longer exists.");
        if (!Unsupported.IsEmpty()) Report(Rule.Tag, Unsupported);
    }
    for (const auto &Influence : AroundPlayers) {
        if (!Influence.IsValid()) Report(Influence.Tag, NSLOCTEXT("MythicInfluence", "Around", "Around Players needs a tag, a radius above zero and a strength above zero."));
    }
}

void FMythicWorldSimDemographicsConfig::FindProblems(TArray<FText> &Problems) const {
    if (PeoplePerResident < 1) {
        Problems.Add(NSLOCTEXT("MythicPopulation", "PeoplePerResident", "Demographics: People Per Resident must be at least 1."));
    }
    if (StarvingThreshold > MigrationFoodThreshold) {
        Problems.Add(NSLOCTEXT("MythicPopulation", "StarveFirst",
            "Demographics: Starving Threshold is above Migration Food Threshold, so people die of hunger before anybody leaves."));
    }
}
#endif

TOptional<EMythicResourceType> UMythicWorldSimulationSettings::FindReserve(const UItemDefinition& Goods) const {
    return FMythicEconomyPricing::ResourceForItem(FGameplayTagContainer(Goods.ItemType), GoodsReserves);
}

float FMythicSeasonalWeather::Weight(ESeason Season) const {
    switch (Season) {
    case ESeason::Spring: return Spring;
    case ESeason::Summer: return Summer;
    case ESeason::Autumn: return Autumn;
    case ESeason::Winter: return Winter;
    default: return 0;
    }
}

bool UMythicWorldSimulationSettings::LoadWeatherTypes(TArray<TObjectPtr<UWeatherType>> &OutAssets) const {
    check(IsInGameThread());
    if (WeatherTypes.IsEmpty() || !FMath::IsFinite(TransitionDurationInMins) || TransitionDurationInMins <= 0
        || !FMath::IsFinite(SeasonNewsSignificance) || !FMath::IsWithinInclusive(SeasonNewsSignificance, 0.f, 1.f)) {
        UE_LOG(Myth_Environment, Error, TEXT("Check weather types, transition duration and season news significance in Mythic World Simulation."));
        return false;
    }

    // All rows must be available before the first simulation tick, even on maps without a sky.
    TArray<FSoftObjectPath> Paths;
    Paths.Reserve(WeatherTypes.Num());
    for (const auto &Row : WeatherTypes) {
        Paths.Add(Row.Asset.ToSoftObjectPath());
    }
    const TSharedPtr<FStreamableHandle> Load = UMythicAssetManager::GetStreamableManager().RequestSyncLoad(Paths);
    if (!Load || Load->HasError()) {
        UE_LOG(Myth_Environment, Error, TEXT("Could not load the weather assets configured in Mythic World Simulation."));
        return false;
    }

    OutAssets.Reset(WeatherTypes.Num());
    for (const auto &Row : WeatherTypes) {
        UWeatherType *Type = Row.Asset.Get();
        if (!Type || OutAssets.Contains(Type) || !Type->Tag.IsValid()
            || !FMath::IsFinite(Type->MinDurationInMinutes) || Type->MinDurationInMinutes <= 0
            || !FMath::IsFinite(Type->MaxDurationInMinutes) || Type->MaxDurationInMinutes < Type->MinDurationInMinutes) {
            UE_LOG(Myth_Environment, Error, TEXT("Missing, duplicate or invalid weather asset %s"), *Row.Asset.ToString());
            return false;
        }
        OutAssets.Add(Type);
    }
    return true;
}
