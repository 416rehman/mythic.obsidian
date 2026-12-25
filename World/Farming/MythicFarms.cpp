#include "World/Farming/MythicFarms.h"

#include "Engine/World.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Itemization/Inventory/Fragments/Passive/SeedFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicLootSettings.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Utility/MythicArchive.h"
#include "World/Camping/MythicInfluenceSourceComponent.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpses.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/Farming/MythicApiaryRules.h"
#include "World/Farming/MythicBeehiveComponent.h"
#include "World/Farming/MythicCropDefinition.h"
#include "World/Farming/MythicCropLook.h"
#include "World/Farming/MythicFarmPlotComponent.h"
#include "World/Farming/MythicFarmingRules.h"
#include "World/Farming/MythicTags_Farming.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Pressure/MythicRegionalPressureSubsystem.h"
#include "World/LivingWorld/Pressure/MythicTags_Pressure.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicFarms)

namespace {
const FMythicFarmingConfig& GetFarmRules() {
    return GetDefault<UMythicWorldSimulationSettings>()->Farming;
}

const FMythicFarmActions& GetFarmActions() {
    return GetFarmRules().Actions;
}

bool IsRipe(const UMythicFarms::FPlot& Plot) {
    const auto* Crop = USeedFragment::FindCrop(Plot.Seed);
    return Crop && !Plot.bWithered && Plot.Stage >= Crop->GetMatureStageIndex();
}

TOptional<FMythicCropLook> FindLook(const UMythicFarms::FPlot* Plot) {
    if (!Plot || !USeedFragment::FindCrop(Plot->Seed)) return {};
    return FMythicCropLook{Plot->Seed, static_cast<uint8>(FMath::Min<int32>(Plot->Stage, MAX_uint8)), Plot->bWithered};
}

/** Offers an action, or says why it cannot be done when Reason is set. */
void AddFarmOffer(const TSoftObjectPtr<UMythicContextActionDefinition>& Action, FGameplayTag Reason, TArray<FMythicContextActionOffer>& Offers) {
    if (!Action.IsValid()) return;
    auto& Offer = Offers.AddDefaulted_GetRef();
    Offer.Definition = Action.Get();
    Offer.Availability = Reason.IsValid() ? EMythicContextActionAvailability::UnavailableWithReason : EMythicContextActionAvailability::Available;
    Offer.UnavailableReasonTag = Reason;
}

bool IsFarmAction(const TSoftObjectPtr<UMythicContextActionDefinition>& Definition, FGameplayTag Action) {
    return Definition.IsValid() && Definition->ActionTag == Action;
}

void RecordFarmStat(const AMythicPlayerController& Player, FGameplayTag Stat, int32 Amount = 1) {
    const auto* State = Player.GetPlayerState<AMythicPlayerState>();
    if (auto* Ledger = State ? State->GetStatLedgerComponent() : nullptr) Ledger->RecordStat(Stat, Amount);
}
}

void UMythicFarms::Initialize(UMythicLivingWorldSubsystem& InLiving) {
    Living = &InLiving;
    GetFarmActions().ForEach([this](const TCHAR*, const TSoftObjectPtr<UMythicContextActionDefinition>& Action) {
        LoadedActions.Add(Action.LoadSynchronous());
    });
}

void UMythicFarms::Start() {
    CheckedAt = UMythicClockSubsystem::Now(*GetWorld());
    Living->GetSites()->OnArrived.AddUObject(this, &ThisClass::OnSiteArrived);
    Cadence = UMythicClockSubsystem::RegisterWorldCadence(GetWorld(), GetDefault<UMythicClockSettings>()->FarmingCadenceId, {},
        FSimpleDelegate::CreateUObject(this, &ThisClass::Update));
}

void UMythicFarms::Stop() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), Cadence);
    if (auto* Sites = Living->GetSites()) Sites->OnArrived.RemoveAll(this);
}

void UMythicFarms::OnSiteArrived(const FMythicEntityId& Id) {
    if (Plots.Contains(Id)) ShowCrop(Id);
    const auto* Site = Living->GetSites()->Find(Id);
    // A hive that a player puts down starts empty, or packing it up would fill it.
    if (Site && !Site->Item.IsNone() && Cast<UMythicBeehiveComponent>(Site->Settings.Get()) && !Hives.Contains(Id)) {
        Hives.Add(Id).CheckedAt = UMythicClockSubsystem::Now(*GetWorld());
    }
}

void UMythicFarms::ShowCrop(const FMythicEntityId& Id) const {
    Living->GetSites()->ShowCrop(Id, FindLook(Plots.Find(Id)));
}

void UMythicFarms::Forget(const FMythicEntityId& Id) {
    Plots.Remove(Id);
    Hives.Remove(Id);
}

void UMythicFarms::Update() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicFarms_Update);
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    const float Seconds = static_cast<float>(FMath::Max(0., Now - CheckedAt));
    CheckedAt = Now;
    const auto* Weather = GetWorld()->GetSubsystem<UMythicEnvironmentSubsystem>();
    const bool bRaining = Weather && GetFarmRules().bRainRefillsMoisture && Weather->MatchesWeather(Environment_Weather_Rain);
    auto* Pressure = GetWorld()->GetSubsystem<UMythicRegionalPressureSubsystem>();
    const float Lure = Seconds * GetDefault<UMythicWorldSimulationSettings>()->RegionalPressure.FarmPressurePerMaturePlotPerSecond;
    for (auto& [Id, Plot] : Plots) {
        // Crops that stay on the field draw raiders.
        if (Pressure && IsRipe(Plot)) Pressure->AddPressure(Plot.Place, TAG_Pressure_Farm, Lure);
        const auto Before = FindLook(&Plot);
        Grow(Plot, Seconds, bRaining);
        if (FindLook(&Plot) != Before) ShowCrop(Id);
    }
    for (auto It = Hives.CreateIterator(); It; ++It) {
        const auto* Site = Living->GetSites()->Find(It.Key());
        const auto* Settings = Site ? Cast<UMythicBeehiveComponent>(Site->Settings.Get()) : nullptr;
        if (!Settings) continue;
        Fill(It.Value(), *Settings, Now);
        if (Site->Item.IsNone() && It.Value().Units >= Settings->Capacity) It.RemoveCurrent();
    }
}

void UMythicFarms::Grow(FPlot& Plot, float Seconds, bool bRaining) const {
    const auto* Crop = USeedFragment::FindCrop(Plot.Seed);
    if (!Crop || Seconds <= 0.f) return;
    const auto& Rules = GetFarmRules();
    const bool bWatered = bRaining || UMythicInfluenceSourceComponent::GetTotalInfluenceAt(GetWorld(), Plot.Place, TAG_Influence_Irrigation) > 0.f;
    const float Before = Plot.Moisture;
    float Wet = Seconds;
    if (bWatered) {
        Plot.Moisture = 1.f;
        Plot.DrySeconds = 0.f;
    } else {
        const auto Soil = FMythicFarmingRules::SampleMoistureWindow(Before, Seconds, Rules.MoistureDecayPerSecond, Rules.WetMoistureThreshold);
        Plot.Moisture = Soil.NewMoisture;
        Plot.DrySeconds = Soil.NewMoisture > 0.f ? 0.f : Plot.DrySeconds + Soil.DrySeconds;
        Wet = Soil.WetSeconds;
    }
    const int32 Mature = Crop->GetMatureStageIndex();
    if (Plot.bWithered || Plot.Stage >= Mature) return;
    Plot.GrowSeconds += Seconds;
    Plot.WetSeconds += Wet;
    if (FMythicFarmingRules::WitherCheck(Plot.DrySeconds, Rules.WitherAfterDrySeconds)) {
        Plot.bWithered = true;
        return;
    }
    Plot.StageSeconds += Seconds * FMythicFarmingRules::GrowthTimeScale((Before + Plot.Moisture) / 2.f, Rules.DryGrowthSpeedMultiplier);
    // Sleep can carry a crop through several stages at once.
    while (Plot.Stage < Mature && Plot.StageSeconds >= Crop->StageDurations[Plot.Stage]) {
        Plot.StageSeconds -= Crop->StageDurations[Plot.Stage++];
    }
}

void UMythicFarms::Fill(FHive& Hive, const UMythicBeehiveComponent& Settings, double Now) const {
    const auto* Weather = GetWorld()->GetSubsystem<UMythicEnvironmentSubsystem>();
    const bool bResting = Settings.bRestsInSnow && Weather && Weather->MatchesWeather(Environment_Weather_Snow);
    const auto Honey = FMythicApiaryRules::AccrueUnits(Hive.Progress, static_cast<float>(FMath::Max(0., Now - Hive.CheckedAt)),
        bResting ? 0.f : 1.f, Settings.SecondsPerUnit, Hive.Units, Settings.Capacity);
    Hive = {Honey.StoredUnits, Honey.CarryoverSeconds, Now};
}

void UMythicFarms::VisitRipe(TFunctionRef<void(const FVector&)> Visit) const {
    for (const auto& [Id, Plot] : Plots) {
        if (IsRipe(Plot)) Visit(Plot.Place);
    }
}

int32 UMythicFarms::Trample(int32 Stages, TFunctionRef<bool(const FVector&)> IsHit) {
    int32 Count = 0;
    for (auto& [Id, Plot] : Plots) {
        if (Plot.bWithered || Plot.Stage == 0 || !IsHit(Plot.Place)) continue;
        Plot.Stage = FMath::Max(0, Plot.Stage - Stages);
        Plot.StageSeconds = 0.f;
        ShowCrop(Id);
        ++Count;
    }
    return Count;
}

UMythicItemInstance* UMythicFarms::FindSeed(const AMythicPlayerController& Player, FGameplayTag& Reason) const {
    Reason = CONTEXT_ACTION_REASON_NO_ITEM;
    const auto* Weather = GetWorld()->GetSubsystem<UMythicEnvironmentSubsystem>();
    const auto Season = Weather ? Weather->GetSeasonTag() : FGameplayTag();
    auto* Seed = Player.FindCarriedItem([&](UMythicItemInstance& Item) {
        const auto* Crop = USeedFragment::FindCrop(Item.GetItemDefinition());
        if (!Crop) return false;
        if (!FMythicFarmingRules::CanPlantInSeason(Crop->AllowedSeasonTags, Season)) {
            Reason = CONTEXT_ACTION_REASON_OUT_OF_SEASON;
        } else if (UProficiencyComponent::FindLevel(Player, Crop->FarmingProficiency) < Crop->MinFarmingLevelToPlant) {
            Reason = CONTEXT_ACTION_REASON_UNSKILLED;
        } else {
            return true;
        }
        return false;
    });
    if (Seed) Reason = {};
    return Seed;
}

UMythicItemInstance* UMythicFarms::FindFertilizer(const AMythicPlayerController& Player) {
    return Player.FindCarriedItem([](UMythicItemInstance& Item) { return Item.HasTypeTag(TAG_Item_Fertilizer); });
}

FMythicEntityId UMythicFarms::FindBody(const FVector& Place) const {
    return Living->GetCorpses()->FindNearest(Place, GetFarmRules().GraveburyRadius);
}

int32 UMythicFarms::CountUnits(const FMythicEntityId& Id, const UMythicBeehiveComponent& Settings) const {
    const auto* Hive = Hives.Find(Id);
    return Hive ? Hive->Units : Settings.Capacity;
}

void UMythicFarms::OfferPlot(const AMythicPlayerController& Player, const FMythicEntityId& Id, const FMythicWorldSite& Site,
    TArray<FMythicContextActionOffer>& Offers) const {
    const auto& Actions = GetFarmActions();
    const auto* Plot = Plots.Find(Id);
    // Soil whose seed left the game is bare again.
    if (!Plot || !USeedFragment::FindCrop(Plot->Seed)) {
        FGameplayTag Reason;
        FindSeed(Player, Reason);
        AddFarmOffer(Actions.Plant, Reason, Offers);
        if (!Plot && FindBody(Site.Pose.GetLocation()).IsValid()) AddFarmOffer(Actions.Bury, {}, Offers);
    } else if (Plot->bWithered) {
        AddFarmOffer(Actions.Clear, {}, Offers);
    } else if (IsRipe(*Plot)) {
        AddFarmOffer(Actions.Harvest, {}, Offers);
    } else {
        const bool bThirsty = Plot->Moisture < GetFarmRules().WaterBelowMoisture;
        AddFarmOffer(Actions.Water, bThirsty ? FGameplayTag() : CONTEXT_ACTION_REASON_UNAVAILABLE.GetTag(), Offers);
        if (!Plot->Fertilizer.IsValid() && FindFertilizer(Player)) AddFarmOffer(Actions.Fertilize, {}, Offers);
    }
}

void UMythicFarms::GatherContextActions_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
    TArray<FMythicContextActionOffer>& Offers) const {
    FMythicEntityId Id;
    const auto* Site = Living->GetSites()->Resolve(Subject, Id);
    const auto* Player = Cast<AMythicPlayerController>(Viewer);
    if (!Site || !Player) return;
    if (Cast<UMythicFarmPlotComponent>(Site->Settings.Get())) {
        OfferPlot(*Player, Id, *Site, Offers);
    } else if (const auto* Hive = Cast<UMythicBeehiveComponent>(Site->Settings.Get())) {
        AddFarmOffer(GetFarmActions().Collect, CountUnits(Id, *Hive) > 0 ? FGameplayTag() : CONTEXT_ACTION_REASON_UNAVAILABLE.GetTag(), Offers);
    }
}

bool UMythicFarms::CanExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
    FGameplayTag Action, int64, FGameplayTag& Failure) const {
    TArray<FMythicContextActionOffer> Offers;
    GatherContextActions_Implementation(Viewer, Subject, Offers);
    const auto* Offer = Offers.FindByPredicate([&Action](const FMythicContextActionOffer& Row) { return Row.GetActionTag() == Action; });
    Failure = Offer ? Offer->UnavailableReasonTag : CONTEXT_ACTION_REASON_UNAVAILABLE.GetTag();
    return !Failure.IsValid();
}

bool UMythicFarms::ExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
    FGameplayTag Action, int64 Revision, FGameplayTag& Failure) {
    if (!CanExecuteContextAction_Implementation(Viewer, Subject, Action, Revision, Failure)) return false;
    auto& Player = *CastChecked<AMythicPlayerController>(Viewer);
    FMythicEntityId Id;
    // Rewards can add sites, which would move this one.
    const auto Site = *Living->GetSites()->Resolve(Subject, Id);
    if (const auto* Hive = Cast<UMythicBeehiveComponent>(Site.Settings.Get())) {
        Collect(Player, Id, Site, *Hive);
        return true;
    }
    const auto& Actions = GetFarmActions();
    if (IsFarmAction(Actions.Harvest, Action) || IsFarmAction(Actions.Clear, Action)) {
        Harvest(Player, Id, Site);
        return true;
    }
    auto& Plot = Plots.FindOrAdd(Id);
    Plot.Place = Site.Pose.GetLocation();
    if (IsFarmAction(Actions.Plant, Action)) {
        Plant(Player, Plot);
        ShowCrop(Id);
    } else if (IsFarmAction(Actions.Bury, Action)) {
        Bury(Player, Plot);
    } else if (IsFarmAction(Actions.Fertilize, Action)) {
        auto* Item = FindFertilizer(Player);
        FGameplayTagContainer Types;
        Item->AppendTypeTags(Types, TAG_Item_Fertilizer);
        Plot.Fertilizer = Types.Last();
        Item->ConsumeItem(1);
    } else {
        Plot.Moisture = 1.f;
        Plot.DrySeconds = 0.f;
    }
    return true;
}

void UMythicFarms::Plant(AMythicPlayerController& Player, FPlot& Plot) const {
    FGameplayTag Reason;
    auto* Seed = FindSeed(Player, Reason);
    FPlot Planted;
    Planted.Place = Plot.Place;
    Planted.Essence = Plot.Essence;
    Planted.Seed = Seed->GetItemDefinition()->GetPrimaryAssetId().PrimaryAssetName;
    Plot = Planted;
    Seed->ConsumeItem(1);
}

void UMythicFarms::Bury(AMythicPlayerController& Player, FPlot& Plot) const {
    auto& Bodies = *Living->GetCorpses();
    const auto Body = FindBody(Plot.Place);
    const auto Kind = Bodies.Find(Body)->Kind;
    Plot.Essence = Kind.IsValid() ? Kind : TAG_Farming_GraveEssence.GetTag();
    Bodies.Remove(Body);
    RecordFarmStat(Player, TAG_Stat_Farming_Graveblooms);
}

void UMythicFarms::Harvest(AMythicPlayerController& Player, const FMythicEntityId& Id, const FMythicWorldSite& Site) {
    // Take the crop off the plot before anything reacts to the harvest.
    const auto Grown = Plots.FindAndRemoveChecked(Id);
    const auto& Crop = *USeedFragment::FindCrop(Grown.Seed);
    if (!Grown.bWithered && Crop.bRegrowable) {
        FPlot Next;
        Next.Place = Grown.Place;
        Next.Seed = Grown.Seed;
        Next.Moisture = Grown.Moisture;
        Next.Stage = FMath::Clamp(Crop.RegrowToStage, 0, Crop.GetMatureStageIndex());
        Plots.Add(Id, Next);
    }
    ShowCrop(Id);
    MythicTheftCrime::TrySubmitTheft(&Player, CastChecked<UMythicFarmPlotComponent>(Site.Settings.Get())->Ownership, Site.Anchor, Id);
    if (Grown.bWithered) {
        Crop.WitheredHarvestRewards.GiveToPack(Player);
        return;
    }

    const auto& Rules = GetFarmRules();
    const int32 Level = UProficiencyComponent::FindLevel(Player, Crop.FarmingProficiency);
    const auto* Weather = GetWorld()->GetSubsystem<UMythicEnvironmentSubsystem>();
    const auto Season = Weather ? Weather->GetSeasonTag() : FGameplayTag();
    int32 NearHives = 0;
    Living->GetSites()->VisitNear(Grown.Place, Rules.HiveReach, [&NearHives](const FMythicEntityId&, const FMythicWorldSite& Near) {
        NearHives += Near.Settings.IsValid() && Near.Settings->IsA<UMythicBeehiveComponent>();
        return true;
    });
    FMythicCropQualityInputs Care;
    Care.WetUptimeFraction = FMythicFarmingRules::WetUptimeFraction(Grown.WetSeconds, Grown.GrowSeconds);
    Care.bFertilized = Grown.Fertilizer.IsValid();
    Care.bGraveEssence = Grown.Essence.IsValid();
    Care.PollinationMagnitude = NearHives;
    Care.bSeasonMatch = Crop.PreferredSeasonTag.IsValid() && Crop.PreferredSeasonTag == Season;
    Care.FarmingLevel = Level;
    // Loading the world again does not change what a plant gives.
    const FRandomStream Roll(HashCombineFast(GetTypeHash(Id), GetTypeHash(Grown.GrowSeconds)));
    const auto Quality = FMythicFarmingRules::ComputeCropQuality(Care, GetDefault<UMythicLootSettings>()->YieldQuality, Rules, Roll.GetFraction());
    const int32 Base = Roll.RandRange(FMath::Min(Crop.YieldMin, Crop.YieldMax), FMath::Max(Crop.YieldMin, Crop.YieldMax));
    const int32 Yield = FMath::Max(1, FMythicFarmingRules::ComputeHarvestYield(Base, Level, Crop.YieldBonusPerFarmingLevel, Roll.GetFraction()))
        + FMythicFarmingRules::PollinationBonusYield(NearHives, Rules, Roll.GetFraction());
    const auto& Rewards = Crop.FindRewards(Quality);
    for (int32 Index = 0; Index < Yield; ++Index) Rewards.GiveToPack(Player);

    const bool bLearns = Crop.XpNoGainAtOrAboveFarmingLevel <= 0 || Level < Crop.XpNoGainAtOrAboveFarmingLevel;
    auto* Tracks = Player.GetProficiencyComponent();
    if (Tracks && Crop.FarmingProficiency && Crop.FarmingXPOnHarvest > 0.f && bLearns) {
        FGameplayTagContainer Work(TAG_Farming_Stage_Mature);
        Work.AddTag(FGameplayTag::RequestGameplayTag(FMythicYieldQuality::QualityTagName(Quality)));
        Tracks->GrantProficiencyXPWithContext(Crop.FarmingProficiency, Crop.FarmingXPOnHarvest, Work);
    }
    RecordFarmStat(Player, TAG_Stat_Farming_Harvests);
}

void UMythicFarms::Collect(AMythicPlayerController& Player, const FMythicEntityId& Id, const FMythicWorldSite& Site,
    const UMythicBeehiveComponent& Settings) {
    const int32 Units = CountUnits(Id, Settings);
    Hives.Add(Id, {0, 0.f, UMythicClockSubsystem::Now(*GetWorld())});
    const FVector Place = Site.Pose.GetLocation();
    MythicTheftCrime::TrySubmitTheft(&Player, Settings.Ownership, Site.Anchor, Id);

    TSet<FGameplayTag> Around;
    Living->GetSites()->VisitNear(Place, GetFarmRules().HiveReach, [this, &Around](const FMythicEntityId& Near, const FMythicWorldSite&) {
        const auto* Plot = Plots.Find(Near);
        const auto* Crop = Plot && !Plot->bWithered ? USeedFragment::FindCrop(Plot->Seed) : nullptr;
        if (Crop && Crop->CropTypeTag.IsValid()) Around.Add(Crop->CropTypeTag);
        return true;
    });
    TArray<int32> Needs;
    for (const auto& Row : Settings.Varieties) Needs.Add(Row.MinDistinctCropTypes);
    const int32 Best = FMythicApiaryRules::ResolveHoneyVariety(Around.Num(), Needs);
    for (int32 Index = 0; Best != INDEX_NONE && Index < Units; ++Index) Settings.Varieties[Best].Rewards.GiveToPack(Player);
    Settings.Extra.GiveToPack(Player);

    const bool bLearns = Settings.XpNoGainAtOrAboveLevel <= 0 || UProficiencyComponent::FindLevel(Player, Settings.Proficiency) < Settings.XpNoGainAtOrAboveLevel;
    auto* Tracks = Player.GetProficiencyComponent();
    if (Tracks && Settings.Proficiency && bLearns) Tracks->GrantProficiencyXP(Settings.Proficiency, Settings.ExperiencePerUnit * Units);
    RecordFarmStat(Player, TAG_Stat_Beekeeping_HoneyCollected, Units);
}

bool UMythicFarms::CaptureCheckpoint(FCheckpoint& Pending) const {
    Pending = {CheckedAt, Plots, Hives};
    return true;
}

void UMythicFarms::SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending) {
    int32 Version = SaveVersion;
    Ar << Version << Pending.CheckedAt;
    if (Version != SaveVersion) {
        Ar.SetError();
        return;
    }
    constexpr int64 IdBytes = sizeof(uint8) + sizeof(FGuid);
    auto PlotRows = Pending.Plots.Array();
    // Three lengths of names, a stage, five numbers and a switch.
    MythicArchive::VisitRows(Ar, PlotRows, IdBytes + 3 * sizeof(double) + 3 * sizeof(int32) + sizeof(int32) + 5 * sizeof(float) + sizeof(uint32),
        [&Ar](TPair<FMythicEntityId, FPlot>& Row) {
            auto& [Id, Plot] = Row;
            Id.SerializeAuthority(Ar);
            Ar << Plot.Place;
            MythicArchive::VisitName(Ar, Plot.Seed);
            Ar << Plot.Stage << Plot.StageSeconds << Plot.Moisture << Plot.WetSeconds << Plot.GrowSeconds << Plot.DrySeconds << Plot.bWithered;
            MythicArchive::VisitTag(Ar, Plot.Fertilizer);
            MythicArchive::VisitTag(Ar, Plot.Essence);
            if (!Id.IsValid() || Plot.Place.ContainsNaN() || Plot.Stage < 0) Ar.SetError();
        });
    auto HiveRows = Pending.Hives.Array();
    MythicArchive::VisitRows(Ar, HiveRows, IdBytes + sizeof(int32) + sizeof(float) + sizeof(double), [&Ar](TPair<FMythicEntityId, FHive>& Row) {
        auto& [Id, Hive] = Row;
        Id.SerializeAuthority(Ar);
        Ar << Hive.Units << Hive.Progress << Hive.CheckedAt;
        if (!Id.IsValid() || Hive.Units < 0) Ar.SetError();
    });
    if (!Ar.IsLoading()) return;
    for (const auto& [Id, Plot] : PlotRows) Pending.Plots.Add(Id, Plot);
    for (const auto& [Id, Hive] : HiveRows) Pending.Hives.Add(Id, Hive);
}

void UMythicFarms::InstallCheckpoint(FCheckpoint&& Pending) {
    TSet<FMythicEntityId> Changed;
    Plots.GetKeys(Changed);
    CheckedAt = Pending.CheckedAt;
    Plots = MoveTemp(Pending.Plots);
    Hives = MoveTemp(Pending.Hives);
    for (const auto& [Id, Plot] : Plots) Changed.Add(Id);
    for (const auto& Id : Changed) ShowCrop(Id);
}

#if WITH_EDITOR
void FMythicFarmingConfig::FindProblems(TArray<FText>& Problems) const {
    Actions.ForEach([&Problems](const TCHAR* Name, const TSoftObjectPtr<UMythicContextActionDefinition>& Action) {
        if (Action.LoadSynchronous()) return;
        Problems.Add(FText::Format(NSLOCTEXT("MythicFarming", "NoAction", "Farming needs the action {0}, or players cannot do it."), FText::FromString(Name)));
    });
}
#endif
