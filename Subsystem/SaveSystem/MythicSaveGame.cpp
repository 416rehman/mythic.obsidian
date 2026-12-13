#include "MythicSaveGame.h"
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

bool UMythicSaveGame::SealFrame(TArray<uint8> &Bytes, TConstArrayView<uint8> LivingWorld) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPersistence_SealFrame);
    int32 ArchiveSize = Bytes.Num();
    int32 BlobSize = LivingWorld.Num();
    const int64 Total = static_cast<int64>(ArchiveSize) + BlobSize + SlotFooterBytes + SlotHashBytes;
    if (!ArchiveSize || Total >= MAX_int32) return false;

    // Leave UE's versioned tagged archive intact. Only payload bytes and fixed-width lengths enter the raw writer.
    Bytes.Reserve(static_cast<int32>(Total));
    if (BlobSize > 0) Bytes.Append(LivingWorld.GetData(), BlobSize);
    FMemoryWriter Footer(Bytes, true, true);
    int32 Version = SlotFrameVersion;
    Footer << Version << ArchiveSize << BlobSize;
    const FBlake3Hash Digest = FBlake3::HashBuffer(Bytes.GetData(), Bytes.Num());
    Bytes.Append(Digest.GetBytes(), SlotHashBytes);
    return !Footer.IsError() && Bytes.Num() == Total;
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
        CharacterData.UnlockedSkillSlots = UMythicSkillComponent::SlotCount;
        CharacterData.EquippedSkills.SetNum(UMythicSkillComponent::SlotCount);
    }
}
