#pragma once
#include "CoreMinimal.h"
#include "Containers/StaticArray.h"
#include "AttributeSet.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "MythicDamageContainer.h"
#include "MythicAbilityActionTypes.generated.h"

UENUM(BlueprintType)
enum class EMythicAbilityStatusApplication : uint8 { None, Buildup, Direct };

UENUM(BlueprintType)
enum class EMythicAbilityActionWork : uint8 { Offensive, Utility };

/** Definition-local parameter. Gameplay tags classify behavior; they are not variable names. */
USTRUCT(BlueprintType)
struct FMythicAbilityParameter {
    GENERATED_BODY()
    UPROPERTY(EditAnywhere,BlueprintReadOnly) FName Name;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) float Value=0;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) float Minimum=0;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) float Maximum=1;
};

/** One independently classified operation within a mixed ability. */
USTRUCT(BlueprintType)
struct FMythicAbilityActionProfile {
    GENERATED_BODY()
    UPROPERTY(EditAnywhere,BlueprintReadOnly) FName ActionId;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) EMythicAbilityActionWork Work=EMythicAbilityActionWork::Offensive;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) FGameplayTagContainer Facets;
    /** Utility values are frozen with this action row; no live stat or equipment fallback. */
    UPROPERTY(EditAnywhere,BlueprintReadOnly) TArray<FMythicAbilityParameter> Parameters;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) TArray<FGameplayAttribute> SourceAttributes;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) FMythicDamageContainer Damage;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) float MinimumDamage=0;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) float MaximumDamage=0;
    /** Use canonical authored primary-stat contribution rows; never the equipped weapon's roll or class. */
    UPROPERTY(EditAnywhere,BlueprintReadOnly) bool bScaleWithPrimaryStats=true;
    /** Distinct recipients across all hits of this action. Zero reaches everyone eligible. A positive count spends one place per identity. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "0"))
    int32 MaximumTargets = 0;
    /** Each member spends its own fixed share. Misses cannot redistribute a budget. */
    UPROPERTY(EditAnywhere,BlueprintReadOnly) TArray<float> Shares={1.0f};
    UPROPERTY(EditAnywhere,BlueprintReadOnly) bool bOneTargetPerShare=false;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) EMythicAbilityStatusApplication StatusApplication=EMythicAbilityStatusApplication::None;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) FGameplayTag StatusType;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) float StatusChance=0;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) float StatusDuration=0;
    /** Canonical status buildup GE with its magnitude supplied through SetByCaller.Generic. */
    UPROPERTY(EditAnywhere,BlueprintReadOnly) float BuildupAmount=0;
    bool Validate(TArray<FText>& Errors) const;
};

USTRUCT(BlueprintType)
struct FMythicAbilityDamageResult {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly) FGameplayTag Origin;
    UPROPERTY(BlueprintReadOnly) FGameplayTag Status;
    UPROPERTY(BlueprintReadOnly) bool bPeriodic = false;
    UPROPERTY(BlueprintReadOnly) bool bCanStagger = false;
    UPROPERTY(BlueprintReadOnly) float Force = 0.f;
    UPROPERTY(BlueprintReadOnly) FVector Direction = FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly) bool bAccepted=false;
    UPROPERTY(BlueprintReadOnly) bool bDodged=false;
    UPROPERTY(BlueprintReadOnly) bool bKilled=false;
    UPROPERTY(BlueprintReadOnly) float Attempted=0;
    UPROPERTY(BlueprintReadOnly) float HealthLost=0;
    UPROPERTY(BlueprintReadOnly) float ShieldAbsorbed=0;
};

UENUM(BlueprintType)
enum class EMythicAbilityMovementOutcome : uint8 { Reached, Blocked, Cancelled, AvatarLost, StartFailed };

/** Authority facts about one claimed operation. Requested distance is never presented as actual travel. */
USTRUCT(BlueprintType)
struct FMythicAbilityMovementReceipt {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly) FName ActionId;
    UPROPERTY(BlueprintReadOnly) FGuid ActionGroupId;
    UPROPERTY(BlueprintReadOnly) FGuid ReceiptId;
    UPROPERTY(BlueprintReadOnly) FGuid ActivationId;
    UPROPERTY(BlueprintReadOnly) FGameplayTagContainer Facets;
    UPROPERTY(BlueprintReadOnly) EMythicAbilityMovementOutcome Outcome=EMythicAbilityMovementOutcome::StartFailed;
    UPROPERTY(BlueprintReadOnly) FVector Start=FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly) FVector AdmittedEnd=FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly) FVector ActualEnd=FVector::ZeroVector;
};
DECLARE_MULTICAST_DELEGATE_OneParam(FMythicAbilityUtilityMovementEvent,const FMythicAbilityMovementReceipt&);

namespace UE::MassAbilities { class FStatSnapshot; }

/** One immutable source per action. Sibling actions share the conditional rules. */
struct FMythicAbilityActionSource {
    bool CaptureCombatStats(const struct FMythicCombatStats &Player);
    void CaptureAdditionalAttributes(UAbilitySystemComponent &ASC);
    /** After every action has its fixed values, keep only rules that depend on the recipient. */
    void FinishCapture();
    const UE::MassAbilities::FStatSnapshot *FindCapture(const FGameplayAttribute &Attribute) const;
    void CaptureSourceAttributes(const UAbilitySystemComponent *ASC,
                                 TConstArrayView<FGameplayEffectAttributeCaptureDefinition> Definitions);
    static bool IsSupportedStat(const FGameplayAttribute& Attribute);
    static bool CanModifyHit(const FGameplayAttribute &Attribute);
    static bool CaptureStat(UAbilitySystemComponent* ASC,const FGameplayAttribute& Attribute,const FGameplayTagContainer& SourceTags,
        const TMap<FGameplayAttribute,float>& ReplacementBases,float& Out);
    TMap<FGameplayAttribute,float> Stats;
    TMap<FGameplayAttribute,float> EquipmentBases;
    bool EvaluateStat(const FGameplayAttribute& Attribute,const FGameplayTagContainer& SourceTags,const FGameplayTagContainer* TargetTags,float& Out) const;
    const FGameplayTagContainer &GetEvaluationTags(const FGameplayTagContainer &Facets, FGameplayTagContainer &Scratch) const;
    FGameplayTagContainer StateTags;
    FGameplayTagContainer EvaluationTags;
    FGameplayTagContainer AbilityFacets;
    float ControlDamageMultiplier = 1;

private:
    struct FCaptureSet;
    TSharedPtr<FCaptureSet> Captured;
    void Capture(UAbilitySystemComponent &ASC, const FGameplayAttribute &Attribute);
};

struct FMythicAbilityActionSnapshot {
    TSharedPtr<const FMythicAbilityActionSource> Source;
    FName ActionId;
    FGameplayTagContainer Facets;
    float RolledDamage=0;
    bool bScaleWithPrimaryStats=false;
};
