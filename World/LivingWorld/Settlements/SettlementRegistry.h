
#pragma once

#include "CoreMinimal.h"
#include "Containers/TripleBuffer.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "SettlementRegistry.generated.h"

class UMythicCausalFabric;
class UMythicTerritoryGrid;
class UMythicFactionDatabase;


UCLASS()
class MYTHIC_API UMythicSettlementRegistry : public UObject {
    GENERATED_BODY()

public:
    int32 RegisterSettlement(AMythicSettlement *Settlement, bool *OutRestored = nullptr);

    void UnregisterSettlement(AMythicSettlement *Settlement);
    void DetachForTravel();


    const FMythicSettlementData *GetSettlementData(int32 SettlementId) const;
    FMythicSettlementData *GetMutableSettlementData(int32 SettlementId);

    const FMythicSettlementData *GetSettlementAtCell(const FMythicCellCoord &Cell) const;

    AMythicSettlement *GetSettlementActor(int32 SettlementId) const;

    void GetSettlementsForFaction(FMythicFactionId Faction, TArray<int32> &OutSettlementIds) const;

    int32 GetSettlementCount() const { return Settlements.Num(); }

    void GetAllSettlementIds(TArray<int32> &OutIds) const;


    void HandleNPCDeaths(const TMap<FMythicEntityId, double> &Deaths);

    void TickShopSuccession(double CurrentWorldTime, double SuccessionDelay);

    int32 ClaimVacantShop(int32 SettlementId, const FMythicEntityId &ClaimantEntityId,
                         const FGameplayTag &ClaimantRole);

    /** Returns true when any durable NPC shop-ownership slot still refers to the exact canonical entity. */
    bool ReferencesEntityIdentity(const FMythicEntityId &EntityId) const;

    /**
     * Clears NPC shop-owner assignments whose logical person cannot be reconstructed after a LivingWorld restore.
     * Cleared shops become immediately eligible for ordinary role-gated succession.
     */
    int32 ClearUnrestorableShopOwners(
        const TSet<FMythicEntityId> &RestorableEntityIds);

    /** Clears one failed-to-rehydrate NPC shop owner without misreporting a death event. */
    bool ClearUnrestorableShopOwner(const FMythicEntityId &EntityId);

    static bool CanClaimShop(const FMythicShopSlot &Shop, const FGameplayTag &ClaimantRole);


    void TransferSettlement(
        int32 SettlementId,
        FMythicFactionId NewFaction,
        UMythicTerritoryGrid *TerritoryGrid,
        UMythicFactionDatabase *FactionDB,
        UMythicCausalFabric *CausalFabric
        );

    void TickConquest(
        UMythicTerritoryGrid *TerritoryGrid,
        UMythicFactionDatabase *FactionDB,
        UMythicCausalFabric *CausalFabric,
        float ConquestThreshold
        );


    void SeedTerritoryFromSettlements(UMythicTerritoryGrid *TerritoryGrid, UMythicFactionDatabase *FactionDB);

    virtual void Serialize(FArchive &Ar) override;

private:
    TMap<int32, FMythicSettlementData> Settlements;

    TMap<int32, TWeakObjectPtr<AMythicSettlement>> SettlementActors;

    TMap<FMythicCellCoord, int32> CellToSettlement;

    TMap<FMythicFactionId, TArray<int32>> FactionSettlements;

    int32 NextSettlementId = 0;

    // A cell can contain more than one settlement. The authored template distinguishes them.
    struct FSettlementKey {
        FMythicCellCoord Cell;
        FGameplayTag Template;

        bool operator==(const FSettlementKey &Other) const { return Cell == Other.Cell && Template == Other.Template; }
        friend uint32 GetTypeHash(const FSettlementKey &Key) {
            return HashCombineFast(GetTypeHash(Key.Cell), GetTypeHash(Key.Template));
        }
    };

    struct FDetachedSettlement {
        FMythicFactionId GoverningFaction;
        TArray<FMythicShopSlot> Shops;
        int32 RuntimeId = INDEX_NONE;
    };

    TMap<FSettlementKey, FDetachedSettlement> Detached;
    mutable TTripleBuffer<TSet<FMythicEntityId>> PublishedOwners;
    bool bHasNPCOwners = false;
    double EarliestVacancy = TNumericLimits<double>::Max();

    static FSettlementKey KeyFor(const FMythicSettlementData &Data) { return {Data.CenterCell, Data.SettlementTag}; }
    void Detach(int32 SettlementId, FMythicSettlementData &Data);
    void RefreshShopIndex();
    int32 ClearOwners(TFunctionRef<bool(const FMythicEntityId &)> ShouldClear);

    template <typename Visitor>
    void ForEachShop(Visitor &&Visit) {
        for (auto &Pair : Settlements) {
            for (auto &Shop : Pair.Value.Shops) {
                Visit(Shop);
            }
        }
        for (auto &Pair : Detached) {
            for (auto &Shop : Pair.Value.Shops) {
                Visit(Shop);
            }
        }
    }

    void RebuildIndices();
};
