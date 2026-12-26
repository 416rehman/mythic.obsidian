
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
    void CommitWrites();
    void DetachForTravel();


    const FMythicSettlementData *GetSettlementData(int32 SettlementId) const;
    FORCEINLINE int32 SettlementAt(const FMythicCellCoord &Cell) const {
        check(IsInGameThread());
        return static_cast<uint32>(Cell.X) < static_cast<uint32>(Width) && static_cast<uint32>(Cell.Y) < static_cast<uint32>(Height)
            ? CellToSettlement[Cell.Y * Width + Cell.X] : INDEX_NONE;
    }

    const FMythicSettlementData *GetSettlementAtCell(const FMythicCellCoord &Cell) const;

    AMythicSettlement *GetSettlementActor(int32 SettlementId) const;

    void GetSettlementsForFaction(FMythicFactionId Faction, TArray<int32> &OutSettlementIds) const;

    int32 GetSettlementCount() const { return ActiveIds.Num(); }
    TConstArrayView<int32> GetActiveIds() const { return ActiveIds; }
    /** Pin one publication across a game-thread batch including any nested town reads. */
    class FReadScope {
    public:
        explicit FReadScope(const UMythicSettlementRegistry &Registry)
            : Revision(Registry.GetPublicRevision()), Visiting(Registry.bVisiting, true) {}
        FReadScope(const FReadScope &) = delete;
        FReadScope &operator=(const FReadScope &) = delete;

        const uint64 Revision;

    private:
        TGuardValue<bool> Visiting;
    };

    uint64 GetPublicRevision() const;

    void GetAllSettlementIds(TArray<int32> &OutIds) const;


    /** Frees the shops of people who died or moved away, each since the given time. */
    void VacateShops(const TMap<FMythicEntityId, double> &Departures);

    void TickShopSuccession(double CurrentWorldTime, double SuccessionDelay);

    /** The simulation applies a queued claim. Nobody keeps two shops in one town. */
    int32 ClaimShop(int32 SettlementId, const FMythicEntityId &Claimant, const FGameplayTag &Role);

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

    /** The simulation's own list: the centers of the towns that a faction governs. */
    TArray<FMythicCellCoord> FindGovernedTowns(FMythicFactionId Faction) const;

    void TickConquest(
        UMythicTerritoryGrid *TerritoryGrid,
        UMythicFactionDatabase *FactionDB,
        UMythicCausalFabric *CausalFabric,
        float ConquestThreshold
        );


    void SeedTerritoryFromSettlements(UMythicTerritoryGrid *TerritoryGrid, UMythicFactionDatabase *FactionDB);

    static constexpr int32 SaveVersion = 3;
    virtual void Serialize(FArchive &Ar) override;

    struct FCheckpoint;
    bool CaptureCheckpoint(FCheckpoint &Pending);
    static void SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending);
    void InstallCheckpoint(FCheckpoint &&Pending);

private:
    TMap<int32, FMythicSettlementData> Settlements;

    TMap<int32, TWeakObjectPtr<AMythicSettlement>> SettlementActors;

    // Only registration and restore change the layout. The worker never writes the cell index or the presentation rows.
    int32 Width = 0;
    int32 Height = 0;
    TArray<int32> CellToSettlement;
    TArray<int32> ActiveIds;
    mutable TArray<FMythicSettlementData> ReadTowns;
    mutable uint64 PublicRevision = 0;
    mutable bool bVisiting = false;

    friend class UMythicTerritoryGrid;
    friend class FMythicWorldSimThread;
    const FMythicSettlementData *GetSimulatedSettlement(int32 Id) const { return Settlements.Find(Id); }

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

public:
    struct FCheckpoint {
        TMap<FSettlementKey, FDetachedSettlement> ByCell;
    };

private:
    TMap<FSettlementKey, FDetachedSettlement> Detached;
    struct FShopState {
        FMythicEntityId Owner;
        TOptional<double> Vacancy;
    };
    struct FTownState {
        FMythicFactionId Governor;
        int32 ShopCount;
    };
    struct FSnapshot {
        TArray<FTownState> Towns;
        TArray<FShopState> Shops;
        TSet<FMythicEntityId> Owners;
    };
    mutable TTripleBuffer<FSnapshot> Published;
    TArray<TPair<int32, FMythicFactionId>> Conquests;
    TArray<int32> Votes;
    TOptional<float> CapitalWeight;
    bool bDirty = false;
    bool bHasNPCOwners = false;
    double EarliestVacancy = TNumericLimits<double>::Max();

    static FSettlementKey KeyFor(const FMythicSettlementData &Data) { return {Data.CenterCell, Data.SettlementTag}; }
    void Detach(int32 SettlementId, FMythicSettlementData &Data);
    void MarkChanged();
    const FSnapshot &AdoptPublished() const;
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
