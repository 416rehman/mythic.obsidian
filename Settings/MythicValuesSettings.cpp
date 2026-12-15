#include "Settings/MythicValuesSettings.h"

void UMythicValuesSettings::GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const {
    if (!DefaultAchievementSet.IsNull()) {
        OutPaths.Add(DefaultAchievementSet.ToSoftObjectPath());
    }
    if (!DefaultUnlockRuleSet.IsNull()) {
        OutPaths.Add(DefaultUnlockRuleSet.ToSoftObjectPath());
    }
}
