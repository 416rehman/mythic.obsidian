#include "AI/NpcAffixes/MythicNpcAffixPool.h"

#include "AI/MythicTags_AI.h"

#include "World/LivingWorld/Territory/MythicDanger.h"

const TArray<FMythicNpcAffixDef> &UMythicNpcAffixPool::Resolve(const UMythicNpcAffixPool *Asset) {
    if (Asset && !Asset->Defs.IsEmpty()) return Asset->Defs;
    static const TArray<FMythicNpcAffixDef> Pool = [] {
        using DT = EMythicDangerTier;
        TArray<FMythicNpcAffixDef> P;

        {
            FMythicNpcAffixDef D;
            D.AffixTag = AFFIX_MOLTEN;
            D.BudgetCost = 2;
            D.MinTierInt = 3;
            D.MinDanger = static_cast<uint8>(DT::Safe);
            D.IncompatibleWith.AddTag(AFFIX_FROZEN);
            P.Add(D);
        }
        {
            FMythicNpcAffixDef D;
            D.AffixTag = AFFIX_FROZEN;
            D.BudgetCost = 2;
            D.MinTierInt = 3;
            D.MinDanger = static_cast<uint8>(DT::Low);
            P.Add(D);
        }
        {
            FMythicNpcAffixDef D;
            D.AffixTag = AFFIX_SHIELDED;
            D.BudgetCost = 1;
            D.MinTierInt = 3;
            D.MinDanger = static_cast<uint8>(DT::Safe);
            P.Add(D);
        }
        {
            FMythicNpcAffixDef D;
            D.AffixTag = AFFIX_VORTEX;
            D.BudgetCost = 3;
            D.MinTierInt = 4;
            D.MinDanger = static_cast<uint8>(DT::Moderate);
            P.Add(D);
        }
        return P;
    }();
    return Pool;
}
