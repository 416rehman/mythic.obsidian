#include "Stats/MythicStat.h"

FMythicStat FMythicStat::Find(FStringView Name) {
    return RequestGameplayTag(FName(FString(TEXT("Stat.Attribute.")) + Name), false);
}
