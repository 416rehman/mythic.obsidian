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
#include <openssl/evp.h>
#include <openssl/rand.h>
#undef UI
THIRD_PARTY_INCLUDES_END

namespace {
    // The Ed25519 seed has the same size as its public key. Keeping both lets us reject damaged profiles.
    constexpr int32 SeedBytes = sizeof(FMythicGuestProof::PublicKey);

    struct FFreeGuestKey {
        void operator()(EVP_PKEY *Key) const { EVP_PKEY_free(Key); }
    };

    struct FFreeGuestContext {
        void operator()(EVP_MD_CTX *Context) const { EVP_MD_CTX_free(Context); }
    };

    using FGuestKey = TUniquePtr<EVP_PKEY, FFreeGuestKey>;
    using FGuestContext = TUniquePtr<EVP_MD_CTX, FFreeGuestContext>;
}

FGuid FMythicGuestProof::Challenge() {
    FGuid Nonce;
    return RAND_bytes(reinterpret_cast<uint8 *>(&Nonce), sizeof(Nonce)) == 1 ? Nonce : FGuid();
}

FMythicGuestProof FMythicGuestProof::Sign(const FGuid &Nonce, const FString &Profile) {
    FMythicGuestProof Proof;
    if (!Nonce.IsValid() || Profile.IsEmpty()) {
        return {};
    }
    TArray<uint8> Data;
    ON_SCOPE_EXIT {
        if (!Data.IsEmpty()) {
            OPENSSL_cleanse(Data.GetData(), Data.Num());
        }
    };
    const bool bNew = !IFileManager::Get().FileExists(*Profile);
    const int32 ProfileBytes = SeedBytes + sizeof(Proof.PublicKey);
    if (bNew) {
        Data.SetNumUninitialized(ProfileBytes);
        if (RAND_priv_bytes(Data.GetData(), SeedBytes) != 1) {
            return {};
        }
    } else if (IFileManager::Get().FileSize(*Profile) != ProfileBytes ||
               !FFileHelper::LoadFileToArray(Data, *Profile) || Data.Num() != ProfileBytes) {
        return {};
    }

    FGuestKey Key(EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, nullptr, Data.GetData(), SeedBytes));
    size_t Size = sizeof(Proof.PublicKey);
    if (!Key || EVP_PKEY_get_raw_public_key(Key.Get(), Proof.PublicKey, &Size) != 1 || Size != sizeof(Proof.PublicKey)) {
        return {};
    }
    uint8 *Recorded = Data.GetData() + SeedBytes;
    if (bNew) {
        FMemory::Memcpy(Recorded, Proof.PublicKey, Size);
        if (!FFileHelper::SaveArrayToFile(Data, *Profile, &IFileManager::Get(), FILEWRITE_NoReplaceExisting)) {
            return {};
        }
    } else if (FMemory::Memcmp(Recorded, Proof.PublicKey, Size) != 0) {
        return {};
    }

    FGuestContext Context(EVP_MD_CTX_new());
    Size = sizeof(Proof.Signature);
    if (!Context || EVP_DigestSignInit(Context.Get(), nullptr, nullptr, nullptr, Key.Get()) != 1 ||
        EVP_DigestSign(Context.Get(), Proof.Signature, &Size, reinterpret_cast<const uint8 *>(&Nonce), sizeof(Nonce)) != 1 ||
        Size != sizeof(Proof.Signature)) {
        return {};
    }
    return Proof;
}

FGuid FMythicGuestProof::Verify(const FGuid &Nonce) const {
    if (!Nonce.IsValid()) {
        return {};
    }
    FGuestKey Key(EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, PublicKey, sizeof(PublicKey)));
    FGuestContext Context(EVP_MD_CTX_new());
    if (!Key || !Context || EVP_DigestVerifyInit(Context.Get(), nullptr, nullptr, nullptr, Key.Get()) != 1 ||
        EVP_DigestVerify(Context.Get(), Signature, sizeof(Signature),
                         reinterpret_cast<const uint8 *>(&Nonce), sizeof(Nonce)) != 1) {
        return {};
    }
    return FGuid::NewGuidFromHash(FBlake3::HashBuffer(PublicKey, sizeof(PublicKey)));
}

void AMythicPlayerController::ClientProveGuest_Implementation(FGuid Nonce) {
    const ULocalPlayer *Local = GetLocalPlayer();
    const int32 Index = Local ? Local->GetLocalPlayerIndex() : INDEX_NONE;
    const FString Profile = FPaths::ProjectSavedDir() / UMythicLocalPlayer::StaticClass()->GetName() / LexToString(Index);
    ServerProveGuest(Index >= 0 ? FMythicGuestProof::Sign(Nonce, Profile) : FMythicGuestProof{});
}

void AMythicPlayerController::ServerProveGuest_Implementation(const FMythicGuestProof &Proof) {
    if (AMythicGameMode *Mode = GetWorld()->GetAuthGameMode<AMythicGameMode>()) {
        Mode->FinishGuestLogin(this, Proof);
    }
}
