#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/Abilities/MythicGA_Triggered.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"

class UMassAbilityProfile;
class UMassAbilityReaction;

namespace MythicGrantStudy {
struct MYTHIC_API FTalent {
    UTalentDefinition *Definition;
    const UMythicGA_Triggered *Ability;

    static bool VisitUntil(TFunctionRef<bool(const FTalent &)> Accept);
    static TArray<FTalent> Load();
#if WITH_EDITOR
    bool CheckHitCombination(UMassAbilityProfile &Profile, UMassAbilityReaction &Listener, int32 &Combined) const;
#endif
};
}

#endif
