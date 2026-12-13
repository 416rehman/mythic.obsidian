#include "Settings/MythicRelationsAndLawSettings.h"

#include "UObject/UnrealType.h"

void UMythicRelationsAndLawSettings::PostReloadConfig(FProperty *PropertyThatWasLoaded) {
    if (!PropertyThatWasLoaded || PropertyThatWasLoaded->GetFName() == GET_MEMBER_NAME_CHECKED(ThisClass, FactionLawRules)) {
        ++RuleRevision;
    }
    Super::PostReloadConfig(PropertyThatWasLoaded);
}

#if WITH_EDITOR
void UMythicRelationsAndLawSettings::PostEditChangeProperty(FPropertyChangedEvent &Event) {
    if (!Event.MemberProperty || Event.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(ThisClass, FactionLawRules)) {
        ++RuleRevision;
    }
    Super::PostEditChangeProperty(Event);
}
#endif
