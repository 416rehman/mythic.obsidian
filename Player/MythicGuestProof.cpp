#include "Player/MythicGuestProof.h"

#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameModes/MythicGameMode.h"
#include "HAL/FileManager.h"
#include "Hash/Blake3.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicLocalPlayer.h"
#include "Player/MythicPlayerController.h"

THIRD_PARTY_INCLUDES_START
// OpenSSL names its opaque prompt type UI, which is a CoreUObject namespace.
#define UI OpenSSL_UI
#include <openssl/ec.h>
#include <openssl/obj_mac.h>
#include <openssl/rand.h>
#undef UI
THIRD_PARTY_INCLUDES_END

namespace {
    struct FFreeGuestKey {
        void operator()(EC_KEY *Key) const { EC_KEY_free(Key); }
    };

    using FGuestKey = TUniquePtr<EC_KEY, FFreeGuestKey>;

    bool ReadGuestKey(EC_KEY *Key, const uint8 *Bytes, size_t Count) {
        return EC_KEY_oct2key(Key, Bytes, Count, nullptr) == 1 && EC_KEY_check_key(Key) == 1;
    }
}

FGuid FMythicGuestProof::Challenge() {
    FGuid Nonce;
    return RAND_bytes(reinterpret_cast<uint8 *>(&Nonce), sizeof(Nonce)) == 1 ? Nonce : FGuid();
}

FMythicGuestProof FMythicGuestProof::Sign(const FGuid &Nonce, const FString &Profile) {
    if (!Nonce.IsValid() || Profile.IsEmpty()) {
        return {};
    }
    FGuestKey Key(EC_KEY_new_by_curve_name(NID_X9_62_prime256v1));
    FMythicGuestProof Proof;
    if (!Key || ECDSA_size(Key.Get()) > static_cast<int>(sizeof(Proof.Signature))) {
        return {};
    }

    // Pair the private scalar with its compressed point so a damaged profile cannot select a new character.
    constexpr int32 PrivateBytes = sizeof(Proof.PublicKey) - 1;
    constexpr int32 ProfileBytes = PrivateBytes + sizeof(Proof.PublicKey);
    TArray<uint8> Data;
    ON_SCOPE_EXIT {
        if (!Data.IsEmpty()) OPENSSL_cleanse(Data.GetData(), Data.Num());
    };
    IFileManager &Files = IFileManager::Get();
    if (Files.FileExists(*Profile)) {
        if (Files.FileSize(*Profile) != ProfileBytes || !FFileHelper::LoadFileToArray(Data, *Profile) ||
            Data.Num() != ProfileBytes || EC_KEY_oct2priv(Key.Get(), Data.GetData(), PrivateBytes) != 1 ||
            !ReadGuestKey(Key.Get(), Data.GetData() + PrivateBytes, sizeof(Proof.PublicKey))) {
            return {};
        }
    } else {
        if (EC_KEY_generate_key(Key.Get()) != 1) return {};
        Data.SetNumUninitialized(ProfileBytes);
        if (EC_KEY_priv2oct(Key.Get(), Data.GetData(), PrivateBytes) != PrivateBytes ||
            EC_POINT_point2oct(EC_KEY_get0_group(Key.Get()), EC_KEY_get0_public_key(Key.Get()), POINT_CONVERSION_COMPRESSED,
                               Data.GetData() + PrivateBytes, sizeof(Proof.PublicKey), nullptr) != sizeof(Proof.PublicKey) ||
            !FFileHelper::SaveArrayToFile(Data, *Profile, &Files, FILEWRITE_NoReplaceExisting)) {
            return {};
        }
    }
    FMemory::Memcpy(Proof.PublicKey, Data.GetData() + PrivateBytes, sizeof(Proof.PublicKey));
    const FBlake3Hash Digest = FBlake3::HashBuffer(&Nonce, sizeof(Nonce));
    unsigned int Length = 0;
    if (ECDSA_sign(0, Digest.GetBytes(), sizeof(Digest.GetBytes()), Proof.Signature, &Length, Key.Get()) != 1) {
        return {};
    }
    Proof.Length = static_cast<uint8>(Length);
    return Proof;
}

FGuid FMythicGuestProof::Verify(const FGuid &Nonce) const {
    if (!Nonce.IsValid() || !Length || Length > sizeof(Signature)) {
        return {};
    }
    FGuestKey Key(EC_KEY_new_by_curve_name(NID_X9_62_prime256v1));
    if (!Key || !ReadGuestKey(Key.Get(), PublicKey, sizeof(PublicKey))) {
        return {};
    }
    const FBlake3Hash Digest = FBlake3::HashBuffer(&Nonce, sizeof(Nonce));
    if (ECDSA_verify(0, Digest.GetBytes(), sizeof(Digest.GetBytes()), Signature, Length, Key.Get()) != 1) {
        return {};
    }
    return FGuid::NewGuidFromHash(FBlake3::HashBuffer(PublicKey, sizeof(PublicKey)));
}

void AMythicPlayerController::ClientProveGuest_Implementation(FGuid Nonce) {
    const ULocalPlayer *Local = GetLocalPlayer();
    const int32 Index = Local ? Local->GetLocalPlayerIndex() : INDEX_NONE;
    FString Slot = LexToString(Index);
#if WITH_EDITOR
    // Separate PIE clients share a save directory and each has a local player zero.
    if (const UWorld *World = GetWorld(); World && World->WorldType == EWorldType::PIE) {
        const int32 Instance = World->GetPackage()->GetPIEInstanceID();
        if (Instance != INDEX_NONE) Slot = UWorld::BuildPIEPackagePrefix(Instance) + Slot;
    }
#endif
    const FString Profile = FPaths::ProjectSavedDir() / UMythicLocalPlayer::StaticClass()->GetName() / Slot;
    ServerProveGuest(Index >= 0 ? FMythicGuestProof::Sign(Nonce, Profile) : FMythicGuestProof{});
}

void AMythicPlayerController::ServerProveGuest_Implementation(const FMythicGuestProof &Proof) {
    if (AMythicGameMode *Mode = GetWorld()->GetAuthGameMode<AMythicGameMode>()) {
        Mode->FinishGuestLogin(this, Proof);
    }
}
