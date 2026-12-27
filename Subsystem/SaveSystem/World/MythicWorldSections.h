#pragma once

#include "Serialization/MemoryReader.h"
#include "Templates/Function.h"

// A new durable section changes the container version. Each owner keeps its existing native schema inside its frame.
struct FMythicWorldSections {
    enum class EId : uint8 {
        Clock, Weather, WorldRecord, Factions, Territory, Schemes, Identity, Settlements, Party, Placements, Domestic, PlayerEconomy, Conditions, Storage, PlacedProps, WorldItems, Corpses, Graves, Areas, Switches, Farms, Ties, Minds, Towns, Reputation, Quests, Count
    };
    static constexpr int32 LivingWorldSaveVersion = 35;
    static constexpr int32 Count = static_cast<int32>(EId::Count);

    struct FSectionHeader {
        EId Id = EId::Count;
        int32 Bytes = 0;

        void Serialize(FArchive &Ar) {
            Ar << Id << Bytes;
        }
    };

    template <typename T>
    static bool Write(FArchive &Ar, EId Id, T *Owner) {
        if (!Owner || !Ar.IsSaving() || Ar.IsError()) return false;
        const int64 Header = Ar.Tell();
        FSectionHeader Frame{Id, 0};
        Frame.Serialize(Ar);
        const int64 Begin = Ar.Tell();
        Owner->Serialize(Ar);
        const int64 End = Ar.Tell();
        if (Ar.IsError() || End - Begin <= static_cast<int64>(sizeof(T::SaveVersion)) || End - Begin > MAX_int32) return false;

        // Backfill the length in the caller's memory writer. No per-owner buffers or second serialization pass.
        Frame.Bytes = static_cast<int32>(End - Begin);
        Ar.Seek(Header);
        Frame.Serialize(Ar);
        Ar.Seek(End);
        return !Ar.IsError();
    }

    template <typename T>
    bool Inspect(FMemoryReader &Ar, EId Id, const T *Owner) {
        if (!Owner || Seen >= Count || static_cast<int32>(Id) != Seen) return false;
        FSectionHeader Frame;
        Frame.Serialize(Ar);
        const int64 Begin = Ar.Tell();
        if (Ar.IsError() || Frame.Id != Id || Frame.Bytes <= static_cast<int32>(sizeof(T::SaveVersion))
            || Frame.Bytes > Ar.TotalSize() - Begin) return false;
        int32 Schema = 0;
        Ar << Schema;
        if (Ar.IsError() || Schema != T::SaveVersion) return false;
        Ranges[Seen++] = {Begin, Begin + Frame.Bytes};
        Ar.Seek(Begin + Frame.Bytes);
        return true;
    }

    bool Complete(FMemoryReader &Ar) const {
        return Seen == Count && !Ar.IsError() && Ar.AtEnd();
    }

    template <typename T>
    bool Install(FMemoryReader &Ar, EId Id, T *Owner) const {
        return Owner && Decode(Ar, Id, [&] { Owner->Serialize(Ar); });
    }

    template <typename Reader>
    bool Decode(FMemoryReader &Ar, EId Id, Reader &&Read) const {
        if (Seen != Count || Id >= EId::Count) return false;
        const FRange Range = Ranges[static_cast<int32>(Id)];
        // Preflight can read the last section before earlier owners restore their state.
        const int64 Resume = Ar.Tell();
        const int64 Total = Ar.TotalSize();
        const int64 Limit = Ar.GetMaxSerializeSize();
        Ar.Seek(Range.Begin);
        Ar.SetLimitSize(Range.End);
        const int64 Size = Range.End - Range.Begin;
        Ar.ArMaxSerializeSize = Limit > 0 ? FMath::Min(Size, Limit) : Size;
        Read();
        Ar.ArMaxSerializeSize = Limit;
        Ar.SetLimitSize(Total);
        if (Ar.IsError() || Ar.Tell() != Range.End) return false;
        Ar.Seek(Resume);
        return !Ar.IsError();
    }

private:
    struct FRange {
        int64 Begin;
        int64 End;
    };
    FRange Ranges[Count]{};
    int32 Seen = 0;
};

// One ordered handoff per checkpoint. Native sections own their rows and object-dependent sections own byte ranges.
struct FMythicLivingWorldCapture {
    using FWrite = TUniqueFunction<bool(FArchive &, TArray<uint8> &)>;
    FWrite Writers[FMythicWorldSections::Count];
    TArray<uint8> Frozen;
    int64 EstimatedRowBytes = 0;

    bool Serialize(FArchive &Ar) {
        if (!Ar.IsSaving() || Ar.IsError()) return false;
        int32 Version = FMythicWorldSections::LivingWorldSaveVersion;
        Ar << Version;
        for (auto &Write : Writers) {
            if (!Write || !Write(Ar, Frozen)) return false;
        }
        return !Ar.IsError();
    }
};
