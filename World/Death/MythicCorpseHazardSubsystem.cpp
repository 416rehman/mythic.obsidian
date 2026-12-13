#include "MythicCorpseHazardSubsystem.h"

#include "MythicCorpse.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "GameplayEffect.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"

#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/Actor.h"
#include "CollisionQueryParams.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "World/Clock/MythicClockSubsystem.h"

#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

DEFINE_LOG_CATEGORY_STATIC(LogMythCorpseHazard, Log, All);

UMythicGE_CorpseDisease::UMythicGE_CorpseDisease() {
    const auto &Keys = GetDefault<UMythicWorldSimulationSettings>()->CorpseHazards;
    DurationPolicy = EGameplayEffectDurationType::HasDuration;
    {
        FSetByCallerFloat DurSBC;
        DurSBC.DataName = Keys.DurationMagnitude;
        DurationMagnitude = FGameplayEffectModifierMagnitude(DurSBC);
    }

    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    StackingType = EGameplayEffectStackingType::AggregateByTarget;
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    StackLimitCount = 1;
    StackDurationRefreshPolicy = EGameplayEffectStackingDurationPolicy::RefreshOnSuccessfulApplication;

    {
        FGameplayModifierInfo Mod;
        Mod.Attribute = UMythicAttributeSet_Offense::GetPowerAttribute();
        Mod.ModifierOp = EGameplayModOp::Additive;
        FSetByCallerFloat SBC;
        SBC.DataName = Keys.PowerMagnitude;
        Mod.ModifierMagnitude = FGameplayEffectModifierMagnitude(SBC);
        Modifiers.Add(Mod);
    }
    {
        FGameplayModifierInfo Mod;
        Mod.Attribute = UMythicAttributeSet_Defense::GetHealthRegenRateAttribute();
        Mod.ModifierOp = EGameplayModOp::Additive;
        FSetByCallerFloat SBC;
        SBC.DataName = Keys.RegenMagnitude;
        Mod.ModifierMagnitude = FGameplayEffectModifierMagnitude(SBC);
        Modifiers.Add(Mod);
    }
}

bool UMythicCorpseHazardSubsystem::ShouldCreateSubsystem(UObject *Outer) const {
    const UWorld *World = Cast<UWorld>(Outer);
    if (!World || !World->IsGameWorld()) {
        return false;
    }
    return World->GetNetMode() != NM_Client;
}

void UMythicCorpseHazardSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    Collection.InitializeDependency<UMythicClockSubsystem>();
    const auto *Settings = GetDefault<UMythicWorldSimulationSettings>();
    Config = Settings->CorpseHazards;
    CadenceId = Settings->CorpseHazardCadenceId;
    const auto *Time = GetDefault<UMythicClockSettings>();
    const int32 Index = Time->FindCadence(CadenceId);
    if (!Time->Cadences.IsValidIndex(Index) || Time->Cadences[Index].IntervalSeconds <= 0.
        || Config.DiseaseDurationIntervals <= 0.f || Config.MaxDiseaseCorpsesPerTick <= 0
        || Config.MaxDiseaseTargetsPerCorpse <= 0 || !Settings->DiseaseEffectClass
        || Settings->DiseaseEffectClass->HasAnyClassFlags(CLASS_Abstract)
        || Config.PowerMagnitude.IsNone() || Config.RegenMagnitude.IsNone() || Config.DurationMagnitude.IsNone()
        || Config.PowerMagnitude == Config.RegenMagnitude || Config.DurationMagnitude == Config.PowerMagnitude
        || Config.DurationMagnitude == Config.RegenMagnitude) {
        UE_LOG(LogMythCorpseHazard, Error, TEXT("World Simulation requires a valid corpse cadence, effect, magnitude names and budgets."));
        return;
    }
    DiseaseDurationSeconds = static_cast<float>(Time->Cadences[Index].IntervalSeconds * Config.DiseaseDurationIntervals);
    ResolvedDiseaseClass = Settings->DiseaseEffectClass;
}

void UMythicCorpseHazardSubsystem::RefreshCadence() {
    const bool bActive = !Corpses.IsEmpty() && ResolvedDiseaseClass && Config.DiseaseRadius > 0.f
        && Config.DiseaseSeverityPerStage > 0.f;
    if (bActive == (HazardCadence != 0)) {
        return;
    }
    if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
        if (bActive) {
            HazardCadence = Clock->RegisterCadence(CadenceId, TOptional<uint32>{},
                FSimpleDelegate::CreateUObject(this, &ThisClass::TickHazards));
        } else {
            Clock->Cancel(HazardCadence);
            HazardCadence = 0;
            DiseaseCursor = 0;
        }
    }
}

void UMythicCorpseHazardSubsystem::Deinitialize() {
    Corpses.Reset();
    RefreshCadence();
    Super::Deinitialize();
}

void UMythicCorpseHazardSubsystem::RegisterCorpse(AMythicCorpse *Corpse) {
    if (!IsValid(Corpse) || Corpse->GetWorld() != GetWorld() || !Corpse->HasAuthority() || GetWorld()->GetNetMode() == NM_Client) {
        return;
    }
    const int32 Count = Corpses.Num();
    if (Corpses.AddUnique(Corpse) == Count) {
        EnforceCorpseCap();
        RefreshCadence();
    }
}

void UMythicCorpseHazardSubsystem::EnforceCorpseCap() {
    const int32 Limit = Config.MaxActiveCorpses;
    if (!FMythicCorpseHazardRules::ShouldEvictForCap(Corpses.Num(), Limit)) {
        return;
    }
    Corpses.RemoveAllSwap([](const auto &Body) { return !Body.IsValid(); }, EAllowShrinking::No);
    int32 Guard = Corpses.Num();
    while (Corpses.Num() > Limit && Guard-- > 0) {
        const int32 EvictIdx = FMythicCorpseHazardRules::PickEvictIndex(Corpses.Num(), [this](int32 Index) {
            const AMythicCorpse *Body = Corpses[Index].Get();
            return Body && !Body->Server_HasOpeners() && !Body->Server_IsChannelLocked()
                ? Body->GetGameTimeSinceCreation() : -1.f;
        });
        if (EvictIdx == INDEX_NONE) {
            break;
        }
        AMythicCorpse *Evict = Corpses[EvictIdx].Get();
        Corpses.RemoveAtSwap(EvictIdx, 1, EAllowShrinking::No);
        if (Evict) {
            UE_LOG(LogMythCorpseHazard, Log, TEXT("CorpseHazard: cap %d exceeded — evicting oldest corpse %s (age %.0fs)"),
                   Limit, *GetNameSafe(Evict), Evict->GetGameTimeSinceCreation());
            Evict->Destroy();
        }
    }
}

void UMythicCorpseHazardSubsystem::UnregisterCorpse(AMythicCorpse *Corpse) {
    if (!Corpse) {
        return;
    }
    Corpses.RemoveSingleSwap(TWeakObjectPtr<AMythicCorpse>(Corpse), EAllowShrinking::No);
    RefreshCadence();
}

int32 UMythicCorpseHazardSubsystem::GetRegisteredCorpseCount() const {
    int32 N = 0;
    for (const TWeakObjectPtr<AMythicCorpse> &P : Corpses) {
        if (P.IsValid()) {
            ++N;
        }
    }
    return N;
}

void UMythicCorpseHazardSubsystem::TickHazards() {
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return;
    }

    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCorpseHazards);
    Corpses.RemoveAllSwap([](const auto &Body) { return !Body.IsValid(); }, EAllowShrinking::No);
    const int32 Num = Corpses.Num();
    if (!Num) {
        RefreshCadence();
        return;
    }
    if (DiseaseCursor >= Num) {
        DiseaseCursor = 0;
    }

    // A GAS callback can remove a corpse or register a new one. Finish the scan before applying effects.
    Emitters.Reset(FMath::Min(Num, Config.MaxDiseaseCorpsesPerTick));
    for (int32 Scanned = 0; Scanned < Num && Emitters.Num() < Config.MaxDiseaseCorpsesPerTick; ++Scanned) {
        const auto &Entry = Corpses[DiseaseCursor];
        if (++DiseaseCursor == Num) {
            DiseaseCursor = 0;
        }
        const auto *Body = Entry.Get();
        if (!Body || Body->AreHazardSignalsMuted()) {
            continue;
        }
        const float Severity = FMythicCorpseHazardRules::DiseaseSeverity(static_cast<int32>(Body->GetDecompStage()), Config);
        if (Severity > 0.f) {
            Emitters.Add(FEmitter{Entry, Severity});
        }
    }
    for (const auto &Emitter : Emitters) {
        if (AMythicCorpse *Body = Emitter.Corpse.Get(); Body && !Body->AreHazardSignalsMuted()) {
            ApplyDiseaseFromCorpse(Body, Emitter.Severity);
        }
    }
}

void UMythicCorpseHazardSubsystem::ApplyDiseaseFromCorpse(AMythicCorpse *Corpse, float Severity) {
    UWorld *World = GetWorld();
    const FVector Origin = Corpse->GetActorLocation();
    Overlaps.Reset();
    FCollisionQueryParams Params(SCENE_QUERY_STAT(CorpseDiseaseAura), false, Corpse);
    World->OverlapMultiByObjectType(Overlaps, Origin, FQuat::Identity,
                                    FCollisionObjectQueryParams(ECC_Pawn),
                                    FCollisionShape::MakeSphere(Config.DiseaseRadius), Params);
    if (Overlaps.Num() == 0) {
        return;
    }

    const float PowerMalus = Severity * Config.DiseasePowerMalusPerSeverity;
    const float RegenMalus = Severity * Config.DiseaseHealthRegenMalusPerSeverity;

    Seen.Reset();
    int32 Applied = 0;
    for (const FOverlapResult &O : Overlaps) {
        if (Applied >= Config.MaxDiseaseTargetsPerCorpse || !IsValid(Corpse) || Corpse->AreHazardSignalsMuted()) {
            break;
        }
        AActor *Actor = O.GetActor();
        if (!Actor || Actor == Corpse) {
            continue;
        }
        UAbilitySystemComponent *ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Actor);
        if (!ASC) {
            continue;
        }
        bool bAlready = false;
        Seen.Add(ASC, &bAlready);
        if (bAlready) {
            continue;
        }

        FGameplayEffectContextHandle Ctx = ASC->MakeEffectContext();
        Ctx.AddSourceObject(Corpse);
        const FGameplayEffectSpecHandle Spec = ASC->MakeOutgoingSpec(ResolvedDiseaseClass, 1.0f, Ctx);
        if (!Spec.IsValid()) {
            continue;
        }
        Spec.Data->SetSetByCallerMagnitude(Config.PowerMagnitude, -PowerMalus);
        Spec.Data->SetSetByCallerMagnitude(Config.RegenMagnitude, -RegenMalus);
        Spec.Data->SetSetByCallerMagnitude(Config.DurationMagnitude, DiseaseDurationSeconds);
        ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
        ++Applied;
    }
}

UMythicLivingWorldSubsystem *UMythicCorpseHazardSubsystem::ResolveLivingWorld() const {
    const UWorld *World = GetWorld();
    const UGameInstance *GI = World ? World->GetGameInstance() : nullptr;
    return GI ? GI->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
}

float UMythicCorpseHazardSubsystem::GetSanitationPenaltyForLocation(const FVector &SettlementLocation) const {
    if (Config.SanitationRadius <= 0.f || Config.SanitationPerFreshCorpse <= 0.f) {
        return 0.f;
    }
    const double RadiusSq = FMath::Square(static_cast<double>(Config.SanitationRadius));
    float Total = 0.0f;
    for (const TWeakObjectPtr<AMythicCorpse> &P : Corpses) {
        const AMythicCorpse *Corpse = P.Get();
        if (!Corpse || Corpse->AreHazardSignalsMuted()) {
            continue;
        }
        const double DistSq = FVector::DistSquared(Corpse->GetActorLocation(), SettlementLocation);
        if (DistSq >= RadiusSq) {
            continue;
        }
        const int32 StageInt = static_cast<int32>(Corpse->GetDecompStage());
        const float Dist = static_cast<float>(FMath::Sqrt(DistSq));
        Total += FMythicCorpseHazardRules::SanitationPenalty(StageInt, Dist, Config);
    }
    return Total;
}

float UMythicCorpseHazardSubsystem::GetSanitationPenaltyForSettlement(const FMythicCellCoord &SettlementCell) const {
    UMythicLivingWorldSubsystem *LW = ResolveLivingWorld();
    if (!LW) {
        return 0.0f;
    }
    const UMythicTerritoryGrid *Grid = LW->GetTerritoryGrid();
    if (!Grid) {
        return 0.0f;
    }
    return GetSanitationPenaltyForLocation(Grid->CellToWorld(SettlementCell));
}

void UMythicCorpseHazardSubsystem::GetCarrionPointsNear(const FVector &Location, float Radius, TArray<FMythicCarrionPoint> &Out) const {
    Out.Reset();
    const float RadiusSq = Radius * Radius;
    for (const TWeakObjectPtr<AMythicCorpse> &P : Corpses) {
        const AMythicCorpse *Corpse = P.Get();
        if (!Corpse || Corpse->AreHazardSignalsMuted()) {
            continue;
        }
        const FVector CorpseLoc = Corpse->GetActorLocation();
        if (FVector::DistSquared(CorpseLoc, Location) > RadiusSq) {
            continue;
        }
        const int32 StageInt = static_cast<int32>(Corpse->GetDecompStage());
        const float Attract = FMythicCorpseHazardRules::CarrionAttractiveness(StageInt, Config);
        if (Attract <= 0.0f) {
            continue;
        }
        FMythicCarrionPoint Point;
        Point.Location = CorpseLoc;
        Point.Attractiveness = Attract;
        Point.DecompStageInt = StageInt;
        Out.Add(Point);
    }
}

float UMythicCorpseHazardSubsystem::GetTotalCarrionAttractivenessNear(const FVector &Location, float Radius) const {
    const float RadiusSq = Radius * Radius;
    float Total = 0.0f;
    for (const TWeakObjectPtr<AMythicCorpse> &P : Corpses) {
        const AMythicCorpse *Corpse = P.Get();
        if (!Corpse || Corpse->AreHazardSignalsMuted()) {
            continue;
        }
        if (FVector::DistSquared(Corpse->GetActorLocation(), Location) > RadiusSq) {
            continue;
        }
        Total += FMythicCorpseHazardRules::CarrionAttractiveness(static_cast<int32>(Corpse->GetDecompStage()), Config);
    }
    return Total;
}

void UMythicCorpseHazardSubsystem::GetCorpsesNear(const FVector &Origin, float Radius, TArray<AMythicCorpse *> &Out) const {
    Out.Reset();
    if (Radius <= 0.0f) {
        return;
    }
    const float RadiusSq = Radius * Radius;
    for (const TWeakObjectPtr<AMythicCorpse> &P : Corpses) {
        AMythicCorpse *Corpse = P.Get();
        if (!Corpse) {
            continue;
        }
        if (FVector::DistSquared(Corpse->GetActorLocation(), Origin) > RadiusSq) {
            continue;
        }
        Out.Add(Corpse);
    }
}
