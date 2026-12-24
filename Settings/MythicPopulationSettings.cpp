#include "Settings/MythicPopulationSettings.h"

#include "Mass/MythicPopulationAdmission.h"
#include "MassEntityConfigAsset.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicClockSettings.h"
#if WITH_EDITOR
#include "Engine/DataTable.h"
#include "Misc/DataValidation.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#endif

int32 FMythicTerritoryPatrolConfig::Garrison(float Strength, float Influence, EMythicBiome Biome, bool bContested) const {
    const float* Scale = GarrisonByBiome.Find(Biome);
    const double Readiness = FMath::Clamp(Strength, 0.f, 1.f) * FMath::Clamp(Influence, 0.f, 1.f);
    const double Border = bContested ? FMath::Max(1.f, ContestedBorderSoldierMultiplier) : 1.;
    const double Demand = SoldiersPerControlledCell * Readiness * (Scale ? *Scale : 1.f) * Border;
    return FMath::CeilToInt32(FMath::Clamp(Demand, 0., double(MAX_int32)));
}

void UMythicPopulationSettings::GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const {
    auto AddIfSet = [&OutPaths](const FSoftObjectPath &Path) {
        if (Path.IsValid()) OutPaths.Add(Path);
    };
    AddIfSet(Agents.Template.ToSoftObjectPath());
    AddIfSet(StockAction.ToSoftObjectPath());
    AddIfSet(FeedAction.ToSoftObjectPath());
    AddIfSet(BreedAction.ToSoftObjectPath());
    AddIfSet(CollectAction.ToSoftObjectPath());
    AddIfSet(PackUpAction.ToSoftObjectPath());
    for (const auto& Pair : NpcTemplates) AddIfSet(Pair.Value.ToSoftObjectPath());
}

#if WITH_EDITOR
#define LOCTEXT_NAMESPACE "MythicPopulationSettings"

EDataValidationResult UMythicPopulationSettings::IsDataValid(FDataValidationContext &Context) const {
    EDataValidationResult Result = Super::IsDataValid(Context);
    const auto Catalog = MythicNpcSpawner::LoadKinds(MythicNpcSpawner::EAudit::LoadAssets);
    Context.AddMessage(EMessageSeverity::Info, FText::FromString(Catalog.Report()));
    for (const auto &Error : Catalog.Errors) Context.AddError(FText::FromString(Error));
    if (!Catalog.Errors.IsEmpty()) Result = EDataValidationResult::Invalid;
    if (!Agents.IsValid()) {
        Context.AddError(LOCTEXT("AgentLimits", "Set the NPC agent template, projection and route budgets, walk radius and retry delay."));
        Result = EDataValidationResult::Invalid;
    }
    if (!Inspection.IsValid()) {
        Context.AddError(LOCTEXT("Inspection", "Choose positive NPC detail and browsing counts and at least one marker page size from 1 to 255."));
        Result = EDataValidationResult::Invalid;
    }
    if (!FMath::IsFinite(PenRadius) || PenRadius <= 0.f || PenRadius >= MaxDistance || PenCapacity <= 0
        || !FMath::IsFinite(PenGroundTolerance) || PenGroundTolerance <= 0.f || GateHeight == 0
        || PenSupports.IsEmpty() || PenSupports.ContainsByPredicate([](const FVector2D& Point) { return Point.ContainsNaN(); })
        || PenIdentity.IsNull() || StockAction.IsNull() || FeedAction.IsNull() || BreedAction.IsNull() || CollectAction.IsNull()) {
        Context.AddError(LOCTEXT("Pen", "Set gate identity and height, a footprint with ground samples and tolerance, capacity and the four husbandry actions."));
        Result = EDataValidationResult::Invalid;
    }
    if (PackUpAction.IsNull()) {
        Context.AddError(LOCTEXT("PackUp", "Set Pack Up Action. Without it, players cannot take back what they put down."));
        Result = EDataValidationResult::Invalid;
    }
    if (!HasValidAdmission()) {
        Context.AddError(LOCTEXT("AdmissionLimits", "Check Population work per player, GAS capacity and Clock budgets for simulation and combat."));
        Result = EDataValidationResult::Invalid;
    }
    return Result == EDataValidationResult::Invalid ? Result : EDataValidationResult::Valid;
}

#undef LOCTEXT_NAMESPACE
#endif

bool UMythicPopulationSettings::HasValidAdmission() const {
    const auto *Clock = GetDefault<UMythicClockSettings>();
    const auto *Cadence = Clock->AdmissionCadence();
    const auto *Fights = Clock->NpcCombatCadence();
    const auto *Habitat = Clock->GetCadence(Clock->HabitatCadenceId);
    if (!Habitat || !FMath::IsFinite(Habitat->IntervalSeconds) || Habitat->IntervalSeconds <= 0.
        || Ecology.HabitatWorkPerFrame <= 0) return false;
    if (!Fights || !FMath::IsFinite(Fights->IntervalSeconds) || Fights->IntervalSeconds <= 0.) return false;
    return Cadence && Cadence->IntervalSeconds > 0 && Cadence->HostBudget > 0 && Cadence->ServerBudget > 0
        && FMath::IsFinite(BodyVisibilityCheckInterval) && BodyVisibilityCheckInterval > 0.
        && FMath::IsFinite(BodyRetentionMarginCells) && BodyRetentionMarginCells >= 0.f
        && FMath::IsFinite(MaxDistance) && MaxDistance > 0.f && MaxDistance <= MaxPreparationDistance
        && Presentation.IsValid()
        && AnimationLayers.Contains(EMythicNpcRig::Modular) && LayersFor(EMythicNpcRig::Modular).IsValid()
        && AnimationLayers.Contains(EMythicNpcRig::SingleMesh) && LayersFor(EMythicNpcRig::SingleMesh).IsValid()
        && MindsPerPlayer > 0 && PromotionsPerPlayer > 0 && DemotionsPerPlayer > 0;
}

FMythicAdmissionLimits FMythicAdmissionLimits::Resolve(ENetMode Mode, const FMythicMassViewers& Viewers) {
    FMythicAdmissionLimits Limits;
    const auto &Policy = UMythicPopulationSettings::Get();
    const auto *Cadence = GetDefault<UMythicClockSettings>()->AdmissionCadence();
    if (Mode == NM_Client || !Cadence || Cadence->IntervalSeconds <= 0 || Cadence->BudgetFor(Mode) <= 0) return Limits;

    const int64 Players = FMath::Max(1, Viewers.NumPlayers());
    const auto Scale = [Players](int32 PerPlayer) {
        return int32(FMath::Clamp<int64>(Players * PerPlayer, 0, MAX_int32));
    };
    Limits.Minds = Scale(Policy.MindsPerPlayer);
    Limits.Promotions = Scale(Policy.PromotionsPerPlayer);
    Limits.Demotions = Scale(Policy.DemotionsPerPlayer);
    Limits.Microseconds = Cadence->BudgetFor(Mode);
    Limits.IntervalSeconds = Cadence->IntervalSeconds;
    return Limits;
}
