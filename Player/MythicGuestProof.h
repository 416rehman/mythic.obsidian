#pragma once

#include "CoreMinimal.h"
#include "MythicGuestProof.generated.h"

USTRUCT()
struct FMythicGuestProof {
    GENERATED_BODY()

    // Fixed Ed25519 wire sizes bound the reply before it reaches the login code.
    UPROPERTY()
    uint8 PublicKey[32]{};

    UPROPERTY()
    uint8 Signature[64]{};

    static FGuid Challenge();
    static FMythicGuestProof Sign(const FGuid &Nonce, const FString &Profile);
    FGuid Verify(const FGuid &Nonce) const;
};
