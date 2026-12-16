#include "Settings/MythicPopulationSettings.h"

#include "Mass/MythicPopulationAdmission.h"
#include "MassEntityConfigAsset.h"
#include "Navigation/CrowdManager.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicClockSettings.h"
#if WITH_EDITOR
#include "Engine/DataTable.h"
#include "Misc/DataValidation.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#endif

void UMythicPopulationSettings::GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const {
    auto AddIfSet = [&OutPaths](const FSoftObjectPath &Path) {
        if (Path.IsValid()) OutPaths.Add(Path);
    };
    AddIfSet(DefaultMountClass.ToSoftObjectPath());
    AddIfSet(Agents.Template.ToSoftObjectPath());
    AddIfSet(StockAction.ToSoftObjectPath());
    AddIfSet(FeedAction.ToSoftObjectPath());
    AddIfSet(BreedAction.ToSoftObjectPath());
    AddIfSet(CollectAction.ToSoftObjectPath());
    for (const auto& Pair : NpcTemplates) AddIfSet(Pair.Value.ToSoftObjectPath());
}

#if WITH_EDITOR
#define LOCTEXT_NAMESPACE "MythicPopulationSettings"

EDataValidationResult UMythicPopulationSettings::IsDataValid(FDataValidationContext &Context) const {
    EDataValidationResult Result = Super::IsDataValid(Context);
    const auto Catalog = MythicPedFactory::LoadKinds(MythicPedFactory::EAudit::LoadAssets);
    Context.AddMessage(EMessageSeverity::Info, FText::FromString(Catalog.Report()));
    for (const auto &Error : Catalog.Errors) Context.AddError(FText::FromString(Error));
    if (!Catalog.Errors.IsEmpty()) Result = EDataValidationResult::Invalid;
    if (!Agents.IsValid()) {
        Context.AddError(LOCTEXT("AgentLimits", "Set the NPC agent template, projection and route budgets, walk radius and retry delay."));
        Result = EDataValidationResult::Invalid;
    }
    if (!FMath::IsFinite(PenRadius) || PenRadius <= 0.f || PenRadius >= MaxDistance || PenCapacity <= 0
        || !FMath::IsFinite(PenGroundTolerance) || PenGroundTolerance <= 0.f || GateHeight == 0
        || PenSupports.IsEmpty() || PenSupports.ContainsByPredicate([](const FVector2D& Point) { return Point.ContainsNaN(); })
        || PenIdentity.IsNull() || StockAction.IsNull() || FeedAction.IsNull() || BreedAction.IsNull() || CollectAction.IsNull()) {
        Context.AddError(LOCTEXT("Pen", "Set gate identity and height, a footprint with ground samples and tolerance, capacity and the four husbandry actions."));
        Result = EDataValidationResult::Invalid;
    }
    if (!HasValidAdmission()) {
        Context.AddError(LOCTEXT("AdmissionLimits", "Check Population per-player allowances, Clock admission cadence and body ceilings against CrowdManager MaxAgents."));
        Result = EDataValidationResult::Invalid;
    }
    return Result == EDataValidationResult::Invalid ? Result : EDataValidationResult::Valid;
}

#undef LOCTEXT_NAMESPACE
#endif

int32 UMythicPopulationSettings::CrowdLimit() {
    // Detour exposes its configured ceiling as a reflected property without a public accessor.
    static const FIntProperty *MaxAgents = FindFProperty<FIntProperty>(UCrowdManager::StaticClass(), TEXT("MaxAgents"));
    return MaxAgents ? FMath::Max(0, MaxAgents->GetPropertyValue_InContainer(GetDefault<UCrowdManager>())) : 0;
}

bool UMythicPopulationSettings::HasValidAdmission() const {
    const auto *Cadence = GetDefault<UMythicClockSettings>()->AdmissionCadence();
    const auto *Fights = GetDefault<UMythicClockSettings>()->HuskCadence();
    if (!Fights || Fights->IntervalSeconds <= 0. || Fights->HostBudget <= 0 || Fights->ServerBudget <= 0
        || EmbodimentPool.WarmHusksPerAttack < 0
        || EmbodimentPool.HusksPerPlayer <= 0 || EmbodimentPool.HostHuskLimit < EmbodimentPool.HusksPerPlayer
        || EmbodimentPool.ServerHuskLimit < EmbodimentPool.HusksPerPlayer) return false;
    const int64 Single = int64(ModularBodiesPerPlayer) + SpeciesBodiesPerPlayer;
    return Cadence && Cadence->IntervalSeconds > 0 && Cadence->HostBudget > 0 && Cadence->ServerBudget > 0
        && FMath::IsFinite(BodyPreparationTimeout) && BodyPreparationTimeout > 0.
        && FMath::IsFinite(BodyVisibilityCheckInterval) && BodyVisibilityCheckInterval > 0.
        && FMath::IsFinite(ResidentExchangeInterval) && ResidentExchangeInterval > 0.
        && FMath::IsFinite(BodyRetentionMarginCells) && BodyRetentionMarginCells >= 0.f
        && MaxResidentVisibilityChecks > 0
        && ModularPresentation.IsValid() && SpeciesPresentation.IsValid()
        && RowEvents.IsValid() && SpeciesRowEvents.IsValid()
        && ModularBodiesPerPlayer > 0 && SpeciesBodiesPerPlayer >= 0 && MindsPerPlayer > 0
        && PendingPerPlayer > 0 && PromotionsPerPlayer > 0 && RescoresPerPlayer > 0
        && MaxBodyWorkPerTick > 0 && MaxBodyWorkPerTick <= PendingPerPlayer && PendingPerPlayer <= Single
        && FMath::Min(HostBodyLimit, ServerBodyLimit) >= Single
        && FMath::Max(HostBodyLimit, ServerBodyLimit) <= CrowdLimit();
}

FMythicAdmissionLimits FMythicAdmissionLimits::Resolve(ENetMode Mode, const FMythicMassViewers& Viewers) {
    FMythicAdmissionLimits Limits;
    const auto &Policy = UMythicPopulationSettings::Get();
    const auto *Cadence = GetDefault<UMythicClockSettings>()->AdmissionCadence();
    if (Mode == NM_Client || !Cadence || Cadence->IntervalSeconds <= 0 || Cadence->BudgetFor(Mode) <= 0) return Limits;

    const int64 Single = int64(Policy.ModularBodiesPerPlayer) + Policy.SpeciesBodiesPerPlayer;
    const int32 Ceiling = FMath::Min(Policy.CrowdLimit(), Mode == NM_DedicatedServer ? Policy.ServerBodyLimit : Policy.HostBodyLimit);
    if (Ceiling <= 0 || Single <= 0) return Limits;
    const int32 Capacity = int32(FMath::Min<int64>(int64(FMath::Max(1, Viewers.NumPlayers())) * Single, Ceiling));
    const auto Scale = [&](int32 PerPlayer) {
        return int32(FMath::Clamp<int64>(int64(Capacity) * PerPlayer / Single, 0, MAX_int32));
    };
    const double Coverage = FMath::Max(1., Viewers.PreparationCoverage());
    Limits.ModularCeiling = Scale(Policy.ModularBodiesPerPlayer);
    Limits.Modular = FMath::RoundToInt(FMath::Min<double>(Limits.ModularCeiling, Coverage * Policy.ModularBodiesPerPlayer));
    Limits.Species = FMath::RoundToInt(FMath::Min<double>(Capacity - Limits.ModularCeiling, Coverage * Policy.SpeciesBodiesPerPlayer));
    Limits.Minds = Scale(Policy.MindsPerPlayer);
    Limits.Pending = Scale(Policy.PendingPerPlayer);
    Limits.BodyWork = Scale(Policy.MaxBodyWorkPerTick);
    Limits.Promotions = Scale(Policy.PromotionsPerPlayer);
    Limits.Rescores = Scale(Policy.RescoresPerPlayer);
    Limits.Microseconds = Cadence->BudgetFor(Mode);
    Limits.IntervalSeconds = Cadence->IntervalSeconds;
    return Limits;
}
