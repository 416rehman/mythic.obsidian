#include "FragmentTypes.h"
#include "Internationalization/TextFormatter.h"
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

FText FRollDefinition::FormatForDisplay(float Value, bool bWithUnit) const {
    // A whole-number roll only grants the completed part, even when the simulation retains a fraction.
    const float Shown = Value * DisplayScale * (bIsPercentage ? 100.f : 1.f);
    if (!FMath::IsFinite(Shown)) return {};
    const double ValueToPrint = DisplayDecimals > 0 ? Shown : FMath::TruncToDouble(Shown);
    FNumberFormattingOptions Format;
    Format.UseGrouping = false;
    Format.MinimumFractionalDigits = DisplayScale == 1.f ? DisplayDecimals : 0;
    Format.MaximumFractionalDigits = DisplayDecimals;
    const FText Number = bWithUnit && bIsPercentage
        ? FText::AsPercent(ValueToPrint / 100., &Format)
        : FText::AsNumber(ValueToPrint, &Format);
    if (!bWithUnit || DisplaySuffix.IsEmpty()) return Number;
    return FText::Format(NSLOCTEXT("MythicItems", "RollWithUnit", "{0}{1}"), Number, DisplaySuffix);
}

bool FAbilityDefinition::GetRichText(FText &OutRichText, const TArray<FRolledTagSpec> &RolledAttributes,
                                     FFormatNamedArguments Previews) const {
    if (RichText.IsEmpty()) return false;
    if (RolledAttributes.IsEmpty() && Previews.IsEmpty()) {
        OutRichText = RichText;
        return true;
    }

    // Match only roll names. Unreal retains the source translation and leaves unrelated rich text tags intact.
    static const auto Pattern = [] {
        auto Tokens = MakeShared<FTextFormatPatternDefinition>();
        Tokens->SetArgStartChar(TEXT('<')).SetArgEndChar(TEXT('>'));
        return FTextFormatPatternDefinitionConstRef(Tokens);
    }();
    const FTextFormat Description(RichText, Pattern, ETextFormatFlags::None);
    TArray<FString> Keys;
    Description.GetFormatArgumentNames(Keys);
    for (const FRolledTagSpec &Roll : RolledAttributes) {
        const FRollDefinition *Rule = ParameterRolls.Find(Roll.Tag);
        const FString Key = RollKey(Roll.Tag);
        if (!Rule || !Keys.Contains(Key) || Previews.Contains(Key)) return false;
        const FText Value = Rule->FormatForDisplay(Roll.Value, true);
        if (Value.IsEmpty()) return false;
        if (Rule->Min == Rule->Max) {
            Previews.Add(Key, FText::Format(INVTEXT("<Roll>{0}</>"), Value));
            continue;
        }
        Previews.Add(Key, FText::Format(INVTEXT("<Roll>{0}</><Context>{1}</>"), Value,
            FText::Format(NSLOCTEXT("MythicItems", "RollBounds", "[{0}–{1}]"),
                Rule->FormatForDisplay(Rule->Min, false), Rule->FormatForDisplay(Rule->Max, false))));
    }
    OutRichText = FText::Format(Description, MoveTemp(Previews));
    return true;
}
