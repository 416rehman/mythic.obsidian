#include "Itemization/Affixes/MythicItemizationHash.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

bool MythicItemizationHash::Sha256(TConstArrayView<uint8> Bytes, FSHA256Signature &OutSignature) {
    static_assert(sizeof(OutSignature.Signature) == SHA256_DIGEST_LENGTH);
    return Bytes.Num() >= 0 && SHA256(Bytes.GetData(), Bytes.Num(), OutSignature.Signature) != nullptr;
}
