#include "Objectives/MythicQuestLocationComponent.h"

#include "Player/MythicPlayerController.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicQuestLocationComponent)

bool UMythicQuestLocationComponent::Visit(AMythicPlayerController& Visitor, const FMythicEntityId&, const FSphere&, UMythicAreas&) const {
    if (Location.IsValid()) Report(Visitor, Location);
    return true;
}

#if WITH_EDITOR
void UMythicQuestLocationComponent::FindProblems(TArray<FText>& Problems) const {
    Super::FindProblems(Problems);
    if (!IsTemplate() && !Location.IsValid()) {
        Problems.Add(NSLOCTEXT("MythicQuestLocation", "NoLocation", "Choose a Location tag, or no quest can send players here."));
    }
}
#endif
