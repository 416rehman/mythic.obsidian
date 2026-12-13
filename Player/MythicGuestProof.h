#pragma once

#include "CoreMinimal.h"
#include "MythicGuestProof.generated.h"

USTRUCT()
struct FMythicGuestProof {
    GENERATED_BODY()

    // Compressed P-256 points and a bounded DER signature keep the login RPC fixed in size.
    UPROPERTY()
    uint8 PublicKey[33]{};

    UPROPERTY()
    uint8 Signature[72]{};

    UPROPERTY()
    uint8 Length = 0;

    static FGuid Challenge();
    static FMythicGuestProof Sign(const FGuid &Nonce, const FString &Profile);
    FGuid Verify(const FGuid &Nonce) const;
};
