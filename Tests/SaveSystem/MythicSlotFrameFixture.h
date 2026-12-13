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
    static bool RejectPreviousSeal(UMythicSaveGameSubsystem &Saves, const FString &Slot, const TSharedPtr<TArray<uint8>> &Old) {
        Saves.DrainCaptures(true);
        const auto *Pending = Saves.PendingSeals.Find(Slot);
        if (!Pending) return false;
        const auto Active = Pending->Bytes;
        Saves.SubmitSealedSlot(Slot, Old);
        Pending = Saves.PendingSeals.Find(Slot);
        return Pending && Pending->Bytes == Active;
    }
    static UMythicSaveGame *Read(const FString &Slot) {
        return UMythicSaveGameSubsystem::ReadSlot(Slot);
    }
};
