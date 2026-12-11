#pragma once

#include "CoreMinimal.h"

struct FMythicAppearancePart;
struct FMythicAppearancePartState;
class UMythicAppearanceCatalog;

namespace MythicMassPalette {
extern const FName VectorNames[9];
extern const FName ScalarNames[7];
extern const FName SlotMaskParameter;
constexpr int32 VectorOffset = 1;
constexpr int32 ScalarOffset = VectorOffset + 4 * UE_ARRAY_COUNT(VectorNames);
constexpr int32 NumFloats = ScalarOffset + UE_ARRAY_COUNT(ScalarNames);

bool GetSlotMasks(const UMythicAppearanceCatalog& Catalog, const FMythicAppearancePart& Part, TMap<FName, uint16>& Masks);
bool Encode(const UMythicAppearanceCatalog& Catalog, const FMythicAppearancePart& Part, const FMythicAppearancePartState& Row,
    const TMap<FName, uint16>& SlotMasks, TArray<float>& Data);
}
