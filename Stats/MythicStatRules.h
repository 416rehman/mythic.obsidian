#pragma once

#include "Stats/MythicStat.h"

/** How one stat starts and what limits it, read once from its stat definition. */
struct MYTHIC_API FMythicStatRule {
    FMythicStat Stat;
    /** Another stat this one can never exceed. */
    FMythicStat LimitedBy;
    /** The stats this one is the maximum of. */
    TArray<FMythicStat> Limits;
    float Default = 0.f;
    float Minimum = -MAX_flt;
    float Maximum = MAX_flt;
    /** Limit what is stored as well as what is read. */
    bool bLimitBase = false;
    /** The game writes it, so gear and effects do not explain it. */
    bool bState = false;

    /** Reason names the limit that changed the value, and stays empty when none did. */
    float Limit(float Value, float Cap, FName *Reason = nullptr) const;
};

/** The rules of every stat a character has, in the same order on every machine. */
class MYTHIC_API FMythicStatRules {
public:
    /** The first call loads every stat definition, so it has to come from the game thread. */
    static const FMythicStatRules &Get();

    explicit FMythicStatRules(TConstArrayView<class UMythicStatDefinition *> Definitions);

    const FMythicStatRule *Find(const FMythicStat &Stat) const {
        const auto *Slot = Slots.Find(Stat);
        return Slot ? &Rules[*Slot] : nullptr;
    }
    int32 FindSlot(const FMythicStat &Stat) const {
        const auto *Slot = Slots.Find(Stat);
        return Slot ? *Slot : INDEX_NONE;
    }
    TConstArrayView<FMythicStatRule> GetAll() const { return Rules; }

    /** Where a stat starts when NPCs and the world use the same number from project settings. Unset for every other stat. */
    static TOptional<float> FindSharedStart(const FMythicStat &Stat);
    /** The value a character starts with before effects and gear. */
    static float GetDefault(const FMythicStat &Stat);
    /** Highest value any character can have, such as 1 for a chance. MAX_flt when nothing limits the stat. */
    static float GetHighest(const FMythicStat &Stat);

private:
    TArray<FMythicStatRule> Rules;
    TMap<FMythicStat, int32> Slots;
};
