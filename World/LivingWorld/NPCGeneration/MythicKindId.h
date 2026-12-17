#pragma once

#include "CoreMinimal.h"
#include "MythicKindId.generated.h"

// Only peers with the same compiled catalog share these indices. Saves and authored references use tags.
USTRUCT()
struct MYTHIC_API FMythicKindId {
    GENERATED_BODY()

    bool IsValid() const { return Index != MAX_uint16; }
    bool operator==(const FMythicKindId&) const = default;
    friend uint32 GetTypeHash(FMythicKindId Id) { return ::GetTypeHash(Id.Index); }
    uint16 GetIndex() const { return Index; }

private:
    friend struct FMythicKindRelations;
    UPROPERTY() uint16 Index = MAX_uint16;
};
