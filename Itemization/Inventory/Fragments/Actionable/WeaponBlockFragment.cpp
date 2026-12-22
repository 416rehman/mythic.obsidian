#include "WeaponBlockFragment.h"

#include "GAS/MythicTags_GAS.h"

UWeaponBlockFragment::UWeaponBlockFragment() {
    GrantedTags.AddTag(GAS_BUFF_FORTIFY);
}

bool UWeaponBlockFragment::HasValidBuffs() const {
    if (GrantedTags.IsEmpty()) return false;
    for (const auto &Tag : GrantedTags) {
        if (!Tag.MatchesTag(GAS_BUFF) || Tag == GAS_BUFF) return false;
    }
    return true;
}

#if WITH_EDITOR
bool UWeaponBlockFragment::IsValidFragment(FText &Error) const {
    if (!HasValidBuffs()) {
        Error = FText::FromString(TEXT("Choose at least one buff to grant while defending."));
        return false;
    }
    return Super::IsValidFragment(Error);
}
#endif
