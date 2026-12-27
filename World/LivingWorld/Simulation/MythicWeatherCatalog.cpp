#include "World/LivingWorld/Simulation/MythicWeatherCatalog.h"

#include "Algo/BinarySearch.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"

bool FMythicWeatherCatalog::Initialize() {
    check(IsInGameThread());
    const auto *Settings = GetDefault<UMythicWorldSimulationSettings>();
    const int32 Count = Settings->WeatherTypes.Num();
    const int32 Seasons = UMythicClockSettings::SeasonCount;
    if (static_cast<int64>(Count) * (Count + 1LL) > MAX_int32 / Seasons) {
        UE_LOG(Myth_Environment, Error, TEXT("Too many weather assets to compile transition tables."));
        return false;
    }
    FMythicWeatherCatalog Catalog;
    if (!Settings->LoadWeatherTypes(Catalog.Assets)) {
        return false;
    }

    TBitArray<> Allowed(false, Count * Count);
    Catalog.Entries.Reserve(Count);
    for (int32 From = 0; From < Count; ++From) {
        const UWeatherType &Type = *Catalog.Assets[From];
        if (!FMath::IsWithinInclusive(Type.Haze, 0.f, 1.f) || !FMath::IsWithinInclusive(Type.Drowns, 0.f, 1.f)) {
            UE_LOG(Myth_Environment, Error, TEXT("Haze and Drowns of %s must be between 0 and 1."), *Type.GetName());
            return false;
        }
        Catalog.Entries.Add({Type.Tag, Type.MinDurationInMinutes, Type.MaxDurationInMinutes,
                             Type.Haze, Type.Drowns, Type.bGeneratesWorldNews, Type.WorldNewsSignificance});
        for (int32 To = 0; To < Count; ++To) {
            Allowed[From * Count + To] = Type.CanTransitionTo(*Catalog.Assets[To]);
        }
    }

    // The first row in each season seeds a world without a previous front.
    Catalog.CumulativeWeights.Reserve(Seasons * (Count + 1) * Count);
    for (int32 Season = 0; Season < Seasons; ++Season) {
        for (int32 From = INDEX_NONE; From < Count; ++From) {
            double Total = 0;
            for (int32 To = 0; To < Count; ++To) {
                const float Weight = Settings->WeatherTypes[To].Weight(static_cast<ESeason>(Season));
                if (!FMath::IsFinite(Weight) || Weight < 0) {
                    UE_LOG(Myth_Environment, Error, TEXT("Invalid weight for %s in season %d"), *Catalog.Assets[To]->GetName(), Season);
                    return false;
                }
                if (From == INDEX_NONE || Allowed[From * Count + To]) {
                    Total += Weight;
                }
                Catalog.CumulativeWeights.Add(Total);
            }
            if (Total <= 0) {
                UE_LOG(Myth_Environment, Error, TEXT("No eligible weather after %s in season %d"), *GetNameSafe(Catalog.GetAsset(From)), Season);
                return false;
            }
        }
    }

    // Forced weather still follows the asset rules. A breadth-first pass gives one shortest route per target.
    Catalog.NextHops.Init(INDEX_NONE, Count * Count);
    TArray<int32> Queue;
    Queue.Reserve(Count);
    for (int32 From = 0; From < Count; ++From) {
        int32 *Hops = Catalog.NextHops.GetData() + From * Count;
        Hops[From] = From;
        Queue.Reset();
        Queue.Add(From);
        for (int32 Cursor = 0; Cursor < Queue.Num(); ++Cursor) {
            const int32 Via = Queue[Cursor];
            for (int32 To = 0; To < Count; ++To) {
                if (Hops[To] == INDEX_NONE && Allowed[Via * Count + To]) {
                    Hops[To] = Via == From ? To : Hops[Via];
                    Queue.Add(To);
                }
            }
        }
    }
    *this = MoveTemp(Catalog);
    return true;
}

UWeatherType *FMythicWeatherCatalog::GetAsset(int32 Index) const {
    check(IsInGameThread());
    return Assets.IsValidIndex(Index) ? Assets[Index].Get() : nullptr;
}

int32 FMythicWeatherCatalog::FindAsset(const UWeatherType *Asset) const {
    check(IsInGameThread());
    return Assets.IndexOfByKey(Asset);
}

int32 FMythicWeatherCatalog::FindTag(FGameplayTag Tag) const {
    return Entries.IndexOfByPredicate([Tag](const FMythicWeatherEntry &Entry) { return Entry.Tag == Tag; });
}

int32 FMythicWeatherCatalog::Choose(int32 From, ESeason Season, FRandomStream &Random) const {
    if (Entries.IsEmpty() || (From != INDEX_NONE && !Entries.IsValidIndex(From)) || Season >= UMythicClockSettings::SeasonCount) {
        return INDEX_NONE;
    }
    const int32 Row = static_cast<int32>(Season) * (Num() + 1) + From + 1;
    const auto Weights = MakeArrayView(CumulativeWeights.GetData() + Row * Num(), Num());
    return Algo::UpperBound(Weights, Random.GetFraction() * Weights.Last());
}

int32 FMythicWeatherCatalog::NextToward(int32 From, int32 Target) const {
    if (!Entries.IsValidIndex(Target) || (From != INDEX_NONE && !Entries.IsValidIndex(From))) {
        return INDEX_NONE;
    }
    return From == INDEX_NONE ? Target : NextHops[From * Num() + Target];
}
