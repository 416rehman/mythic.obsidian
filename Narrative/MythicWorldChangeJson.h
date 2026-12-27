#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "World/LivingWorld/Changes/MythicWorldChange.h"

/**
 * The world changes of a quest ending or a reply in story files, such as
 * "worldChanges": [{"change": "Stores", "resource": "Food", "amount": 20}]. The other names are the fields of that change.
 */
namespace MythicWorldChangeJson {
    /** Rows that name no known change, or a field it does not have, are left out and logged. */
    MYTHIC_API TArray<FMythicWorldChangeRow> Read(const FJsonObject &Parent);
    MYTHIC_API void Write(FJsonObject &Parent, TConstArrayView<FMythicWorldChangeRow> Rows);
}
