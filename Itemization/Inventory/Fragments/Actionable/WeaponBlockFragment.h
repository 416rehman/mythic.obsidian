#pragma once

#include "CoreMinimal.h"
#include "Itemization/Inventory/Fragments/ItemFragment.h"
#include "WeaponBlockFragment.generated.h"

/** Hold secondary to defend. Choose this or a heavy attack on a weapon. */
UCLASS(BlueprintType, NotBlueprintable, EditInlineNew, DefaultToInstanced)
class MYTHIC_API UWeaponBlockFragment final : public UItemFragment {
    GENERATED_BODY()

public:
    UWeaponBlockFragment();

    /** Buffs active only while holding this weapon's secondary action. Fortify reduces incoming damage. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Defense", meta=(Categories="GAS.Buff"))
    FGameplayTagContainer GrantedTags;

    bool HasValidBuffs() const;
    virtual bool NeedsInstance() const override { return false; }
#if WITH_EDITOR
    virtual bool IsValidFragment(FText &Error) const override;
#endif
};
