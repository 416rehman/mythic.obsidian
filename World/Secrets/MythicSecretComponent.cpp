#include "World/Secrets/MythicSecretComponent.h"

#include "Player/MythicPlayerController.h"
#include "World/Areas/MythicAreas.h"
#include "World/Secrets/MythicSecretReveal.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicSecretComponent)

bool UMythicSecretComponent::Visit(AMythicPlayerController& Visitor, const FMythicEntityId& Id, const FSphere& Place, UMythicAreas& Areas) const {
    if (!FMythicSecretRules::CanExamine(Secret, bFirstFinderOnly, Areas.IsSpent(Id))) return true;
    // Its condition can come true while the player waits here, such as when night falls.
    if (!FMythicSecretReveal::CanRevealSecret(&Visitor, Secret)) return false;
    // A reward can run code that comes back to this place.
    if (bFirstFinderOnly) Areas.Spend(Id);
    FMythicSecretReveal::TryRevealSecret(&Visitor, Secret, Place.Center);
    return true;
}

#if WITH_EDITOR
void UMythicSecretComponent::FindProblems(TArray<FText>& Problems) const {
    Super::FindProblems(Problems);
    // A Blueprint is only the start of a secret. Each copy in a level says what is found there.
    if (!IsTemplate() && !bFirstFinderOnly && !Secret.FoundTag.IsValid()) {
        Problems.Add(NSLOCTEXT("MythicSecret", "NoFoundTag", "Choose a Found Tag, so each character finds this once, or turn on First Finder Only."));
    }
}
#endif
