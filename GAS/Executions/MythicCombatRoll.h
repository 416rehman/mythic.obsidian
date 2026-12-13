
#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticArray.h"
#include "Math/RandomStream.h"

namespace MythicCombat {
// Source intents share the snapshot order. A forced proc or skipped resistance never consumes another roll.
enum class ERollLane : uint8 {
    CriticalHit, Burn, Bleed, Poison, Slow, Freeze, Stun, Weaken, Terrify,
    Damage, Dodge,
    ResistBurn, ResistBleed, ResistPoison, ResistSlow, ResistFreeze, ResistStun, ResistWeaken, ResistTerrify,
    SkillStatus, ResistSkillStatus, Trigger, ResistTrigger, TickDamage, Duration, Control
};

struct FHitRollKey {
    FGuid IncidentId;
    uint32 HitIndex = 0;

    bool IsValid() const { return IncidentId.IsValid(); }
    bool operator==(const FHitRollKey &) const = default;
};

/** Random access keeps replays independent of evaluation order and nested GAS events. */
class FHitRolls {
public:
    explicit FHitRolls(const FHitRollKey &Key) : Seed(HashCombine(GetTypeHash(Key.IncidentId), Key.HitIndex)) {
        check(Key.IsValid());
    }

    FHitRolls Branch(uint32 Id) const { return FHitRolls(HashCombine(Seed, Id)); }

    float Roll(ERollLane Lane) const {
        return FRandomStream(static_cast<int32>(HashCombine(Seed, static_cast<uint32>(Lane)))).FRand();
    }

    float Damage(float Min, float Max) const {
        return Min + (Max - Min) * Roll(ERollLane::Damage);
    }

    void FillIntents(TStaticArray<float, static_cast<uint32>(ERollLane::Damage)> &Out) const {
        uint32 Index = 0;
        for (float &Value : Out) {
            Value = Roll(static_cast<ERollLane>(Index++));
        }
    }

private:
    explicit FHitRolls(uint32 InSeed) : Seed(InSeed) {}
    uint32 Seed;
};

/** Highest chance a diminished roll can reach. Below 1 so that no amount of stacking makes an outcome certain. */
static constexpr float MaxEffectiveProbability = 1.0f - KINDA_SMALL_NUMBER;

FORCEINLINE bool RollSucceeds(float Probability, float Roll) {
    return Probability > 0.0f && Roll <= Probability;
}

/**
 * Bounds a probability read from a captured attribute. That magnitude is the raw aggregator sum — the 0..1 clamp
 * on the attribute only binds its current value, so a stacked chance reaches a roll far above 1 and succeeds every
 * time while the character sheet still reads 100%. MaxChance is itself bounded to 1.
 */
/**
 * Bends a stacked value so it approaches a ceiling without ever arriving.
 *
 * Below SoftCap nothing happens, so ordinary values stay exactly what they were authored as. Above it each further
 * point buys a little less than the last, and the curve tends to Ceiling as the raw value tends to infinity. So
 * stacking always pays something and never pays everything.
 *
 * This is the one diminishing curve in the game. Chance, damage, duration and status magnitude all pass through it;
 * only the soft cap and ceiling differ, and both are authored per stat rather than fixed here.
 */
FORCEINLINE float Diminish(float Raw, float SoftCap, float Ceiling) {
    const float Value = FMath::Max(0.0f, Raw);
    const float Top = FMath::Max(0.0f, Ceiling);
    const float Soft = FMath::Clamp(SoftCap, 0.0f, Top);
    if (Value <= Soft) {
        return Value;
    }
    const float Headroom = Top - Soft;
    if (Headroom <= KINDA_SMALL_NUMBER) {
        return Soft;
    }
    const float Curved = Soft + Headroom * (1.0f - FMath::Exp(-(Value - Soft) / Headroom));

    // The curve only approaches the ceiling, but a float cannot hold the difference for long: past roughly ten
    // times the headroom the exponential rounds to zero and the result becomes exactly the ceiling. For a chance
    // that would delete the roll, which is the one thing the curve exists to prevent, so it is held just below.
    return FMath::Min(Curved, Top * (1.0f - KINDA_SMALL_NUMBER));
}

/** The chance case of Diminish: a ceiling of 1, so no amount of stacking makes an outcome certain. */
FORCEINLINE float DiminishProbability(float Probability, float SoftCap) {
    return Diminish(Probability, SoftCap, 1.0f);
}

/**
 * The gear-stat case of Diminish. A multiplier stat is stored 1.0-based - 1.0 is no bonus, 1.35 reads as +35% -
 * so it is the BONUS that bends, not the whole value, or a character with no gear would already be diminished.
 *
 * SoftCapBonus and CeilingBonus are both expressed as bonus fractions: 1.0 means +100%. A ceiling of zero means
 * no curve is authored for this stat, in which case the bonus is returned untouched.
 */
FORCEINLINE float DiminishMultiplier(float RawMultiplier, float SoftCapBonus, float CeilingBonus) {
    const float Bonus = FMath::Max(0.0f, RawMultiplier - 1.0f);
    if (CeilingBonus <= 0.0f) {
        return 1.0f + Bonus;
    }
    return 1.0f + Diminish(Bonus, SoftCapBonus, CeilingBonus);
}

FORCEINLINE float ClampProbability(float Probability, float MaxChance = 1.0f) {
    return FMath::Clamp(Probability, 0.0f, FMath::Clamp(MaxChance, 0.0f, 1.0f));
}
}
