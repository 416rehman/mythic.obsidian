#include "Mass/MythicMassPalette.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"

namespace MythicMassPalette {
const FName VectorNames[] = {TEXT("Skin Color Tint"), TEXT("Redness Color"), TEXT("Subsurface Color"), TEXT("Hair Color"),
    TEXT("Iris Color"), TEXT("Cloth Primary Color"), TEXT("Cloth Secondary Color"), TEXT("Leather Primary Color"), TEXT("Metal Primary Color")};
const FName ScalarNames[] = {TEXT("Skin Contrast"), TEXT("Skin Saturation"), TEXT("Skin Brightness"), TEXT("Redness Contrast"),
    TEXT("Subtractive Redness"), TEXT("Additive Redness"), TEXT("Subsurface Intensity")};
const FName SlotMaskParameter(TEXT("MassSlotPaletteMask"));

namespace {
template<typename Fn>
bool ForEachParameter(const FMythicAppearancePalette& Palette, Fn&& OnParameter) {
    for (const auto& Vector : Palette.Vectors) {
        const int32 Index = MakeArrayView(VectorNames).Find(Vector.Parameter);
        if (Index == INDEX_NONE) return false;
        const float RGBA[] = {Vector.Value.R, Vector.Value.G, Vector.Value.B, Vector.Value.A};
        if (!OnParameter(uint16(1u << Index), VectorOffset + 4 * Index, MakeArrayView(RGBA))) return false;
    }
    for (const auto& Scalar : Palette.Scalars) {
        const int32 Index = MakeArrayView(ScalarNames).Find(Scalar.Parameter);
        if (Index == INDEX_NONE) return false;
        if (!OnParameter(uint16(1u << (UE_ARRAY_COUNT(VectorNames) + Index)), ScalarOffset + Index,
            MakeArrayView(&Scalar.Value, 1))) return false;
    }
    return true;
}
}

bool GetSlotMasks(const UMythicAppearanceCatalog& Catalog, const FMythicAppearancePart& Part, TMap<FName, uint16>& Masks) {
    Masks.Reset();
    for (const auto& Binding : Part.Materials) {
        if (Binding.Channel.IsNone()) continue;
        uint16& Mask = Masks.FindOrAdd(Binding.Slot);
        for (const auto& Palette : Catalog.Palettes) {
            if (Palette.Domain == Binding.PaletteDomain && !ForEachParameter(Palette, [&](uint16 Bit, int32, TConstArrayView<float>) {
                Mask |= Bit;
                return true;
            })) return false;
        }
    }
    return true;
}

bool Encode(const UMythicAppearanceCatalog& Catalog, const FMythicAppearancePart& Part, const FMythicAppearancePartState& Row,
    const FMythicBodyShape& Body, const TMap<FName, uint16>& SlotMasks, TArray<float>& Data) {
    Data.Init(0.f, NumFloats);
    uint16 Present = 0;
    TMap<FName, uint16, TInlineSetAllocator<MythicAppearanceLimits::MaterialSlots>> Applied;
    for (const auto& Binding : Part.Materials) {
        const auto* Color = Row.Colors.FindByPredicate([&](const FMythicAppearanceColor& C) { return C.Channel == Binding.Channel; });
        const auto* Palette = Color ? Catalog.FindPalette(Color->Palette, Binding.PaletteDomain) : nullptr;
        if (!Palette) continue;
        uint16& Mask = Applied.FindOrAdd(Binding.Slot);
        if (!ForEachParameter(Palette->Toned(Body), [&](uint16 Bit, int32 Offset, TConstArrayView<float> Values) {
            for (int32 I = 0; I < Values.Num(); ++I) {
                if (!FMath::IsFinite(Values[I]) || ((Present & Bit) && Data[Offset + I] != Values[I])) return false;
                Data[Offset + I] = Values[I];
            }
            Present |= Bit;
            Mask |= Bit;
            return true;
        })) return false;
    }
    // Conflicting overrides on different slots need the full skeletal renderer.
    for (const auto& Slot : SlotMasks) {
        if ((Present & Slot.Value) != Applied.FindRef(Slot.Key)) return false;
    }
    Data[0] = Present;
    return true;
}
}
