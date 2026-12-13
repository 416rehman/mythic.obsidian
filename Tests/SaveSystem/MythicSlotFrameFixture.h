#pragma once

#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"

/** Exercise the owner's real slot codec when preparing a different schema or reading a completed write. */
struct FMythicSlotFrameFixture {
    static bool Write(UMythicSaveGame &Save, const FString &Slot) {
        return UMythicSaveGameSubsystem::WriteSlot(Save, Slot);
    }
    static UMythicSaveGame *Read(const FString &Slot) {
        return UMythicSaveGameSubsystem::ReadSlot(Slot);
    }
};
