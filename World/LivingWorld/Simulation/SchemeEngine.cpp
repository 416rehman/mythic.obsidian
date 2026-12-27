
#include "World/LivingWorld/Simulation/SchemeEngine.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "GAS/Executions/MythicCombatRoll.h"

DEFINE_LOG_CATEGORY(LogMythScheme);


void UMythicSchemeEngine::Initialize(
    UMythicFactionDatabase *InFactionDB,
    UMythicCausalFabric *InFabric,
    UMythicTerritoryGrid *InTerritoryGrid,
    const FMythicWorldSimSchemeConfig &InSchemes) {
    FactionDB = InFactionDB;
    Fabric = InFabric;
    TerritoryGrid = InTerritoryGrid;
    Schemes = InSchemes;

    MaxSchemesPerFaction = FMath::Max(0, Schemes.MaxSchemesPerFaction);
    MaxTotalSchemes = FMath::Max(0, Schemes.MaxTotalSchemes);

    ActiveSchemes.Reset(MaxTotalSchemes);
    Random.Initialize(TerritoryGrid ? static_cast<int32>(TerritoryGrid->GetBiomeWorldSeed()) : 0);
    PublishSchemes();

    UE_LOG(LogMythScheme, Log, TEXT("SchemeEngine initialized: MaxTotal=%d, MaxPerFaction=%d, %.2f plots per day"),
           MaxTotalSchemes, MaxSchemesPerFaction, Schemes.PlotsPerDay);
}


void UMythicSchemeEngine::TickSchemes(float Days, const FGameplayTagContainer &WorldFlags) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSchemeEngine_Tick);

    if (!FactionDB || !Fabric) {
        return;
    }

    GenerateSchemes(Days, WorldFlags);
    if (ActiveSchemes.IsEmpty()) {
        return;
    }
    for (int32 i = ActiveSchemes.Num() - 1; i >= 0; --i) {
        FMythicScheme &Scheme = ActiveSchemes[i];
        if (!Scheme.IsActive()) {
            ActiveSchemes.RemoveAtSwap(i, EAllowShrinking::No);
            continue;
        }
        ProgressScheme(Scheme, Days);
    }
    PublishSchemes();
}

void UMythicSchemeEngine::GenerateSchemes(float Days, const FGameplayTagContainer &WorldFlags) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSchemeEngine_Generate);

    if (ActiveSchemes.Num() >= MaxTotalSchemes) {
        return;
    }

    const int32 FactionCount = FactionDB->GetRegisteredCount();
    OriginCounts.Reset(FactionCount);
    OriginCounts.AddZeroed(FactionCount);
    for (const FMythicScheme &Scheme : ActiveSchemes) {
        if (OriginCounts.IsValidIndex(Scheme.OriginFaction.Index)) {
            ++OriginCounts[Scheme.OriginFaction.Index];
        }
    }

    FEligibleTypes EligibleTypes;
    for (int32 FIdx = 0; FIdx < FactionCount; ++FIdx) {
        FMythicFactionId FactionId;
        FactionId.Index = static_cast<uint8>(FIdx);

        if (OriginCounts[FIdx] >= MaxSchemesPerFaction) {
            continue;
        }

        FMythicFactionData *FactionDataPtr = FactionDB->GetFactionMutableByIndex(FIdx);
        if (!FactionDataPtr) {
            continue;
        }
        const FMythicFactionData &FactionData = *FactionDataPtr;

        if (!FactionData.bAlive) {
            continue;
        }

        const float Expected = Schemes.PlotsPerDay * (1.f + FactionData.MilitaryStrength) * Days;
        if (!MythicCombat::RollSucceeds(1.f - FMath::Exp(-Expected), Random.GetFraction())) {
            continue;
        }

        GetEligibleSchemeTypes(FactionData, WorldFlags, EligibleTypes);
        if (EligibleTypes.Num() == 0) {
            continue;
        }

        const int32 TypeIndex = Random.RandHelper(EligibleTypes.Num());
        const EMythicSchemeType SchemeType = EligibleTypes[TypeIndex];

        FMythicFactionId TargetFaction;
        for (int32 TIdx = 0; TIdx < FactionCount; ++TIdx) {
            if (TIdx == FIdx) {
                continue;
            }

            const FMythicFactionData *CandidateData = FactionDB->GetFactionMutableByIndex(TIdx);
            if (!CandidateData || !CandidateData->bAlive) {
                continue;
            }

            FMythicFactionId Candidate;
            Candidate.Index = static_cast<uint8>(TIdx);

            const EMythicFactionRelation Relation = FactionDB->GetWriteRelationship(FactionId, Candidate);
            if (Relation == EMythicFactionRelation::Hostile ||
                Relation == EMythicFactionRelation::Unfriendly) {
                TargetFaction = Candidate;
                break;
            }
        }

        if (!TargetFaction.IsValid()) {
            continue;
        }

        FMythicScheme NewScheme;
        NewScheme.SchemeId = NextSchemeId++;
        NewScheme.OriginFaction = FactionId;
        NewScheme.TargetFaction = TargetFaction;
        NewScheme.Type = SchemeType;
        NewScheme.State = EMythicSchemeState::InProgress;
        NewScheme.Progress = 0.0f;
        NewScheme.StartGameTime = Fabric ? Fabric->GetSimulationTime() : 0.0;

        if (SchemeType == EMythicSchemeType::TerritoryReclaim && TerritoryGrid) {
            TerritoryGrid->GetSimulatedFactionCells(TargetFaction, 1, TargetCells);
            if (TargetCells.Num() > 0) {
                NewScheme.TargetCell = TargetCells[0];
            }
        }

        ActiveSchemes.Add(NewScheme);

        UE_LOG(LogMythScheme, Log,
               TEXT("Scheme %d generated: Faction %d → %d, Type=%d"),
               NewScheme.SchemeId,
               FIdx, TargetFaction.Index,
               static_cast<int32>(SchemeType));

        if (ActiveSchemes.Num() >= MaxTotalSchemes) {
            break;
        }
    }
}

void UMythicSchemeEngine::GetEligibleSchemeTypes(const FMythicFactionData &Data, const FGameplayTagContainer &WorldFlags,
                                                 FEligibleTypes &OutEligibleTypes) const {
    OutEligibleTypes.Reset();
    for (const auto &[Type, Rule] : Schemes.Plots) {
        if (Data.MilitaryStrength < Rule.MinArmy || Data.Population < Rule.MinPeople
            || (Type == EMythicSchemeType::TradeDisruption && !Data.bHasEconomy)
            || (Type == EMythicSchemeType::TerritoryReclaim && !Data.bControlsTerritory)
            || (Type == EMythicSchemeType::CompanionRecruitment && !Data.bCanNegotiate)
            || (!Rule.WaitsFor.IsEmpty() && !Rule.WaitsFor.Matches(WorldFlags))) {
            continue;
        }
        OutEligibleTypes.Add(Type);
    }
}

void UMythicSchemeEngine::ProgressScheme(FMythicScheme &Scheme, float Days) {
    const auto *Rule = Schemes.Plots.Find(Scheme.Type);
    const auto *Plotters = FactionDB->GetFactionMutableByIndex(Scheme.OriginFaction.Index);
    const auto *Victims = FactionDB->GetFactionMutableByIndex(Scheme.TargetFaction.Index);
    if (!Rule || Rule->Days <= 0.f || !Plotters || !Plotters->bAlive || !Victims || !Victims->bAlive) {
        Scheme.State = EMythicSchemeState::Failed;
        return;
    }

    const float Step = FMath::Min(Days * (1.f + Plotters->MilitaryStrength) / Rule->Days, 1.f - Scheme.Progress);
    Scheme.Progress += Step;
    if (MythicCombat::RollSucceeds(1.f - FMath::Pow(1.f - Rule->FoundOut, Step), Random.GetFraction())) {
        OnSchemeDiscovered(Scheme);
        return;
    }

    if (Scheme.Progress >= 1.f - UE_KINDA_SMALL_NUMBER) {
        ExecuteScheme(Scheme);
    }
}

void UMythicSchemeEngine::ApplySchemeEffects(const FMythicScheme &Scheme) {
    if (!FactionDB) {
        return;
    }
    FMythicFactionData *Target = Scheme.TargetFaction.IsValid()
        ? FactionDB->GetFactionMutableByIndex(Scheme.TargetFaction.Index)
        : nullptr;
    FMythicFactionData *Origin = Scheme.OriginFaction.IsValid()
        ? FactionDB->GetFactionMutableByIndex(Scheme.OriginFaction.Index)
        : nullptr;
    if (!Target) {
        return;
    }

    switch (Scheme.Type) {
    case EMythicSchemeType::TradeDisruption: {
        const float F = Schemes.SchemeTradeDisruptionFraction;
        Target->Reserves.Wealth -= Target->Reserves.Wealth * F;
        Target->Reserves.Materials -= Target->Reserves.Materials * F;
        break;
    }
    case EMythicSchemeType::MilitaryRaid: {
        Target->Reserves.Arms = FMath::Max(0.0f, Target->Reserves.Arms - Schemes.SchemeRaidArmsLoss);
        Target->Unsettled *= 1. - Schemes.SchemeRaidPopulationLossFraction;
        Target->RaidToll += FMath::RoundToInt32(Target->Residents * Schemes.SchemeRaidPopulationLossFraction);
        Target->Raider = Scheme.OriginFaction;
        FactionDB->CountPeople(*Target);
        break;
    }
    case EMythicSchemeType::DiplomaticPressure: {
        FactionDB->AddFavor(Scheme.OriginFaction, Scheme.TargetFaction, -Schemes.PressureInsult);
        break;
    }
    case EMythicSchemeType::Assassination: {
        Target->Marked = Target->LeaderEntityId;
        break;
    }
    case EMythicSchemeType::TerritoryReclaim: {
        if (Origin && TerritoryGrid &&
            TerritoryGrid->GetSimulatedDominantFaction(Scheme.TargetCell).Index == Scheme.TargetFaction.Index) {
            TerritoryGrid->SetCellInfluence(Scheme.TargetCell, Scheme.OriginFaction, 1.0f);
            const int32 N = Schemes.SchemeTerritoryReclaimCells;
            Target->ControlledCellCount = FMath::Max(0, Target->ControlledCellCount - N);
            Origin->ControlledCellCount += N;
        }
        break;
    }
    case EMythicSchemeType::SpyInfiltration:
    case EMythicSchemeType::CompanionRecruitment:
        break;
    default:
        break;
    }

    UE_LOG(LogMythScheme, Verbose, TEXT("ApplySchemeEffects: Type=%d Origin=%d Target=%d"),
           static_cast<int32>(Scheme.Type), Scheme.OriginFaction.Index, Scheme.TargetFaction.Index);
}

void UMythicSchemeEngine::ExecuteScheme(FMythicScheme &Scheme) {
    Scheme.State = EMythicSchemeState::Succeeded;
    Scheme.Progress = 1.0f;

    ApplySchemeEffects(Scheme);

    if (Fabric) {
        FMythicWorldEvent Event;
        Event.PrimaryFaction = Scheme.OriginFaction;
        Event.SecondaryFaction = Scheme.TargetFaction;
        Event.Cell = Scheme.TargetCell;
        Event.Significance = 0.8f;
        Event.CategoryFlags = EMythicEventCategory::Scheme;
        Event.EventTag = TAG_LIVINGWORLD_EVENT_SCHEME_COMPLETED;

        switch (Scheme.Type) {
        case EMythicSchemeType::Assassination:
            Event.Significance = 1.0f;
            Event.CategoryFlags |= EMythicEventCategory::Death;
            break;
        case EMythicSchemeType::TradeDisruption:
            Event.CategoryFlags |= EMythicEventCategory::Trade;
            break;
        case EMythicSchemeType::TerritoryReclaim:
            Event.Significance = 0.9f;
            Event.CategoryFlags |= EMythicEventCategory::Territory;
            break;
        case EMythicSchemeType::MilitaryRaid:
            Event.Significance = 0.9f;
            Event.CategoryFlags |= EMythicEventCategory::Combat;
            break;
        case EMythicSchemeType::SpyInfiltration:
            Event.CategoryFlags |= EMythicEventCategory::Social;
            break;
        case EMythicSchemeType::DiplomaticPressure:
            Event.CategoryFlags |= EMythicEventCategory::Diplomacy;
            break;
        default:
            break;
        }

        Fabric->Submit(Event);
    }

    UE_LOG(LogMythScheme, Log,
           TEXT("Scheme %d executed: Faction %d → %d, Type=%d"),
           Scheme.SchemeId,
           Scheme.OriginFaction.Index,
           Scheme.TargetFaction.Index,
           static_cast<int32>(Scheme.Type));
}

void UMythicSchemeEngine::OnSchemeDiscovered(FMythicScheme &Scheme) {
    Scheme.State = EMythicSchemeState::Discovered;

    if (FactionDB && Scheme.OriginFaction.IsValid() && Scheme.TargetFaction.IsValid()) {
        FactionDB->AddFavor(Scheme.OriginFaction, Scheme.TargetFaction, -Schemes.DiscoveredInsult);
    }

    if (Fabric) {
        FMythicWorldEvent Event;
        Event.PrimaryFaction = Scheme.TargetFaction;
        Event.SecondaryFaction = Scheme.OriginFaction;
        Event.Cell = Scheme.TargetCell;
        Event.Significance = 0.6f;
        Event.CategoryFlags = EMythicEventCategory::Scheme | EMythicEventCategory::Diplomacy;
        Event.EventTag = TAG_LIVINGWORLD_EVENT_SCHEME_DISCOVERED;

        Fabric->Submit(Event);
    }

    UE_LOG(LogMythScheme, Log,
           TEXT("Scheme %d discovered! Faction %d was plotting against %d, Type=%d"),
           Scheme.SchemeId,
           Scheme.OriginFaction.Index,
           Scheme.TargetFaction.Index,
           static_cast<int32>(Scheme.Type));
}


void UMythicSchemeEngine::PublishSchemes() {
    TArray<FMythicScheme> &Snapshot = Published.GetWriteBuffer();
    Snapshot.Reset(MaxTotalSchemes);
    Snapshot.Append(ActiveSchemes);
    Published.SwapWriteBuffers();
}

const TArray<FMythicScheme> &UMythicSchemeEngine::GetActiveSchemes() const {
    check(IsInGameThread());
    return Published.SwapAndRead();
}

TArray<FMythicScheme> UMythicSchemeEngine::GetSchemesByFaction(FMythicFactionId Faction) const {
    TArray<FMythicScheme> Result;
    for (const FMythicScheme &S : GetActiveSchemes()) {
        if (S.OriginFaction == Faction) {
            Result.Add(S);
        }
    }
    return Result;
}

int32 UMythicSchemeEngine::GetActiveSchemeCount() const {
    return GetActiveSchemes().Num();
}

void UMythicSchemeEngine::Serialize(FArchive &Ar) {
    FCheckpoint Pending;
    if (Ar.IsLoading()) Pending.Limit = MaxTotalSchemes;
    if (Ar.IsSaving() && !CaptureCheckpoint(Pending)) {
        Ar.SetError();
        return;
    }
    SerializeCheckpoint(Ar, Pending);
    if (Ar.IsLoading() && !Ar.IsError()) InstallCheckpoint(MoveTemp(Pending));
}

bool UMythicSchemeEngine::CaptureCheckpoint(FCheckpoint &Pending) {
    Pending.Next = NextSchemeId;
    Pending.Seed = Random.GetCurrentSeed();
    Pending.Schemes = ActiveSchemes;
    return true;
}

void UMythicSchemeEngine::SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending) {
    int32 Version = SaveVersion;
    Ar << Version;
    if (Ar.IsLoading() && Version != SaveVersion) {
        Ar.SetError();
        return;
    }

    Ar << Pending.Next << Pending.Seed;

    int32 SchemeCount = Pending.Schemes.Num();
    Ar << SchemeCount;

    auto &Loaded = Pending.Schemes;
    if (Ar.IsLoading()) {
        if (Ar.IsError() || SchemeCount < 0 || SchemeCount > Pending.Limit) {
            Ar.SetError();
            return;
        }
        Loaded.SetNum(SchemeCount);
    }

    for (FMythicScheme &S : Loaded) {
        Ar << S.SchemeId;
        Ar << S.OriginFaction.Index;
        Ar << S.TargetFaction.Index;

        uint8 TypeVal = static_cast<uint8>(S.Type);
        Ar << TypeVal;
        if (Ar.IsLoading()) {
            S.Type = static_cast<EMythicSchemeType>(TypeVal);
        }

        uint8 StateVal = static_cast<uint8>(S.State);
        Ar << StateVal;
        if (Ar.IsLoading()) {
            S.State = static_cast<EMythicSchemeState>(StateVal);
        }

        Ar << S.Progress;
        Ar << S.StartGameTime;
        Ar << S.TargetCell.X;
        Ar << S.TargetCell.Y;
        if (Ar.IsLoading() && (TypeVal >= static_cast<uint8>(EMythicSchemeType::COUNT)
            || StateVal > static_cast<uint8>(EMythicSchemeState::Discovered)
            || !FMath::IsFinite(S.Progress) || !FMath::IsFinite(S.StartGameTime))) {
            Ar.SetError();
            return;
        }
    }
}

void UMythicSchemeEngine::InstallCheckpoint(FCheckpoint &&Pending) {
    NextSchemeId = Pending.Next;
    Random.Initialize(Pending.Seed);
    ActiveSchemes = MoveTemp(Pending.Schemes);
    PublishSchemes();
}
