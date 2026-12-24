#pragma once

#include "CoreMinimal.h"

namespace MythicStallSales {
    /**
     * The chance that a resident buys one unit of a stack each time they shop. AskingPrice is a multiple of what the goods
     * are worth. BaseChance is the chance at exactly that. It falls to zero at CeilingRatio and rises to at most double.
     */
    inline float ComputeSaleChance(float AskingPrice, float BaseChance, float CeilingRatio) {
        if (AskingPrice <= 0.f || BaseChance <= 0.f || AskingPrice >= CeilingRatio) return 0.f;
        const float Chance = BaseChance * (CeilingRatio - AskingPrice) / (CeilingRatio - 1.f);
        return FMath::Min3(Chance, 2.f * BaseChance, 1.f);
    }
}
