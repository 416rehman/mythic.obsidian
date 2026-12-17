#include "AI/NpcAffixes/MythicNpcAffixGranter.h"
#include "AI/NpcAffixes/MythicNpcAffixPool.h"
#include "AI/NpcAffixes/MythicNpcAffixTypes.h"

#include "AbilitySystemComponent.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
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

FMythicNpcAffixGrantHandles FMythicNpcAffixGranter::Grant(UAbilitySystemComponent *NpcASC,
                                                                   TConstArrayView<FGameplayTag> AffixTags,
                                                                   const UMythicNpcAffixPool *PoolAsset) {
    FMythicNpcAffixGrantHandles Out;
    if (!NpcASC || !NpcASC->IsOwnerActorAuthoritative() || AffixTags.Num() == 0) {
        return Out;
    }

    const auto &Defs = UMythicNpcAffixPool::Resolve(PoolAsset);

    AActor *Owner = NpcASC->GetOwnerActor();
    for (const FGameplayTag &Tag : AffixTags) {
        const FMythicNpcAffixDef *Def =
            Defs.FindByPredicate([&Tag](const FMythicNpcAffixDef &D) { return D.AffixTag.MatchesTagExact(Tag); });
        if (!Def) {
            continue;
        }

        if (Def->GrantedAbility) {
            const FGameplayAbilitySpec Spec(Def->GrantedAbility, 1, INDEX_NONE, Owner);
            const FGameplayAbilitySpecHandle H = NpcASC->GiveAbility(Spec);
            if (H.IsValid()) {
                Out.AbilityHandles.Add(H);
                NpcASC->TryActivateAbility(H);
            }
        }

        if (Def->GrantedGE) {
            FGameplayEffectContextHandle Ctx = NpcASC->MakeEffectContext();
            Ctx.AddSourceObject(Owner);
            const FGameplayEffectSpecHandle Spec = NpcASC->MakeOutgoingSpec(Def->GrantedGE, 1.0f, Ctx);
            if (Spec.IsValid()) {
                const FActiveGameplayEffectHandle AH = NpcASC->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
                if (AH.IsValid()) {
                    Out.EffectHandles.Add(AH);
                }
            }
        }
    }
    return Out;
}

void FMythicNpcAffixGranter::Remove(UAbilitySystemComponent *NpcASC, FMythicNpcAffixGrantHandles &Handles) {
    if (NpcASC) {
        for (const FActiveGameplayEffectHandle &H : Handles.EffectHandles) {
            if (H.IsValid()) {
                NpcASC->RemoveActiveGameplayEffect(H);
            }
        }
        for (const FGameplayAbilitySpecHandle &H : Handles.AbilityHandles) {
            if (H.IsValid()) {
                NpcASC->ClearAbility(H);
            }
        }
    }
    Handles.Reset();
}
