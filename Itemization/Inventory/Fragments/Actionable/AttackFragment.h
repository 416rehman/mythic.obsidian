
#pragma once

#include "CoreMinimal.h"
#include "Itemization/Inventory/Fragments/ActionableItemFragment.h"
#include "AttackFragment.generated.h"

class UAnimMontage;
class UMythicAnimNotify_SphereOverlap;

struct FAttackHitSample {
    TWeakObjectPtr<const UMythicAnimNotify_SphereOverlap> Notify;
    float OffsetSeconds = 0.f;
};

/** Immutable runtime view of one authored attack variant in a montage. */
struct FAttackRuntimeSectionDescriptor {
    FName SectionName = NAME_None;
    float DurationSeconds = 0.0f;
    TArray<FAttackHitSample> AuthorizedHitSamples;
};

/** Per-fragment cache compiled from immutable montage content on first use. */
struct FAttackRuntimeContractCache {
    TWeakObjectPtr<UAnimMontage> Montage;
    /** Live global scale used to build this entry; a mutation must invalidate even packaged O(1) caches. */
    float ValidatedMontageRateScale = 0.0f;
    bool bBuilt = false;
    bool bValid = false;
    float NominalCycleDurationSeconds = 0.0f;
    FText Error;
    TArray<FAttackRuntimeSectionDescriptor> Sections;
    TMap<FName, int32> SectionIndexByName;
};

/** Player input and Mass combat share this item's swing data. */
USTRUCT(Blueprintable, BlueprintType)
struct FAttackConfig {
    GENERATED_BODY()

    /** One complete swing per section. Each needs a hit sample. Leave Rate Scale at 1 so the character's
     * attack speed controls timing in combat and the damage estimate. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack")
    TObjectPtr<UAnimMontage> AttackMontage = nullptr;

    /** Tags seen by affixes and impact rules. A weapon sweep defaults to melee reach. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack", meta = (Categories = "Ability.Action"))
    FGameplayTagContainer ActionFacets;
};

/** One primary or secondary attack with its own input, montage and hit rules. */
UCLASS(BlueprintType, Blueprintable, EditInlineNew, DefaultToInstanced)
class MYTHIC_API UAttackFragment : public UActionableItemFragment {
    GENERATED_BODY()

public:
    UAttackFragment();
    bool IsSecondaryAttack() const;
    FGameplayTag GetCanonicalInputTag() const;
    void AppendActionFacets(FGameplayTagContainer &Out) const;
    static const UAttackFragment* FindPrimaryOnItem(const UMythicItemInstance* Item);
    static const UAttackFragment* FindPrimaryOnDefinition(const UItemDefinition* Definition);
    float GetDeathImpactScale() const {
        return FMath::IsFinite(DeathImpactScale) ? FMath::Clamp(DeathImpactScale, 0.0f, 2.0f) : 1.0f;
    }
    UFUNCTION(BlueprintPure, Category="Item Fragment")
    const UAttackFragment* GetAttackFragmentFromInstance(UMythicItemInstance* ItemInstance) { return FindPrimaryOnItem(ItemInstance); }
    UFUNCTION(BlueprintPure, Category="Item Fragment")
    static const UAttackFragment* GetAttackFragmentFromDefinition(UItemDefinition* ItemDefinition) { return FindPrimaryOnDefinition(ItemDefinition); }

    /**
     * Definition-authored attack configuration replicated to the owning client. It is intentionally excluded from
     * SaveGame so loading clones the current Item Definition values instead of reviving stale immutable configuration.
     */
    UPROPERTY(Replicated, EditAnywhere, BlueprintReadOnly,
              meta = (ShowOnlyInnerProperties,
                      ToolTip = "Live definition-authored attack configuration. Save data rehydrates this from the current Item Definition."))
    FAttackConfig AttackConfig = FAttackConfig();

    /**
     * How hard this weapon throws a body it kills, from 0 to 2. 1 is normal. Raise it so a heavy weapon knocks bodies
     * further, or lower it so a light one drops them in place. It changes only the corpse, never damage.
     */
    UPROPERTY(EditAnywhere, Category = "Attack|Presentation", meta = (ClampMin = "0.0", ClampMax = "2.0"))
    float DeathImpactScale = 1.0f;

#if WITH_EDITOR
    virtual bool IsValidFragment(FText &OutErrorMessage) const override;
#endif

    virtual bool CanBeStackedWith(const UItemFragment *Other) const override;

    /** Each swing uses the character's attack speed. The source montage must play at unit scale. */
    static bool HasCanonicalMontageRateScale(const UAnimMontage *AttackMontage);

    /**
     * Returns the uniformly weighted mean duration of the montage's attack-variant sections. This is the base attack
     * cycle consumed by both combat activation and item DPS presentation; zero means the montage contract is invalid,
     * including a montage whose global Rate Scale is not exactly 1.0.
     */
    static float GetNominalAttackCycleDuration(const UAnimMontage *AttackMontage);

    /**
     * Validates the complete authored montage contract: standalone named sections with one or more authorized
     * temporal hit samples in every section. A section still owns one damage budget regardless of sample count.
     */
    static bool IsAttackMontageContractValid(const UAnimMontage *AttackMontage,
                                             FText *OutError = nullptr);

    /**
     * Returns whether one authored temporal sample is safe for the canonical server overlap: exact sealed native
     * class and event tag, finite positive radius and offset, and a non-negative target cap.
     */
    static bool IsCanonicalHitSampleUsable(
        const UMythicAnimNotify_SphereOverlap *HitSample,
        FText *OutError = nullptr);

    /**
     * Validates and collects every authorized temporal hit sample that can fire while SectionName plays, including
     * notifies authored in montage slot sequences. One unusable sphere sample invalidates the complete section.
     */
    static bool FindCanonicalHitNotifiesForSection(
        const UAnimMontage *AttackMontage, FName SectionName,
        TArray<const UMythicAnimNotify_SphereOverlap *> &OutNotifies,
        FText *OutError = nullptr);

    /** A montage can visit the same notify more than once. Keep its precise offset on every visit. */
    static bool BuildSectionSamples(const UAnimMontage *AttackMontage, FName SectionName,
        TArray<FAttackHitSample> &Samples, FText *OutError);

    /** Builds or reuses the packaged-content attack descriptor; repeated activations are O(1). */
    bool ResolveRuntimeAttackContract(FText *OutError = nullptr) const;

    /** Returns the cached uniformly weighted base attack cycle, or zero when the live contract is invalid. */
    float GetRuntimeNominalAttackCycleDuration() const;

    /** Copies the cached section names used for prediction-stable transient variant selection. */
    bool GetRuntimeAttackSectionNames(TArray<FName> &OutSectionNames,
                                      FText *OutError = nullptr) const;

    /** Borrowed until the next contract rebuild. Offsets are relative to this section at unit play rate. */
    const FAttackRuntimeSectionDescriptor *GetRuntimeSection(FName SectionName, FText *OutError = nullptr) const;

    /** Copies the cached authorized temporal hit samples for one selected attack section. */
    bool GetRuntimeAuthorizedHitSamples(
        FName SectionName,
        TArray<const UMythicAnimNotify_SphereOverlap *> &OutSamples,
        FText *OutError = nullptr) const;

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override {
        Super::GetLifetimeReplicatedProps(OutLifetimeProps);
        DOREPLIFETIME_CONDITION(ThisClass, AttackConfig, COND_InitialOrOwner);
    }

private:
    mutable FAttackRuntimeContractCache RuntimeContractCache;
};
