#pragma once

#include "Containers/Array.h"
#include "GameplayTagContainer.h"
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

/** Reads or writes a name as text. */
inline void VisitName(FArchive &Ar, FName &Name) {
    FString Text = Name.ToString();
    Ar << Text;
    if (Ar.IsError() || Text.Len() >= NAME_SIZE) {
        Ar.SetError();
        return;
    }
    Name = FName(*Text);
}

/** Reads or writes a tag. One that the game no longer has loads as none. */
inline void VisitTag(FArchive &Ar, FGameplayTag &Tag) {
    FName Name = Tag.GetTagName();
    VisitName(Ar, Name);
    if (Ar.IsLoading()) Tag = FGameplayTag::RequestGameplayTag(Name, false);
}
}
