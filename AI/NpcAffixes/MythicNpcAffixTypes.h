#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Templates/SubclassOf.h"
#include "Containers/ArrayView.h"
#include "Math/RandomStream.h"
#include "MythicNpcAffixTypes.generated.h"

class UGameplayEffect;
class UMythicGameplayAbility;

USTRUCT(BlueprintType)
struct FMythicNpcAffixDef {
    GENERATED_BODY()

    /** Unique affix used to grant effects and test exclusions. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Affix")
    FGameplayTag AffixTag;

    /** Optional effect applied to the bearer until the affix is removed. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Affix")
    TSubclassOf<UGameplayEffect> GrantedGE;

    /** Optional ability granted and activated when the affix takes effect. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Affix")
    TSubclassOf<UMythicGameplayAbility> GrantedAbility;

    /** Points spent per selection, at least one. A higher cost leaves less room for other affixes. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Affix", meta = (ClampMin = "1"))
    int32 BudgetCost = 1;

    /** Affixes excluded in either direction. Listing a pair on one side is enough. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Affix")
    FGameplayTagContainer IncompatibleWith;

    /** First eligible rank from Normal (1) to Boss (5). Raise to restrict the affix to stronger opponents. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Affix", meta = (ClampMin = "1"))
    int32 MinTierInt = 3;

    /** Minimum regional danger from Safe (0) to Extreme (4). Raise to reserve this affix for more dangerous regions. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Affix")
    uint8 MinDanger = 0;
};

struct FMythicNpcAffixSelector {
    static int32 ComputeAffixBudget(int32 EnemyTierInt, uint8 Danger) {
        if (EnemyTierInt <= 2) {
            return 0;
        }
        int32 TierBudget;
        switch (EnemyTierInt) {
            case 3:  TierBudget = 2; break;
            case 4:  TierBudget = 4; break;
            default: TierBudget = 6; break;
        }
        return TierBudget + static_cast<int32>(Danger);
    }

    static TArray<FGameplayTag> Select(int32 EnemyTierInt, uint8 Danger, int32 Budget,
                                       TConstArrayView<FMythicNpcAffixDef> Pool, FRandomStream &Rng) {
        TArray<FGameplayTag> Picked;
        if (EnemyTierInt <= 1 || Budget <= 0 || Pool.Num() == 0) {
            return Picked;
        }

        TArray<int32> Eligible;
        Eligible.Reserve(Pool.Num());
        for (int32 i = 0; i < Pool.Num(); ++i) {
            const FMythicNpcAffixDef &Def = Pool[i];
            if (!Def.AffixTag.IsValid()) { continue; }
            if (EnemyTierInt < Def.MinTierInt) { continue; }
            if (Danger < Def.MinDanger) { continue; }
            if (Def.BudgetCost <= 0) { continue; }
            Eligible.Add(i);
        }

        for (int32 i = Eligible.Num() - 1; i > 0; --i) {
            const int32 j = Rng.RandRange(0, i);
            Eligible.Swap(i, j);
        }

        int32 Remaining = Budget;
        FGameplayTagContainer PickedTags;
        FGameplayTagContainer BlockedTags;
        for (const int32 Idx : Eligible) {
            const FMythicNpcAffixDef &Def = Pool[Idx];
            if (Def.BudgetCost > Remaining) { continue; }
            if (PickedTags.HasTagExact(Def.AffixTag)) { continue; }
            if (BlockedTags.HasTagExact(Def.AffixTag)) { continue; }
            if (Def.IncompatibleWith.HasAnyExact(PickedTags)) { continue; }

            Picked.Add(Def.AffixTag);
            PickedTags.AddTag(Def.AffixTag);
            BlockedTags.AppendTags(Def.IncompatibleWith);
            Remaining -= Def.BudgetCost;
            if (Remaining <= 0) { break; }
        }
        return Picked;
    }
};
