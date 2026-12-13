#pragma once

#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"

/** Exercise the owner's real slot codec when preparing a different schema or reading a completed write. */
struct FMythicSlotFrameFixture {
    static FString Generation(const FString &Slot, uint64 Number) {
        return UMythicSaveGameSubsystem::CheckpointSlot(Slot, Number);
    }
    static FString Index(const FString &Slot, uint64 Number) {
        return UMythicSaveGameSubsystem::IndexSlot(Slot, Number);
    }
    static bool Write(UMythicSaveGame &Save, const FString &Slot) {
        return UMythicSaveGameSubsystem::WriteSlot(Save, Slot);
    }
    static UMythicSaveGame *Read(const FString &Slot) {
        return UMythicSaveGameSubsystem::ReadSlot(Slot);
    }
};
