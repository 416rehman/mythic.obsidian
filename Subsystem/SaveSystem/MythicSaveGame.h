#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "Character/CharacterData.h"
#include "World/WorldData.h"
#include "MythicSaveGame.generated.h"

struct FMythicLivingWorldCapture;

UCLASS()
class MYTHIC_API UMythicSaveGame : public USaveGame {
    GENERATED_BODY()

public:
    /** Sanitized local slot identity shown to Blueprint; mutating it does not rename an already-written save file. */
    UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Save Data")
    FString SaveSlotName;

    /** Deployment checkpoint sequence. A zero value is an independent slot. */
    UPROPERTY()
    uint64 CheckpointNumber = 0;

    /** Positive only on a deployment index. Payloads never redirect to another slot. */
    UPROPERTY()
    uint64 OldestCheckpoint = 0;

    /** Local capture timestamp shown to Blueprint for presentation; it is not authoritative gameplay time. */
    UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Save Data")
    FDateTime CreationTime;

    /** Character payload populated for character slots; Blueprint may stage data but native validation owns loading. */
    UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Save Data")
    FSerializedCharacterData CharacterData;

    /** Authority-world payload, including harvest lifecycle/outbox state; native validation owns restoration. */
    UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Save Data")
    FSerializedWorldData WorldData;

    /** Capture tagged UObject state on the game thread. The opaque simulation section stays in its own buffer. */
    bool CaptureArchive(TArray<uint8> &Bytes);
    /** Append only immutable plain data. The slot's worker owns Bytes until the frame is complete. */
    static bool SealFrame(TArray<uint8> &Bytes, TConstArrayView<uint8> LivingWorld);
    static bool SerializeFrame(TArray<uint8> &Bytes, FMythicLivingWorldCapture *LivingWorld);
    static UMythicSaveGame *ReadFrame(const TArray<uint8> &Bytes);

    void FixupData();
};
