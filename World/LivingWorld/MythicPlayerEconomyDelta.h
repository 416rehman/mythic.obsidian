#pragma once

#include "CoreMinimal.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/Entity/MythicEntityId.h"
#include <atomic>

class FMythicPlayerResourceDeltas {
    static_assert(std::atomic<double>::is_always_lock_free);

    struct FSettlement {
        uint64 Revision;
        uint64 Snapshot;
    };

public:
    struct FCheckpoint {
        static constexpr int32 SaveVersion = 2;
        static constexpr int64 OwnerBytes = sizeof(FGuid) + sizeof(uint64);

        struct FBalance {
            FMythicFactionId Faction;
            EMythicResourceType Axis = EMythicResourceType::COUNT;
            double Pending = 0.;
        };

        struct FSavedSettlement {
            FMythicEntityId Recipient;
            uint64 Revision = 0;
        };

        TArray<FBalance> Balances;
        TArray<FSavedSettlement> Settled;

        void Serialize(FArchive &Ar) {
            int32 Version = SaveVersion;
            int32 Count = Balances.Num();
            Ar << Version << Count;
            if (Ar.IsError() || Version != SaveVersion || Count < 0 || Count > FMythicFactionId::InvalidIndex * ResourceTypeCount) {
                Ar.SetError();
                return;
            }
            if (Ar.IsLoading()) Balances.SetNum(Count);
            int32 Previous = INDEX_NONE;
            for (auto &Row : Balances) {
                uint8 Axis = static_cast<uint8>(Row.Axis);
                Ar << Row.Faction.Index << Axis << Row.Pending;
                Row.Axis = static_cast<EMythicResourceType>(Axis);
                const int32 Key = Row.Faction.Index * ResourceTypeCount + Axis;
                if (Ar.IsError() || !Row.Faction.IsValid() || Axis >= ResourceTypeCount || Key <= Previous
                    || !FMath::IsFinite(Row.Pending) || Row.Pending == 0.) {
                    Ar.SetError();
                    return;
                }
                Previous = Key;
            }

            int32 Owners = Settled.Num();
            Ar << Owners;
            if (Ar.IsError() || Owners < 0 || (Ar.IsLoading() && Owners > (Ar.TotalSize() - Ar.Tell()) / OwnerBytes)) {
                Ar.SetError();
                return;
            }
            if (Ar.IsLoading()) Settled.SetNum(Owners);
            FGuid Last;
            for (auto &Row : Settled) {
                FGuid Id = Row.Recipient.GetAuthorityGuid();
                Ar << Id << Row.Revision;
                if (Ar.IsError() || !(Last < Id) || !Row.Revision) {
                    Ar.SetError();
                    return;
                }
                Row.Recipient = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, Id);
                Last = Id;
            }
        }
    };

    // The worker is idle at both boundaries, so each saved balance matches the reserves in the faction frame.
    void Capture(FCheckpoint &Out) const {
        Out.Settled.Reset(Settlements.Num());
        for (const auto &Entry : Settlements) Out.Settled.Add({Entry.Key, Entry.Value.Revision});
        Out.Settled.Sort([](const auto &Left, const auto &Right) {
            return Left.Recipient.GetAuthorityGuid() < Right.Recipient.GetAuthorityGuid();
        });
        Out.Balances.Reset();
        for (int32 Index = 0; Index < FMythicFactionId::InvalidIndex; ++Index) {
            FMythicFactionId Faction;
            Faction.Index = static_cast<uint8>(Index);
            for (int32 Axis = 0; Axis < ResourceTypeCount; ++Axis) {
                const double Pending = Totals[Index][Axis].load(std::memory_order_relaxed);
                if (Pending != 0.) Out.Balances.Add({Faction, static_cast<EMythicResourceType>(Axis), Pending});
            }
        }
    }

    void Install(const FCheckpoint &Snapshot) {
        Settlements.Reset();
        for (const auto &Row : Snapshot.Settled) Settlements.Add(Row.Recipient, FSettlement{Row.Revision, 0});
        for (auto &Faction : Totals) {
            for (auto &Axis : Faction) Axis.store(0., std::memory_order_relaxed);
        }
        for (const auto &Row : Snapshot.Balances) {
            Totals[Row.Faction.Index][static_cast<int32>(Row.Axis)].store(Row.Pending, std::memory_order_relaxed);
        }
    }

    // Escrow presents each character's expired receipts in revision order. A retry of an accepted receipt
    // must wait for the world checkpoint that includes its balance, even if the cell changes hands.
    bool Settle(const FMythicEntityId &Recipient, uint64 Revision, int32 Coins, float CoinsPerUnit, FMythicFactionId Holder,
                uint64 LastIssuedSnapshot, uint64 DurableSnapshot) {
        if (!Recipient.IsValid() || Recipient.GetDomain() != EMythicEntityDomain::PlayerCharacter || !Revision || Coins <= 0) return false;
        if (const auto *Last = Settlements.Find(Recipient); Last && Last->Revision >= Revision) {
            return DurableSnapshot && Last->Snapshot <= DurableSnapshot;
        }
        if (!Holder.IsValid() || LastIssuedSnapshot == MAX_uint64) return false;
        Enqueue(Holder, EMythicResourceType::Wealth, static_cast<double>(Coins) / CoinsPerUnit);
        Settlements.Add(Recipient, FSettlement{Revision, LastIssuedSnapshot + 1});
        return false;
    }

    void Enqueue(FMythicFactionId Faction, EMythicResourceType Axis, double Delta) {
        if (Faction.IsValid() && Axis < EMythicResourceType::COUNT && FMath::IsFinite(Delta) && Delta != 0.0f) {
            Totals[Faction.Index][static_cast<int32>(Axis)].fetch_add(Delta, std::memory_order_relaxed);
        }
    }

    double GetPending(FMythicFactionId Faction, EMythicResourceType Axis) const {
        return Faction.IsValid() && Axis < EMythicResourceType::COUNT ? Totals[Faction.Index][static_cast<int32>(Axis)].load(std::memory_order_relaxed) : 0.;
    }

    /** The simulation takes one capped share per axis before production and trade. */
    void Apply(FMythicFactionId Faction, FMythicResourceStock &Reserves, double Limit, float MaxReserve) {
        if (!Faction.IsValid() || Limit <= 0. || !FMath::IsFinite(Limit) || MaxReserve <= 0.f || !FMath::IsFinite(MaxReserve)) {
            return;
        }
        for (int32 Index = 0; Index < ResourceTypeCount; ++Index) {
            auto &Total = Totals[Faction.Index][Index];
            double Pending = Total.load(std::memory_order_relaxed);
            while (Pending != 0.0) {
                float &Reserve = Reserves.GetResourceMutable(static_cast<EMythicResourceType>(Index));
                // Deliveries wait in front of a full store. Nobody can take more than there is, so the rest of that is forgotten.
                const double Applied = FMath::Clamp(Pending, -FMath::Min<double>(Reserve, Limit), FMath::Min<double>(MaxReserve - Reserve, Limit));
                const bool bEmptied = Pending < 0. && Reserve + Applied <= 0.;
                const float Next = bEmptied ? 0.f : static_cast<float>(Reserve + Applied);
                const double Left = bEmptied ? 0. : Pending - Applied;
                if (Left == Pending || (Next == Reserve && !bEmptied)) break;
                if (Total.compare_exchange_weak(Pending, Left, std::memory_order_relaxed)) {
                    Reserve = Next;
                    break;
                }
            }
        }
    }

private:
    TMap<FMythicEntityId, FSettlement> Settlements;

    // Relaxed ordering is enough because each total is the entire message.
    std::atomic<double> Totals[FMythicFactionId::InvalidIndex][ResourceTypeCount]{};
};
