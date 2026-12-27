#include "FragmentTypes.h"
#include "Stats/MythicStat.h"
#include "GAS/MythicCombatComponent.h"
#include "Mythic/Mythic.h"

namespace {
bool DecodeCanonicalUtf8(const uint8 *Bytes, const int32 ByteCount, FString &OutValue) {
    if (ByteCount == 0) {
        OutValue.Reset();
        return true;
    }
    if (!Bytes || ByteCount < 0) {
        return false;
    }
    for (int32 Index = 0; Index < ByteCount; ++Index) {
        if (Bytes[Index] == 0) {
            return false;
        }
    }

    const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR *>(Bytes), ByteCount);
    OutValue = FString(Converted.Length(), Converted.Get());
    const FTCHARToUTF8 RoundTrip(*OutValue);
    return RoundTrip.Length() == ByteCount
        && FMemory::Memcmp(RoundTrip.Get(), Bytes, ByteCount) == 0;
}
}

bool MythicFragmentSerialization::SerializeBoundedUtf8(
    FArchive &Ar, FString &Value, const int32 MaxBytes, const bool bRequired) {
    if (MaxBytes <= 0) {
        Ar.SetError();
        return false;
    }

    int32 ByteCount = 0;
    if (Ar.IsSaving()) {
        const FTCHARToUTF8 Utf8(*Value);
        ByteCount = Utf8.Length();
        if ((bRequired && ByteCount == 0) || ByteCount < 0 || ByteCount > MaxBytes) {
            Ar.SetError();
            return false;
        }
        Ar << ByteCount;
        if (ByteCount > 0 && !Ar.IsError()) {
            Ar.Serialize(const_cast<ANSICHAR *>(Utf8.Get()), ByteCount);
        }
        return !Ar.IsError();
    }

    Ar << ByteCount;
    const int64 Remaining = Ar.TotalSize() >= 0 ? Ar.TotalSize() - Ar.Tell() : ByteCount;
    if (Ar.IsError() || (bRequired && ByteCount == 0) || ByteCount < 0
        || ByteCount > MaxBytes || Remaining < ByteCount) {
        Ar.SetError();
        return false;
    }
    TArray<uint8> Bytes;
    Bytes.SetNumUninitialized(ByteCount);
    if (ByteCount > 0) {
        Ar.Serialize(Bytes.GetData(), ByteCount);
    }
    if (Ar.IsError() || !DecodeCanonicalUtf8(Bytes.GetData(), ByteCount, Value)) {
        Ar.SetError();
        return false;
    }
    return !bRequired || !Value.IsEmpty();
}
