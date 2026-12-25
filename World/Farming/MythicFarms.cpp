#include "World/Farming/MythicFarms.h"

#include "Engine/World.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Itemization/Inventory/Fragments/Passive/SeedFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/MythicLootSettings.h"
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
#include "World/LivingWorld/Factions/FactionDatabase.h"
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
FMythicWorldActionOffer* AddFarmOffer(const TSoftObjectPtr<UMythicContextActionDefinition>& Action, const FMythicActionEffect& Effect,
    FGameplayTag Reason, TArray<FMythicWorldActionOffer>& Offers) {
    return Action.IsValid() ? &Offers.Emplace_GetRef(*Action, Effect).Refuse(Reason) : nullptr;
}

FMythicActionEffect FindYield(const UMythicCropDefinition& Crop, const FMythicOwnership& Owner) {
    return FMythicActionEffect::Gives(Crop.FindRewards(EMythicYieldQuality::Common)).Against(Owner);
}

bool IsFertilizer(const FMythicCarriedStack& Stack) {
    return Stack.Types.HasTag(TAG_Item_Fertilizer);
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

const UMythicCropDefinition* UMythicFarms::CheckSeed(const FMythicParticipant& User, const FMythicCarriedStack& Stack, FGameplayTag& Reason) const {
    const auto* Crop = USeedFragment::FindCrop(Stack.Definition);
    if (!Crop) return nullptr;
    const auto* Weather = GetWorld()->GetSubsystem<UMythicEnvironmentSubsystem>();
    if (!FMythicFarmingRules::CanPlantInSeason(Crop->AllowedSeasonTags, Weather ? Weather->GetSeasonTag() : FGameplayTag())) {
        Reason = CONTEXT_ACTION_REASON_OUT_OF_SEASON;
    } else if (User.GetLevel(Crop->FarmingProficiency) < Crop->MinFarmingLevelToPlant) {
        Reason = CONTEXT_ACTION_REASON_UNSKILLED;
    } else {
        Reason = {};
    }
    return Crop;
}

const FRewardsToGive* UMythicFarms::FindHoney(const FVector& Place, const UMythicBeehiveComponent& Settings) const {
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
    return Best == INDEX_NONE ? nullptr : &Settings.Varieties[Best].Rewards;
}

FMythicEntityId UMythicFarms::FindBody(const FVector& Place) const {
    return Living->GetCorpses()->FindNearest(Place, GetFarmRules().GraveburyRadius);
}

int32 UMythicFarms::CountUnits(const FMythicEntityId& Id, const UMythicBeehiveComponent& Settings) const {
    const auto* Hive = Hives.Find(Id);
    return Hive ? Hive->Units : Settings.Capacity;
}

void UMythicFarms::OfferPlot(const FMythicParticipant& User, const FMythicEntityId& Id, const FMythicWorldSite& Site,
    TArray<FMythicWorldActionOffer>& Offers) const {
    const auto& Actions = GetFarmActions();
    const auto& Owner = CastChecked<UMythicFarmPlotComponent>(Site.Settings.Get())->Ownership;
    const auto* Plot = Plots.Find(Id);
    const auto* Crop = Plot ? USeedFragment::FindCrop(Plot->Seed) : nullptr;
    // Soil whose seed left the game is bare again.
    if (!Crop) {
        TOptional<FGameplayTag> Reason;
        const UMythicCropDefinition* Sown = nullptr;
        User.VisitCarried([&](const FMythicCarriedStack& Stack) {
            FGameplayTag Refusal;
            if (const auto* Seed = CheckSeed(User, Stack, Refusal)) {
                Sown = Seed;
                Reason = Refusal;
            }
            return !Reason || Reason->IsValid();
        });
        auto* Offer = AddFarmOffer(Actions.Plant, Sown ? FMythicActionEffect::Grows(FindYield(*Sown, Owner)) : FMythicActionEffect::ChangesNothing(),
            Reason.Get({}), Offers);
        if (Offer && !Reason) {
            Offer->Require(User, [](const FMythicCarriedStack& Stack) { return USeedFragment::FindCrop(Stack.Definition) != nullptr; }, 1,
                CONTEXT_ACTION_REASON_NO_ITEM);
        }
        if (const auto Body = Plot ? FMythicEntityId() : FindBody(Site.Pose.GetLocation()); Body.IsValid()) {
            const auto Side = Living->GetFactionDatabase()->FindFactionId(Living->GetCorpses()->Find(Body)->Faction);
            AddFarmOffer(Actions.Bury, FMythicActionEffect::LaysToRest(Side), {}, Offers);
        }
    } else if (Plot->bWithered) {
        AddFarmOffer(Actions.Clear, FMythicActionEffect::Gives(Crop->WitheredHarvestRewards).Against(Owner), {}, Offers);
    } else if (IsRipe(*Plot)) {
        AddFarmOffer(Actions.Harvest, FindYield(*Crop, Owner), {}, Offers);
    } else {
        const bool bThirsty = Plot->Moisture < GetFarmRules().WaterBelowMoisture;
        const auto Growth = FMythicActionEffect::Grows(FindYield(*Crop, Owner));
        AddFarmOffer(Actions.Water, Growth, bThirsty ? FGameplayTag() : CONTEXT_ACTION_REASON_UNAVAILABLE.GetTag(), Offers);
        if (auto* Offer = Plot->Fertilizer.IsValid() ? nullptr : AddFarmOffer(Actions.Fertilize, Growth, {}, Offers)) {
            Offer->Require(User, IsFertilizer, 1, CONTEXT_ACTION_REASON_NO_ITEM);
        }
    }
}

void UMythicFarms::GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const {
    const auto* Site = Living->GetSites()->Find(Subject);
    if (!Site || !User.HasHands()) return;
    if (Cast<UMythicFarmPlotComponent>(Site->Settings.Get())) {
        OfferPlot(User, Subject, *Site, Offers);
    } else if (const auto* Hive = Cast<UMythicBeehiveComponent>(Site->Settings.Get())) {
        const auto* Honey = FindHoney(Site->Pose.GetLocation(), *Hive);
        auto Effect = FMythicActionEffect::Gives(Hive->Extra).Against(Hive->Ownership);
        if (Honey) Effect.And(*Honey);
        AddFarmOffer(GetFarmActions().Collect, Effect,
            CountUnits(Subject, *Hive) > 0 ? FGameplayTag() : CONTEXT_ACTION_REASON_UNAVAILABLE.GetTag(), Offers);
    }
}

void UMythicFarms::GatherChoices(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const {
    const auto* Site = Living->GetSites()->Find(Subject);
    const auto* Soil = Site && User.HasHands() ? Cast<UMythicFarmPlotComponent>(Site->Settings.Get()) : nullptr;
    const auto* Plot = Plots.Find(Subject);
    auto* Plant = GetFarmActions().Plant.Get();
    if (!Soil || !Plant || (Plot && USeedFragment::FindCrop(Plot->Seed))) return;
    for (const auto* Seed : USeedFragment::GetSeeds()) {
        FGameplayTag Refusal;
        const auto* Crop = CheckSeed(User, FMythicCarriedStack::Of(*Seed), Refusal);
        if (!Crop || Refusal.IsValid()) continue;
        auto& Offer = Offers.Emplace_GetRef(*Plant, FMythicActionEffect::Grows(FindYield(*Crop, Soil->Ownership)));
        Offer.Choice.Goods = Seed->GetFName();
        Offer.Require(User, [Seed](const FMythicCarriedStack& Stack) { return Stack.Definition == Seed; }, 1, CONTEXT_ACTION_REASON_NO_ITEM);
    }
}

bool UMythicFarms::Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer, FGameplayTag&) {
    // Rewards can add sites, which would move this one.
    const auto Site = *Living->GetSites()->Find(Subject);
    if (const auto* Hive = Cast<UMythicBeehiveComponent>(Site.Settings.Get())) {
        Collect(User, Subject, Site, *Hive);
        return true;
    }
    const auto& Actions = GetFarmActions();
    if (Offer.Definition == Actions.Harvest.Get() || Offer.Definition == Actions.Clear.Get()) {
        Harvest(User, Subject, Site);
        return true;
    }
    auto& Plot = Plots.FindOrAdd(Subject);
    Plot.Place = Site.Pose.GetLocation();
    if (Offer.Definition == Actions.Plant.Get()) {
        Plant(User, Plot, Offer.Choice.Goods);
        ShowCrop(Subject);
    } else if (Offer.Definition == Actions.Bury.Get()) {
        Bury(User, Plot);
    } else if (Offer.Definition == Actions.Fertilize.Get()) {
        const auto Fertilizer = User.FindCarried(IsFertilizer);
        Plot.Fertilizer = Fertilizer->Types.Filter(FGameplayTagContainer(TAG_Item_Fertilizer)).Last();
        User.Consume(*Fertilizer, 1);
    } else {
        Plot.Moisture = 1.f;
        Plot.DrySeconds = 0.f;
    }
    return true;
}

void UMythicFarms::Plant(FMythicParticipant& User, FPlot& Plot, FName Chosen) const {
    const auto Seed = User.FindCarried([&](const FMythicCarriedStack& Stack) {
        FGameplayTag Reason;
        return (Chosen.IsNone() || Stack.Definition->GetFName() == Chosen) && CheckSeed(User, Stack, Reason) && !Reason.IsValid();
    });
    FPlot Planted;
    Planted.Place = Plot.Place;
    Planted.Essence = Plot.Essence;
    Planted.Seed = Seed->Definition->GetPrimaryAssetId().PrimaryAssetName;
    Plot = Planted;
    User.Consume(*Seed, 1);
}

void UMythicFarms::Bury(FMythicParticipant& User, FPlot& Plot) const {
    auto& Bodies = *Living->GetCorpses();
    const auto Body = FindBody(Plot.Place);
    const auto Kind = Bodies.Find(Body)->Kind;
    Plot.Essence = Kind.IsValid() ? Kind : TAG_Farming_GraveEssence.GetTag();
    Bodies.Remove(Body);
    User.Record(TAG_Stat_Farming_Graveblooms);
}

void UMythicFarms::Harvest(FMythicParticipant& User, const FMythicEntityId& Id, const FMythicWorldSite& Site) {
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
    User.Steal(CastChecked<UMythicFarmPlotComponent>(Site.Settings.Get())->Ownership, Site.Anchor, Id);
    if (Grown.bWithered) {
        User.Receive(Crop.WitheredHarvestRewards);
        return;
    }

    const auto& Rules = GetFarmRules();
    const int32 Level = User.GetLevel(Crop.FarmingProficiency);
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
    for (int32 Index = 0; Index < Yield; ++Index) User.Receive(Rewards);

    const bool bLearns = Crop.XpNoGainAtOrAboveFarmingLevel <= 0 || Level < Crop.XpNoGainAtOrAboveFarmingLevel;
    if (Crop.FarmingProficiency && Crop.FarmingXPOnHarvest > 0.f && bLearns) {
        FGameplayTagContainer Work(TAG_Farming_Stage_Mature);
        Work.AddTag(FGameplayTag::RequestGameplayTag(FMythicYieldQuality::QualityTagName(Quality)));
        User.Learn(Crop.FarmingProficiency, Crop.FarmingXPOnHarvest, Work);
    }
    User.Record(TAG_Stat_Farming_Harvests);
}

void UMythicFarms::Collect(FMythicParticipant& User, const FMythicEntityId& Id, const FMythicWorldSite& Site,
    const UMythicBeehiveComponent& Settings) {
    const int32 Units = CountUnits(Id, Settings);
    Hives.Add(Id, {0, 0.f, UMythicClockSubsystem::Now(*GetWorld())});
    User.Steal(Settings.Ownership, Site.Anchor, Id);
    const auto* Honey = FindHoney(Site.Pose.GetLocation(), Settings);
    for (int32 Index = 0; Honey && Index < Units; ++Index) User.Receive(*Honey);
    User.Receive(Settings.Extra);

    const bool bLearns = Settings.XpNoGainAtOrAboveLevel <= 0 || User.GetLevel(Settings.Proficiency) < Settings.XpNoGainAtOrAboveLevel;
    if (Settings.Proficiency && bLearns) User.Learn(Settings.Proficiency, Settings.ExperiencePerUnit * Units);
    User.Record(TAG_Stat_Beekeeping_HoneyCollected, Units);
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
