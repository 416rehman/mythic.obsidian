#include "Settings/MythicPopulationSettings.h"

#include "Mass/MythicPopulationAdmission.h"
#include "Navigation/CrowdManager.h"
#include "Settings/MythicClockSettings.h"

int32 UMythicPopulationSettings::CrowdLimit() {
    // Detour exposes its configured ceiling as a reflected property without a public accessor.
    static const FIntProperty *MaxAgents = FindFProperty<FIntProperty>(UCrowdManager::StaticClass(), TEXT("MaxAgents"));
    return MaxAgents ? FMath::Max(0, MaxAgents->GetPropertyValue_InContainer(GetDefault<UCrowdManager>())) : 0;
}

bool UMythicPopulationSettings::HasValidAdmission() const {
    const auto *Cadence = GetDefault<UMythicClockSettings>()->AdmissionCadence();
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

FMythicAdmissionLimits FMythicAdmissionLimits::Resolve(ENetMode Mode, int32 Players) {
    FMythicAdmissionLimits Limits;
    const auto &Policy = UMythicPopulationSettings::Get();
    const auto *Cadence = GetDefault<UMythicClockSettings>()->AdmissionCadence();
    if (Mode == NM_Client || !Cadence || Cadence->IntervalSeconds <= 0 || Cadence->BudgetFor(Mode) <= 0) return Limits;

    const int64 Single = int64(Policy.ModularBodiesPerPlayer) + Policy.SpeciesBodiesPerPlayer;
    const int32 Ceiling = FMath::Min(Policy.CrowdLimit(), Mode == NM_DedicatedServer ? Policy.ServerBodyLimit : Policy.HostBodyLimit);
    if (Ceiling <= 0 || Single <= 0) return Limits;
    const int32 Capacity = int32(FMath::Min<int64>(int64(FMath::Max(1, Players)) * Single, Ceiling));
    const auto Scale = [&](int32 PerPlayer) {
        return int32(FMath::Clamp<int64>(int64(Capacity) * PerPlayer / Single, 0, MAX_int32));
    };
    Limits.Modular = Scale(Policy.ModularBodiesPerPlayer);
    Limits.Species = Capacity - Limits.Modular;
    Limits.Minds = Scale(Policy.MindsPerPlayer);
    Limits.Pending = Scale(Policy.PendingPerPlayer);
    Limits.BodyWork = Scale(Policy.MaxBodyWorkPerTick);
    Limits.Promotions = Scale(Policy.PromotionsPerPlayer);
    Limits.Rescores = Scale(Policy.RescoresPerPlayer);
    Limits.Microseconds = Cadence->BudgetFor(Mode);
    Limits.IntervalSeconds = Cadence->IntervalSeconds;
    return Limits;
}
