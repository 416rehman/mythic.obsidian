#include "MythicSaveGame.h"
#include "World/MythicWorldSections.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "Hash/Blake3.h"
#include "Kismet/GameplayStatics.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"

namespace {
constexpr int32 SlotFrameVersion = 1;
constexpr int32 SlotFooterBytes = sizeof(SlotFrameVersion) + sizeof(int32) + sizeof(int32);
constexpr int32 SlotHashBytes = sizeof(FBlake3Hash::ByteArray);
}

bool UMythicSaveGame::CaptureArchive(TArray<uint8> &Bytes) {
    check(IsInGameThread());
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPersistence_CaptureArchive);
    Bytes.Reset();
    auto LivingWorld = MoveTemp(WorldData.LivingWorldBlob);
    const bool bCaptured = UGameplayStatics::SaveGameToMemory(this, Bytes);
    WorldData.LivingWorldBlob = MoveTemp(LivingWorld);
    return bCaptured && !Bytes.IsEmpty();
}

namespace {
bool SealPayload(TArray<uint8> &Bytes, int32 ArchiveSize) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPersistence_SealFrame);
    int32 BlobSize = Bytes.Num() - ArchiveSize;
    const int64 Total = static_cast<int64>(Bytes.Num()) + SlotFooterBytes + SlotHashBytes;
    if (ArchiveSize <= 0 || BlobSize < 0 || Total >= MAX_int32) return false;
    Bytes.Reserve(static_cast<int32>(Total));
    FMemoryWriter Footer(Bytes, true, true);
    int32 Version = SlotFrameVersion;
    Footer << Version << ArchiveSize << BlobSize;
    const FBlake3Hash Digest = FBlake3::HashBuffer(Bytes.GetData(), Bytes.Num());
    Bytes.Append(Digest.GetBytes(), SlotHashBytes);
    return !Footer.IsError() && Bytes.Num() == Total;
}
}

bool UMythicSaveGame::SealFrame(TArray<uint8> &Bytes, TConstArrayView<uint8> LivingWorld) {
    const int32 ArchiveSize = Bytes.Num();
    const int64 Total = static_cast<int64>(ArchiveSize) + LivingWorld.Num() + SlotFooterBytes + SlotHashBytes;
    if (!ArchiveSize || Total >= MAX_int32) return false;
    Bytes.Reserve(static_cast<int32>(Total));
    if (!LivingWorld.IsEmpty()) Bytes.Append(LivingWorld.GetData(), LivingWorld.Num());
    return SealPayload(Bytes, ArchiveSize);
}

bool UMythicSaveGame::SerializeFrame(TArray<uint8> &Bytes, FMythicLivingWorldCapture *LivingWorld) {
    const int32 ArchiveSize = Bytes.Num();
    if (!ArchiveSize) return false;
    if (LivingWorld) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicPersistence_SerializeLivingWorld);
        // Emit directly after the tagged archive so even large grids never need a second assembled blob.
        const int64 Estimate = LivingWorld->EstimatedRowBytes + LivingWorld->Frozen.Num() + ArchiveSize;
        if (Estimate < MAX_int32) Bytes.Reserve(static_cast<int32>(Estimate));
        FMemoryWriter Payload(Bytes, false, true);
        if (!LivingWorld->Serialize(Payload)) return false;
    }
    return SealPayload(Bytes, ArchiveSize);
}

UMythicSaveGame *UMythicSaveGame::ReadFrame(const TArray<uint8> &Bytes) {
    check(IsInGameThread());
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPersistence_ReadFrame);
    const int32 SignedSize = Bytes.Num() - SlotHashBytes;
    const int32 ContentSize = SignedSize - SlotFooterBytes;
    if (ContentSize <= 0) return nullptr;

    FMemoryReader Footer(Bytes, true);
    Footer.Seek(ContentSize);
    int32 Version = 0;
    int32 ArchiveSize = 0;
    int32 BlobSize = 0;
    Footer << Version << ArchiveSize << BlobSize;
    if (Footer.IsError() || Version != SlotFrameVersion || ArchiveSize <= 0 || BlobSize < 0
        || ArchiveSize != ContentSize - BlobSize) return nullptr;
    const FBlake3Hash Digest = FBlake3::HashBuffer(Bytes.GetData(), SignedSize);
    if (FMemory::Memcmp(Digest.GetBytes(), Bytes.GetData() + SignedSize, SlotHashBytes) != 0) return nullptr;

    // Only this project's class may be constructed. The platform header still supplies UE's archive versions.
    FMemoryReader Reader = UGameplayStatics::StripSaveGameHeader(Bytes);
    if (Reader.IsError() || Reader.Tell() >= ArchiveSize) return nullptr;
    Reader.SetLimitSize(ArchiveSize);
    Reader.ArMaxSerializeSize = ArchiveSize;
    FObjectAndNameAsStringProxyArchive Archive(Reader, true);
    Archive.ArMaxSerializeSize = ArchiveSize;
    auto *Save = NewObject<UMythicSaveGame>();
    Save->Serialize(Archive);
    if (Archive.IsError() || !Reader.AtEnd() || !Save->WorldData.LivingWorldBlob.IsEmpty()) return nullptr;
    Save->WorldData.LivingWorldBlob.Append(Bytes.GetData() + ArchiveSize, BlobSize);
    return Save;
}

void UMythicSaveGame::FixupData() {
    if (CharacterData.DataVersion == CurrentCharacterSaveVersion) {
        CharacterData.EquippedSkills.SetNum(UMythicSkillComponent::SlotCount);
    }
}
