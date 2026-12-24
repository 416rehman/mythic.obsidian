#pragma once

#include "Containers/Array.h"
#include "Serialization/Archive.h"

namespace MythicArchive {
/** Reads or writes a list row by row. A saved count that the rest of the archive cannot hold is an error. */
template <typename RowType, typename AllocatorType, typename VisitorType>
void VisitRows(FArchive &Ar, TArray<RowType, AllocatorType> &Rows, const int64 MinimumRowBytes, VisitorType VisitRow) {
    int32 Count = Rows.Num();
    Ar << Count;
    if (Ar.IsError() || Count < 0 || (Ar.IsLoading() && Count > (Ar.TotalSize() - Ar.Tell()) / MinimumRowBytes)) {
        Ar.SetError();
        return;
    }
    if (Ar.IsLoading()) Rows.SetNum(Count);
    for (RowType &Row : Rows) {
        VisitRow(Row);
        if (Ar.IsError()) {
            if (Ar.IsLoading()) Rows.Reset();
            return;
        }
    }
}

/** Reads or writes a block of bytes, with the same check of its size. */
inline void VisitBytes(FArchive &Ar, TArray<uint8> &Bytes) {
    int32 Size = Bytes.Num();
    Ar << Size;
    if (Ar.IsError() || Size < 0 || (Ar.IsLoading() && Size > Ar.TotalSize() - Ar.Tell())) {
        Ar.SetError();
        return;
    }
    if (Ar.IsLoading()) Bytes.SetNumUninitialized(Size);
    Ar.Serialize(Bytes.GetData(), Size);
}
}
