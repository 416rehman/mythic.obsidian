#include "World/Switches/MythicSwitchComponent.h"

#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Switches/MythicSwitches.h"
#include "WorldPartition/ActorInstanceGuids.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicSwitchComponent)

FGuid UMythicSwitchComponent::FindKey(const FGuid& Placement) const {
    // Names compare without case, so their spelling must not matter here either.
    return Mechanism.IsNone() ? Placement : FGuid::NewDeterministicGuid(Mechanism.ToString().ToLower());
}

FGuid UMythicSwitchComponent::FindKey(const AActor& Prop) const {
    return FindKey(FActorInstanceGuid::GetActorInstanceGuid(Prop));
}

UObject* UMythicSwitchComponent::FindProvider(const UMythicLivingWorldSubsystem& Living) const {
    return Living.GetSwitches();
}

#if WITH_EDITOR
void UMythicSwitchComponent::FindProblems(TArray<FText>& Problems) const {
    Super::FindProblems(Problems);
    if (!UseAction && Mechanism.IsNone()) {
        Problems.Add(NSLOCTEXT("MythicSwitch", "Use", "Choose a Use Action, or give it the Mechanism of the switch that moves it."));
    }
    if (bLocked && !Key.IsValid() && !PickAction) {
        Problems.Add(NSLOCTEXT("MythicSwitch", "Lock", "Set a Key or a Pick Action. Nobody can open this lock now."));
    }
    const auto* Found = Secret.GetPtr();
    if (Found && !Found->FoundTag.IsValid() && ReturnAction) {
        Problems.Add(NSLOCTEXT("MythicSwitch", "Secret", "Clear the Return Action or give the Secret a Found Tag. Players could find the same thing again and again now."));
    }
}
#endif
