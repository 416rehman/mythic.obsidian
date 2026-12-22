
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "UObject/SoftObjectPtr.h"
#include "MythicRuneDefinition.generated.h"

class UMythicGA_Rune;
class UTexture2D;

UCLASS(BlueprintType)
class MYTHIC_API UMythicRuneDefinition : public UPrimaryDataAsset {
    GENERATED_BODY()

public:
    /** The name players see in the picker, their sockets and the HUD. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Rune")
    FText Name;

    /** Picker icon. The HUD also uses this texture unless you supply a badge icon. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Rune")
    TSoftObjectPtr<UTexture2D> Icon;

    /** Optional small icon for the HUD. Leave empty to use the picker icon. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Rune")
    TSoftObjectPtr<UTexture2D> HudIcon;

    /** Optional status represented by the active rune icon. Leave empty to display both icons. Buildup stays visible. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Rune", meta = (Categories = "Status"))
    FGameplayTag BadgeStatus;

    /** Rich text in the picker. Use <#Rune.Param.X> to show the character's roll and its range. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Rune", meta = (MultiLine = true))
    FText Description;

    /** Ranges by Rune.Param tag. Values are rolled once per character on first equip. Changing a range affects new rolls. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Rune", meta = (Categories = "Rune.Param"))
    TMap<FGameplayTag, FRollDefinition> Parameters;

    /** Rune Blueprint to run on the server while worn. Moving between sockets preserves its state. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Rune")
    TSubclassOf<UMythicGA_Rune> Ability;

    /** Level for this rune's effects and strikes, starting at 1. Higher levels sample the effect curves further along.
     * Flat bonuses and the character's rolls are unchanged. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Rune", meta = (ClampMin = "1"))
    int32 EffectLevel = 1;

    /** Enable for a debt or stake that must be settled before removing or replacing this rune.
     * The lock lasts from Active until the next state. Leave off for permanent passives and brief flashes. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Rune")
    bool bLockSocketWhileActive = false;

    /** Deed required to unlock the rune. Leave empty to make it available immediately. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Rune")
    FGameplayTag RequiredTag;

    /** Tell players how to earn this rune while it is locked. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Rune", meta = (MultiLine = true))
    FText Hint;

    /** Rune categories that determine the picker group and colour. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Rune")
    FGameplayTagContainer CategoryTags;

    // The middle of Parameter's range, rounded for a whole-number roll; Fallback for a tag this rune does not roll.
    UFUNCTION(BlueprintPure, Category = "Rune")
    float GetParameterMidpoint(FGameplayTag Parameter, float Fallback) const;

    const TSoftObjectPtr<UTexture2D> &GetHudIconOrIcon() const { return HudIcon.IsNull() ? Icon : HudIcon; }

    bool HasPayload() const;
};
